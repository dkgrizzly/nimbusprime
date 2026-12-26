/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus M5 Ethernet Networking (Marvell 88E1119R GMII/MII + MDIO)
 * Implements:
 *   - ARP + ICMP Echo (ping)
 *   - TFTP Server (UDP 69): push drvA.img / drvB.img / sasi.img / bios.rom directly into DDR2/BRAM
 *   - HTTP Server (TCP 80): GET /status (JSON) and PUT /drvA|/drvB|/sasi|/bios image upload
 *   - Z80-SIO Ch B Serial-over-UDP / RM-Net Bridge (UDP 6186) & Remote KVM/Control (UDP 6187) */

#include "regs.h"

#define ETH_TYPE_ARP   0x0806u
#define ETH_TYPE_IPV4  0x0800u
#define IP_PROTO_ICMP  1u
#define IP_PROTO_TCP   6u
#define IP_PROTO_UDP   17u

#define PORT_TFTP      69u
#define PORT_HTTP      80u
#define PORT_SIO_B     6186u
#define PORT_KVM_UDP   6187u
#define PORT_DHCP_S    67u
#define PORT_DHCP_C    68u

#define DHCP_XID       0x504E4D31u /* "PNM1" */
#define DHCP_COOKIE    0x63825363u

#define TFTP_OP_WRQ    2u
#define TFTP_OP_DATA   3u
#define TFTP_OP_ACK    4u
#define TFTP_OP_ERR    5u

enum {
    NET_READY = 0,
    NET_WAIT_LINK = 1,
    NET_LINK_SETTLE = 2,
    NET_DHCP_DISC = 3,
    NET_DHCP_REQ = 4
};

static uint8_t  g_rx_buf[1536];
static uint8_t  g_tx_buf[1536];

/* PHY Link & DHCP State */
static uint8_t  g_phy_found = 0u;
static uint8_t  g_phy_addr  = 1u;
static uint8_t  g_net_state = NET_READY;
static uint8_t  g_dhcp_offer_ip[4];
static uint8_t  g_dhcp_srv[4];
static uint32_t g_net_t_poll  = 0u;
static uint32_t g_net_t_state = 0u;
static uint32_t g_net_t_tx    = 0u;

/* TFTP Upload Session State */
enum { TFTP_TGT_NONE = 0, TFTP_TGT_DRVA = 1, TFTP_TGT_DRVB = 2, TFTP_TGT_SASI = 3, TFTP_TGT_BIOS = 4 };
static uint8_t  g_tftp_tgt      = TFTP_TGT_NONE;
static uint16_t g_tftp_blk      = 0u;
static uint32_t g_tftp_bytes    = 0u;
static uint16_t g_tftp_peer_port= 0u;

/* Z80-SIO Ch B UDP Peer State */
static uint8_t  g_siob_peer_valid = 0u;
static uint8_t  g_siob_peer_mac[6];
static uint8_t  g_siob_peer_ip[4];
static uint16_t g_siob_peer_port = 0u;

/* Lightweight Single-Socket TCP HTTP Server State */
static uint8_t  g_tcp_state = 0u; /* 0=LISTEN, 1=ESTABLISHED */
static uint8_t  g_tcp_peer_mac[6];
static uint8_t  g_tcp_peer_ip[4];
static uint16_t g_tcp_peer_port = 0u;
static uint32_t g_tcp_seq = 0x18600001u;
static uint32_t g_tcp_ack = 0u;
static uint8_t  g_http_put_tgt = 0u;
static uint32_t g_http_put_len = 0u;
static uint32_t g_http_put_got = 0u;

static uint16_t rd_be16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void wr_be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

static void mem_cp(uint8_t *dst, const uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0u; i < n; ++i) dst[i] = src[i];
}

static int str_starts(const uint8_t *s, uint32_t n, const char *pfx)
{
    for (uint32_t i = 0u; pfx[i]; ++i) {
        if (i >= n) return 0;
        uint8_t a = s[i];
        uint8_t b = (uint8_t)pfx[i];
        if (a >= 'A' && a <= 'Z') a = (uint8_t)(a + 32u);
        if (b >= 'A' && b <= 'Z') b = (uint8_t)(b + 32u);
        if (a != b) return 0;
    }
    return 1;
}

static uint16_t ip_csum(const uint8_t *p, uint32_t len, uint32_t seed)
{
    uint32_t sum = seed;
    for (uint32_t i = 0u; i + 1u < len; i += 2u)
        sum += ((uint32_t)p[i] << 8) | p[i + 1u];
    if (len & 1u)
        sum += ((uint32_t)p[len - 1u] << 8);
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum);
}

static int eth_rx(uint8_t *buf, uint16_t max_len)
{
    if ((ETH_STATUS & ETH_STAT_RX_AVAIL) == 0u)
        return 0;
    uint16_t flen = (uint16_t)(ETH_RX_LEN & 0x7FFu);
    if (flen == 0u) {
        ETH_RX_POP = 1u;
        return 0;
    }
    uint16_t take = (flen > max_len) ? max_len : flen;
    uint16_t words = (uint16_t)((take + 3u) >> 2);
    for (uint16_t w = 0u; w < words; ++w) {
        uint32_t v = REG32(ETH_BUF_BASE + ((uint32_t)w << 2));
        uint16_t b = (uint16_t)(w << 2);
        if (b + 0u < take) buf[b + 0u] = (uint8_t)(v);
        if (b + 1u < take) buf[b + 1u] = (uint8_t)(v >> 8);
        if (b + 2u < take) buf[b + 2u] = (uint8_t)(v >> 16);
        if (b + 3u < take) buf[b + 3u] = (uint8_t)(v >> 24);
    }
    ETH_RX_POP = 1u;
    return (int)take;
}

static void eth_tx(const uint8_t *buf, uint16_t len)
{
    if (len < 60u) {
        for (uint16_t i = len; i < 60u; ++i) g_tx_buf[i] = 0u;
        len = 60u;
    }
    if (len > 1514u)
        len = 1514u;
    uint32_t t0 = SYS_TIME_LO;
    while ((ETH_STATUS & ETH_STAT_TX_READY) == 0u) {
        if ((uint32_t)(SYS_TIME_LO - t0) > 100000u)
            return;
    }
    uint16_t words = (uint16_t)((len + 3u) >> 2);
    for (uint16_t w = 0u; w < words; ++w) {
        uint16_t b = (uint16_t)(w << 2);
        uint32_t v = ((b + 0u < len) ? (uint32_t)buf[b + 0u] : 0u)
                   | ((b + 1u < len) ? ((uint32_t)buf[b + 1u] << 8)  : 0u)
                   | ((b + 2u < len) ? ((uint32_t)buf[b + 2u] << 16) : 0u)
                   | ((b + 3u < len) ? ((uint32_t)buf[b + 3u] << 24) : 0u);
        REG32(ETH_BUF_BASE + ((uint32_t)w << 2)) = v;
    }
    ETH_TX_PUSH = len;
}

static void send_ipv4_hdr(const uint8_t dst_mac[6], const uint8_t dst_ip[4],
                          uint8_t proto, uint16_t payload_len)
{
    mem_cp(g_tx_buf + 0u, dst_mac, 6u);
    mem_cp(g_tx_buf + 6u, g_pn.mac, 6u);
    wr_be16(g_tx_buf + 12u, ETH_TYPE_IPV4);

    uint8_t *ip = g_tx_buf + 14u;
    ip[0] = 0x45u; ip[1] = 0u;
    wr_be16(ip + 2u, (uint16_t)(20u + payload_len));
    wr_be16(ip + 4u, 0x1860u);
    wr_be16(ip + 6u, 0x4000u);
    ip[8] = 64u; ip[9] = proto;
    ip[10] = 0u; ip[11] = 0u;
    mem_cp(ip + 12u, g_pn.ip, 4u);
    mem_cp(ip + 16u, dst_ip, 4u);
    wr_be16(ip + 10u, ip_csum(ip, 20u, 0u));
}

static void send_udp(const uint8_t dst_mac[6], const uint8_t dst_ip[4],
                     uint16_t src_port, uint16_t dst_port,
                     const uint8_t *data, uint16_t len)
{
    if (len > 1472u) len = 1472u;
    send_ipv4_hdr(dst_mac, dst_ip, IP_PROTO_UDP, (uint16_t)(8u + len));
    uint8_t *udp = g_tx_buf + 34u;
    wr_be16(udp + 0u, src_port);
    wr_be16(udp + 2u, dst_port);
    wr_be16(udp + 4u, (uint16_t)(8u + len));
    wr_be16(udp + 6u, 0u); /* Optional IPv4 UDP checksum = 0 */
    if (data && len > 0u)
        mem_cp(udp + 8u, data, len);
    eth_tx(g_tx_buf, (uint16_t)(42u + len));
}

static void send_tcp(const uint8_t dst_mac[6], const uint8_t dst_ip[4],
                     uint16_t src_port, uint16_t dst_port,
                     uint32_t seq, uint32_t ack, uint8_t flags,
                     const uint8_t *data, uint16_t len)
{
    if (len > 1400u) len = 1400u;
    uint16_t tlen = (uint16_t)(20u + len);
    send_ipv4_hdr(dst_mac, dst_ip, IP_PROTO_TCP, tlen);
    uint8_t *tcp = g_tx_buf + 34u;
    wr_be16(tcp + 0u, src_port);
    wr_be16(tcp + 2u, dst_port);
    wr_be32(tcp + 4u, seq);
    wr_be32(tcp + 8u, ack);
    tcp[12] = 0x50u; /* Data offset = 5 (20 B) */
    tcp[13] = flags;
    wr_be16(tcp + 14u, 4096u);
    wr_be16(tcp + 16u, 0u);
    wr_be16(tcp + 18u, 0u);
    if (data && len > 0u)
        mem_cp(tcp + 20u, data, len);

    /* TCP pseudo-header + segment checksum */
    uint32_t psum = ((uint32_t)g_pn.ip[0] << 8) | g_pn.ip[1];
    psum += ((uint32_t)g_pn.ip[2] << 8) | g_pn.ip[3];
    psum += ((uint32_t)dst_ip[0] << 8) | dst_ip[1];
    psum += ((uint32_t)dst_ip[2] << 8) | dst_ip[3];
    psum += (uint32_t)IP_PROTO_TCP + (uint32_t)tlen;
    wr_be16(tcp + 16u, ip_csum(tcp, tlen, psum));
    eth_tx(g_tx_buf, (uint16_t)(34u + tlen));
}

static void commit_uploaded_image(uint8_t tgt, uint32_t byte_len)
{
    if (byte_len == 0u)
        return;
    if (tgt == TFTP_TGT_DRVA || tgt == TFTP_TGT_DRVB) {
        blk_mount_floppy_from_buf((tgt == TFTP_TGT_DRVA) ? 0u : 1u,
                                  (const uint8_t *)(uintptr_t)DDR2_STAGING,
                                  byte_len, "NET.IMG");
        uart_puts("[NET] Mounted floppy image via Ethernet\n");
    } else if (tgt == TFTP_TGT_SASI) {
        blk_mount_sasi_from_ddr2(byte_len);
        uart_puts("[NET] Mounted SASI HD image via Ethernet\n");
    } else if (tgt == TFTP_TGT_BIOS && byte_len <= 65536u) {
        NMB_CTRL |= NMB_CTRL_HOLD_RST;
        uint32_t words = (byte_len + 3u) >> 2;
        for (uint32_t w = 0u; w < words; ++w) {
#ifdef TARGET_G1
            REG32(NMB_BIOS_DDR + (w << 2)) = REG32(DDR2_STAGING + (w << 2));
#else
            NMB_ROM_WORD(w) = REG32(DDR2_STAGING + (w << 2));
#endif
        }
        nmb_reset_pulse();
        uart_puts("[NET] Loaded custom BIOS via Ethernet\n");
    }
    kvm_osd_redraw();
}

static void store_upload_bytes(uint8_t tgt, uint32_t off, const uint8_t *data, uint32_t len)
{
    uint32_t base = (tgt == TFTP_TGT_SASI) ? DDR2_RAMDISK : DDR2_STAGING;
    uint32_t max_len = (tgt == TFTP_TGT_SASI) ? RAMDISK_BYTES : DDR2_STAGING_MAX;
    for (uint32_t i = 0u; i < len && (off + i) < max_len; ++i) {
        uint32_t a = base + off + i;
        uint32_t w = REG32(a & ~3u);
        uint32_t sh = (a & 3u) << 3;
        w = (w & ~(0xFFu << sh)) | ((uint32_t)data[i] << sh);
        REG32(a & ~3u) = w;
    }
}

static void handle_tftp(const uint8_t src_mac[6], const uint8_t src_ip[4],
                        uint16_t src_port, const uint8_t *pay, uint16_t plen)
{
    if (plen < 4u) return;
    uint16_t op = rd_be16(pay);
    uint8_t ack[4];
    wr_be16(ack + 0u, TFTP_OP_ACK);

    if (op == TFTP_OP_WRQ) {
        const uint8_t *fn = pay + 2u;
        uint16_t fn_len = (uint16_t)(plen - 2u);
        if (str_starts(fn, fn_len, "drva") || str_starts(fn, fn_len, "floppya"))
            g_tftp_tgt = TFTP_TGT_DRVA;
        else if (str_starts(fn, fn_len, "drvb") || str_starts(fn, fn_len, "floppyb"))
            g_tftp_tgt = TFTP_TGT_DRVB;
        else if (str_starts(fn, fn_len, "sasi") || str_starts(fn, fn_len, "hd"))
            g_tftp_tgt = TFTP_TGT_SASI;
        else if (str_starts(fn, fn_len, "bios"))
            g_tftp_tgt = TFTP_TGT_BIOS;
        else
            g_tftp_tgt = TFTP_TGT_DRVA;

        g_tftp_blk       = 0u;
        g_tftp_bytes     = 0u;
        g_tftp_peer_port = src_port;
        wr_be16(ack + 2u, 0u);
        send_udp(src_mac, src_ip, PORT_TFTP, src_port, ack, 4u);
    } else if (op == TFTP_OP_DATA && g_tftp_tgt != TFTP_TGT_NONE && src_port == g_tftp_peer_port) {
        uint16_t blk = rd_be16(pay + 2u);
        uint16_t dlen = (uint16_t)(plen - 4u);
        if (blk == (uint16_t)(g_tftp_blk + 1u)) {
            store_upload_bytes(g_tftp_tgt, g_tftp_bytes, pay + 4u, dlen);
            g_tftp_bytes += dlen;
            g_tftp_blk = blk;
        }
        wr_be16(ack + 2u, blk);
        send_udp(src_mac, src_ip, PORT_TFTP, src_port, ack, 4u);
        if (dlen < 512u) {
            uint8_t tgt = g_tftp_tgt;
            uint32_t tot = g_tftp_bytes;
            g_tftp_tgt = TFTP_TGT_NONE;
            commit_uploaded_image(tgt, tot);
        }
    }
}

static void handle_udp(const uint8_t src_mac[6], const uint8_t src_ip[4],
                       const uint8_t *udp, uint16_t ulen)
{
    if (ulen < 8u) return;
    uint16_t sport = rd_be16(udp + 0u);
    uint16_t dport = rd_be16(udp + 2u);
    uint16_t len   = rd_be16(udp + 4u);
    if (len < 8u || len > ulen) return;
    const uint8_t *pay = udp + 8u;
    uint16_t plen = (uint16_t)(len - 8u);

    if (dport == PORT_TFTP) {
        handle_tftp(src_mac, src_ip, sport, pay, plen);
    } else if (dport == PORT_SIO_B) {
        /* Z80-SIO Channel B Serial-over-UDP / RM-Net Bridge */
        mem_cp(g_siob_peer_mac, src_mac, 6u);
        mem_cp(g_siob_peer_ip,  src_ip,  4u);
        g_siob_peer_port  = sport;
        g_siob_peer_valid = 1u;
        for (uint16_t i = 0u; i < plen; ++i) {
            if ((NMB_STAT & NMB_STAT_CHB_FULL) == 0u)
                NMB_CHB_DATA = pay[i];
        }
        /* Echo confirmation or forward pending TX immediately */
        send_udp(src_mac, src_ip, PORT_SIO_B, sport, pay, plen);
    } else if (dport == PORT_KVM_UDP) {
        if (str_starts(pay, plen, "OSD")) {
            g_pn.osd_visible ^= 1u;
            nmb_apply_ctrl();
            kvm_osd_redraw();
        } else if (str_starts(pay, plen, "RST")) {
            nmb_reset_pulse();
        }
        static const uint8_t ok_msg[2] = {'O', 'K'};
        send_udp(src_mac, src_ip, PORT_KVM_UDP, sport, ok_msg, 2u);
    }
}

static void handle_tcp(const uint8_t src_mac[6], const uint8_t src_ip[4],
                       const uint8_t *tcp, uint16_t tlen)
{
    if (tlen < 20u) return;
    uint16_t sport = rd_be16(tcp + 0u);
    uint16_t dport = rd_be16(tcp + 2u);
    if (dport != PORT_HTTP) return;

    uint32_t seq   = rd_be32(tcp + 4u);
    uint8_t  doff  = (uint8_t)((tcp[12] >> 4) * 4u);
    uint8_t  flags = tcp[13];
    if (doff < 20u || doff > tlen) return;
    const uint8_t *pay = tcp + doff;
    uint16_t plen = (uint16_t)(tlen - doff);

    if (flags & 0x04u) { /* RST */
        g_tcp_state = 0u;
        g_http_put_tgt = 0u;
        return;
    }
    if (flags & 0x02u) { /* SYN */
        mem_cp(g_tcp_peer_mac, src_mac, 6u);
        mem_cp(g_tcp_peer_ip,  src_ip,  4u);
        g_tcp_peer_port = sport;
        g_tcp_ack = seq + 1u;
        g_tcp_seq = 0x18600100u;
        g_tcp_state = 1u;
        g_http_put_tgt = 0u;
        g_http_put_len = 0u;
        g_http_put_got = 0u;
        send_tcp(src_mac, src_ip, PORT_HTTP, sport, g_tcp_seq, g_tcp_ack, 0x12u, 0, 0u); /* SYN+ACK */
        g_tcp_seq += 1u;
        return;
    }
    if (g_tcp_state != 1u || sport != g_tcp_peer_port)
        return;

    if (plen > 0u) {
        g_tcp_ack = seq + plen;
        if (g_http_put_tgt != 0u) {
            store_upload_bytes(g_http_put_tgt, g_http_put_got, pay, plen);
            g_http_put_got += plen;
            send_tcp(src_mac, src_ip, PORT_HTTP, sport, g_tcp_seq, g_tcp_ack, 0x10u, 0, 0u);
        } else if (str_starts(pay, plen, "GET ")) {
            static const char hdr_p1[] =
                "HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n"
#ifdef TARGET_G1
                "{\"product\":\"PanoNimbus-G1\",\"video\":\"1280x1024\",\"ramdisk_mb\":24,\"ramdisk_mode\":\"";
#else
                "{\"product\":\"PanoNimbus\",\"video\":\"1280x1024\",\"ramdisk_mb\":64,\"ramdisk_mode\":\"";
#endif
            static const char hdr_p2[] = "\",\"fpu_8087\":";
            static const char hdr_p3[] = ",\"ibm_util\":";
            static const char hdr_p4[] = ",\"status\":\"ok\"}\n";
            uint8_t rbuf[200];
            uint16_t rlen = 0u;
            for (uint32_t i = 0u; hdr_p1[i]; ++i) rbuf[rlen++] = (uint8_t)hdr_p1[i];
#ifdef TARGET_G1
            const char *rm = g_pn.ramdisk_mode ? "1x24M" : "2x12M";
#else
            const char *rm = g_pn.ramdisk_mode ? "1x64M" : "2x32M";
#endif
            for (uint32_t i = 0u; rm[i]; ++i) rbuf[rlen++] = (uint8_t)rm[i];
            for (uint32_t i = 0u; hdr_p2[i]; ++i) rbuf[rlen++] = (uint8_t)hdr_p2[i];
            rbuf[rlen++] = g_pn.fpu_en ? '1' : '0';
            for (uint32_t i = 0u; hdr_p3[i]; ++i) rbuf[rlen++] = (uint8_t)hdr_p3[i];
            rbuf[rlen++] = g_pn.util_en ? '1' : '0';
            for (uint32_t i = 0u; hdr_p4[i]; ++i) rbuf[rlen++] = (uint8_t)hdr_p4[i];
            send_tcp(src_mac, src_ip, PORT_HTTP, sport, g_tcp_seq, g_tcp_ack, 0x19u,
                     rbuf, rlen); /* FIN+PSH+ACK */
            g_tcp_seq += rlen + 1u;
            g_tcp_state = 0u;
        } else if (str_starts(pay, plen, "PUT /")) {
            g_http_put_tgt = str_starts(pay + 5u, plen - 5u, "drvb") ? TFTP_TGT_DRVB :
                             str_starts(pay + 5u, plen - 5u, "sasi") ? TFTP_TGT_SASI :
                             str_starts(pay + 5u, plen - 5u, "bios") ? TFTP_TGT_BIOS : TFTP_TGT_DRVA;
            g_http_put_got = 0u;
            /* Locate \r\n\r\n body start if present in first segment */
            for (uint16_t i = 0u; i + 3u < plen; ++i) {
                if (pay[i] == '\r' && pay[i+1] == '\n' && pay[i+2] == '\r' && pay[i+3] == '\n') {
                    uint16_t body_off = (uint16_t)(i + 4u);
                    if (body_off < plen) {
                        store_upload_bytes(g_http_put_tgt, 0u, pay + body_off, (uint32_t)(plen - body_off));
                        g_http_put_got = (uint32_t)(plen - body_off);
                    }
                    break;
                }
            }
            send_tcp(src_mac, src_ip, PORT_HTTP, sport, g_tcp_seq, g_tcp_ack, 0x10u, 0, 0u);
        } else {
            send_tcp(src_mac, src_ip, PORT_HTTP, sport, g_tcp_seq, g_tcp_ack, 0x11u, 0, 0u);
            g_tcp_state = 0u;
        }
    }
    if (flags & 0x01u) { /* FIN */
        g_tcp_ack += 1u;
        if (g_http_put_tgt != 0u) {
            uint8_t tgt = g_http_put_tgt;
            uint32_t got = g_http_put_got;
            g_http_put_tgt = 0u;
            commit_uploaded_image(tgt, got);
            static const char ok[] = "HTTP/1.0 200 OK\r\n\r\nOK\n";
            uint16_t olen = (uint16_t)(sizeof(ok) - 1u);
            send_tcp(src_mac, src_ip, PORT_HTTP, sport, g_tcp_seq, g_tcp_ack, 0x19u,
                     (const uint8_t *)ok, olen);
            g_tcp_seq += olen + 1u;
        } else {
            send_tcp(src_mac, src_ip, PORT_HTTP, sport, g_tcp_seq, g_tcp_ack, 0x11u, 0, 0u);
            g_tcp_seq += 1u;
        }
        g_tcp_state = 0u;
    }
}

static void mem_zero(uint8_t *dst, uint32_t n)
{
    for (uint32_t i = 0u; i < n; ++i) dst[i] = 0u;
}

static int mdio_wait(void)
{
    uint32_t t0 = SYS_TIME_LO;
    while ((ETH_STATUS & ETH_STAT_MDIO_BSY) != 0u) {
        if ((uint32_t)(SYS_TIME_LO - t0) > 5000u)
            return -1;
    }
    return 0;
}

static uint16_t mdio_read(uint8_t phy, uint8_t reg)
{
    if (mdio_wait() != 0)
        return 0xFFFFu;
    ETH_MDIO_CMD = (((uint32_t)phy & 0x1Fu) << 5) | (reg & 0x1Fu) | ETH_MDIO_READ;
    if (mdio_wait() != 0)
        return 0xFFFFu;
    return (uint16_t)(ETH_MDIO_DATA & 0xFFFFu);
}

static void mdio_write(uint8_t phy, uint8_t reg, uint16_t val)
{
    if (mdio_wait() != 0)
        return;
    ETH_MDIO_CMD = ((uint32_t)val << 16) | (((uint32_t)phy & 0x1Fu) << 5) | (reg & 0x1Fu);
    (void)mdio_wait();
}

static void eth_sync_speed(void)
{
#ifndef TARGET_G1
    if (!g_phy_found)
        return;
    if (mdio_read(g_phy_addr, 2u) == 0x0141u) {
        uint16_t ssr = mdio_read(g_phy_addr, 17u);
        uint32_t ctrl = ETH_CTRL;
        if (((ssr >> 14) & 3u) == 2u)
            ctrl |= ETH_CTRL_GMII;
        else
            ctrl &= ~ETH_CTRL_GMII;
        ETH_CTRL = ctrl;
    }
#endif
}

static int phy_link_up(void)
{
    if (!g_phy_found)
        return 1;
    (void)mdio_read(g_phy_addr, 1u);
    uint16_t bmsr = mdio_read(g_phy_addr, 1u);
    int up = (bmsr != 0xFFFFu && bmsr != 0x0000u && (bmsr & (1u << 2)) != 0u);
    if (up)
        eth_sync_speed();
    return up;
}

static void send_grat_arp(void)
{
    static const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    mem_cp(g_tx_buf + 0u, bcast, 6u);
    mem_cp(g_tx_buf + 6u, g_pn.mac, 6u);
    wr_be16(g_tx_buf + 12u, ETH_TYPE_ARP);
    uint8_t *rep = g_tx_buf + 14u;
    wr_be16(rep + 0u, 1u);
    wr_be16(rep + 2u, ETH_TYPE_IPV4);
    rep[4] = 6u; rep[5] = 4u;
    wr_be16(rep + 6u, 1u);
    mem_cp(rep + 8u,  g_pn.mac, 6u);
    mem_cp(rep + 14u, g_pn.ip,  4u);
    mem_cp(rep + 18u, bcast,    6u);
    mem_cp(rep + 24u, g_pn.ip,  4u);
    eth_tx(g_tx_buf, 42u);
}

static void send_dhcp(uint8_t msg_type)
{
    static const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    static const uint8_t zero_ip[4] = { 0u, 0u, 0u, 0u };
    static const uint8_t bcast_ip[4] = { 255u, 255u, 255u, 255u };
    static const char host[] = "panonimbus";

    uint8_t *d = g_tx_buf + 42u;
    mem_zero(d, 300u);
    d[0] = 1u; d[1] = 1u; d[2] = 6u; d[3] = 0u;
    wr_be32(d + 4u, DHCP_XID);
    wr_be16(d + 10u, 0x8000u); /* Broadcast flag */
    mem_cp(d + 28u, g_pn.mac, 6u);
    wr_be32(d + 236u, DHCP_COOKIE);

    uint16_t o = 240u;
    d[o++] = 53u; d[o++] = 1u; d[o++] = msg_type;
    if (msg_type == 3u) {
        d[o++] = 50u; d[o++] = 4u; mem_cp(d + o, g_dhcp_offer_ip, 4u); o = (uint16_t)(o + 4u);
        d[o++] = 54u; d[o++] = 4u; mem_cp(d + o, g_dhcp_srv, 4u);      o = (uint16_t)(o + 4u);
    }
    d[o++] = 12u; d[o++] = 10u;
    mem_cp(d + o, (const uint8_t *)host, 10u); o = (uint16_t)(o + 10u);
    d[o++] = 55u; d[o++] = 2u; d[o++] = 1u; d[o++] = 3u;
    d[o++] = 255u;
    if (o < 300u)
        o = 300u;

    /* Build Ethernet + IPv4 + UDP header with src_ip = 0.0.0.0 */
    mem_cp(g_tx_buf + 0u, bcast, 6u);
    mem_cp(g_tx_buf + 6u, g_pn.mac, 6u);
    wr_be16(g_tx_buf + 12u, ETH_TYPE_IPV4);
    uint8_t *ip = g_tx_buf + 14u;
    ip[0] = 0x45u; ip[1] = 0u;
    wr_be16(ip + 2u, (uint16_t)(28u + o));
    wr_be16(ip + 4u, 0x1860u);
    wr_be16(ip + 6u, 0x4000u);
    ip[8] = 64u; ip[9] = IP_PROTO_UDP;
    ip[10] = 0u; ip[11] = 0u;
    mem_cp(ip + 12u, zero_ip, 4u);
    mem_cp(ip + 16u, bcast_ip, 4u);
    wr_be16(ip + 10u, ip_csum(ip, 20u, 0u));

    uint8_t *udp = g_tx_buf + 34u;
    wr_be16(udp + 0u, PORT_DHCP_C);
    wr_be16(udp + 2u, PORT_DHCP_S);
    wr_be16(udp + 4u, (uint16_t)(8u + o));
    wr_be16(udp + 6u, 0u);
    eth_tx(g_tx_buf, (uint16_t)(42u + o));
}

static void handle_dhcp(const uint8_t src_ip[4], const uint8_t *pay, uint16_t plen)
{
    if (plen < 244u || pay[0] != 2u || rd_be32(pay + 4u) != DHCP_XID ||
        rd_be32(pay + 236u) != DHCP_COOKIE)
        return;

    uint8_t msg_type = 0u;
    uint8_t srv_id[4] = { 0u, 0u, 0u, 0u };
    uint8_t has_srv = 0u;
    uint16_t o = 240u;
    while (o < plen) {
        uint8_t opt = pay[o++];
        if (opt == 255u) break;
        if (opt == 0u) continue;
        if (o >= plen) break;
        uint8_t olen = pay[o++];
        if ((uint16_t)(o + olen) > plen) break;
        if (opt == 53u && olen >= 1u) {
            msg_type = pay[o];
        } else if (opt == 54u && olen >= 4u) {
            mem_cp(srv_id, pay + o, 4u);
            has_srv = 1u;
        }
        o = (uint16_t)(o + olen);
    }

    const uint8_t *yiaddr = pay + 16u;
    if (yiaddr[0] == 0u && yiaddr[1] == 0u && yiaddr[2] == 0u && yiaddr[3] == 0u)
        return;

    if (msg_type == 2u && g_net_state == NET_DHCP_DISC) {
        mem_cp(g_dhcp_offer_ip, yiaddr, 4u);
        mem_cp(g_dhcp_srv, has_srv ? srv_id : src_ip, 4u);
        g_net_state = NET_DHCP_REQ;
        g_net_t_tx  = SYS_TIME_LO;
        send_dhcp(3u);
    } else if (msg_type == 5u && (g_net_state == NET_DHCP_REQ || g_net_state == NET_DHCP_DISC)) {
        mem_cp(g_pn.ip, yiaddr, 4u);
        g_net_state = NET_READY;
        send_grat_arp();
        uart_puts("[NET] DHCP IP ");
        uart_put_ip(g_pn.ip);
        uart_puts(" (TFTP:69 HTTP:80 SIOB:6186)\n");
        kvm_osd_redraw();
    }
}

void net_init(void)
{
    /* Reset MAC rings safely without ever dropping eth_rst_n! */
    ETH_CTRL = ETH_CTRL_RST;
    for (volatile int i = 0; i < 32; ++i) {
    }
    ETH_CTRL = ETH_CTRL_RX_EN | ETH_CTRL_TX_EN;

    /* Scan MDIO addresses 1..31 then 0 for a real Ethernet PHY */
    g_phy_found = 0u;
    for (uint8_t a = 1u; a <= 32u; ++a) {
        uint8_t p = (uint8_t)(a & 31u);
        uint16_t id = mdio_read(p, 2u);
        if (id != 0xFFFFu && id != 0x0000u) {
            g_phy_addr  = p;
            g_phy_found = 1u;
            uint16_t bmcr = mdio_read(p, 0u);
            if (bmcr != 0xFFFFu && (bmcr & 0x0C00u) != 0u)
                mdio_write(p, 0u, (uint16_t)((bmcr & ~0x0C00u) | 0x1200u));
            mem_zero(g_pn.ip, 4u);
            g_pn.eth_link = 0u;
            g_net_state   = NET_WAIT_LINK;
            g_net_t_poll  = SYS_TIME_LO;
            uart_puts("[NET] PHY addr=");
            uart_puthex(p);
            uart_puts(" ID=0x");
            uart_puthex(id);
            uart_puts(", waiting for link\n");
            return;
        }
    }

    /* No MDIO PHY (Verilator simulation): RFC 5737 TEST-NET-1 static IP 192.0.2.186 */
    g_pn.ip[0] = 192u; g_pn.ip[1] = 0u; g_pn.ip[2] = 2u; g_pn.ip[3] = 186u;
    g_pn.eth_link = 1u;
    g_net_state   = NET_READY;
    uart_puts("[NET] Ethernet ready (IP 192.0.2.186, TFTP:69 HTTP:80 SIOB:6186)\n");
}

void net_poll(void)
{
    uint32_t now = SYS_TIME_LO;

    /* Non-blocking MDIO link-up & DHCP state machine (real hardware only) */
    if (g_phy_found) {
        if (g_net_state == NET_WAIT_LINK) {
            if ((uint32_t)(now - g_net_t_poll) >= 250000u) {
                g_net_t_poll = now;
                if (phy_link_up()) {
                    g_pn.eth_link = 1u;
                    g_net_state   = NET_LINK_SETTLE;
                    g_net_t_state = now;
                    uart_puts("[NET] Link UP, settling...\n");
                    kvm_osd_redraw();
                }
            }
        } else if (g_net_state == NET_LINK_SETTLE) {
            if ((uint32_t)(now - g_net_t_state) >= 500000u) {
                g_net_state   = NET_DHCP_DISC;
                g_net_t_state = now;
                g_net_t_tx    = now;
                g_net_t_poll  = now;
                send_dhcp(1u);
            }
        } else {
            /* Periodic link-drop detection while leasing or active */
            if ((uint32_t)(now - g_net_t_poll) >= 1000000u) {
                g_net_t_poll = now;
                if (!phy_link_up()) {
                    mem_zero(g_pn.ip, 4u);
                    g_pn.eth_link = 0u;
                    g_net_state   = NET_WAIT_LINK;
                    uart_puts("[NET] Link DOWN\n");
                    kvm_osd_redraw();
                    return;
                }
            }
            if (g_net_state == NET_DHCP_DISC || g_net_state == NET_DHCP_REQ) {
                if ((uint32_t)(now - g_net_t_state) >= 20000000u) {
                    g_pn.ip[0] = 169u; g_pn.ip[1] = 254u;
                    g_pn.ip[2] = g_pn.mac[4]; g_pn.ip[3] = g_pn.mac[5];
                    g_net_state = NET_READY;
                    send_grat_arp();
                    uart_puts("[NET] DHCP timeout, APIPA ");
                    uart_put_ip(g_pn.ip);
                    uart_puts("\n");
                    kvm_osd_redraw();
                } else if ((uint32_t)(now - g_net_t_tx) >= 2000000u) {
                    g_net_t_tx = now;
                    send_dhcp((g_net_state == NET_DHCP_REQ) ? 3u : 1u);
                }
            }
        }
    }

    /* Forward any Nimbus Z80-SIO Ch B TX bytes out over UDP port 6186 */
    if (g_siob_peer_valid && (NMB_STAT & NMB_STAT_CHB_EMP) == 0u) {
        uint8_t sbuf[32];
        uint16_t n = 0u;
        while (n < 32u && (NMB_STAT & NMB_STAT_CHB_EMP) == 0u) {
            uint32_t v = NMB_CHB_DATA;
            if ((v & 0x100u) == 0u) break;
            sbuf[n++] = (uint8_t)(v & 0xFFu);
        }
        if (n > 0u)
            send_udp(g_siob_peer_mac, g_siob_peer_ip, PORT_SIO_B, g_siob_peer_port, sbuf, n);
    }

    int len = eth_rx(g_rx_buf, sizeof(g_rx_buf));
    if (len < 42)
        return;

    uint16_t etype = rd_be16(g_rx_buf + 12u);
    if (etype == ETH_TYPE_ARP) {
        if (g_pn.ip[0] == 0u)
            return;
        const uint8_t *arp = g_rx_buf + 14u;
        if (rd_be16(arp + 6u) == 1u &&
            arp[24] == g_pn.ip[0] && arp[25] == g_pn.ip[1] &&
            arp[26] == g_pn.ip[2] && arp[27] == g_pn.ip[3]) {
            /* Reply to ARP request */
            mem_cp(g_tx_buf + 0u, arp + 8u, 6u);
            mem_cp(g_tx_buf + 6u, g_pn.mac, 6u);
            wr_be16(g_tx_buf + 12u, ETH_TYPE_ARP);
            uint8_t *rep = g_tx_buf + 14u;
            wr_be16(rep + 0u, 1u); wr_be16(rep + 2u, ETH_TYPE_IPV4);
            rep[4] = 6u; rep[5] = 4u; wr_be16(rep + 6u, 2u); /* Reply */
            mem_cp(rep + 8u,  g_pn.mac, 6u);
            mem_cp(rep + 14u, g_pn.ip,  4u);
            mem_cp(rep + 18u, arp + 8u, 6u);
            mem_cp(rep + 24u, arp + 14u, 4u);
            eth_tx(g_tx_buf, 42u);
        }
        return;
    }

    if (etype != ETH_TYPE_IPV4)
        return;
    const uint8_t *ip = g_rx_buf + 14u;
    if ((ip[0] >> 4) != 4u) return;
    uint16_t ihl = (uint16_t)((ip[0] & 0x0Fu) * 4u);
    uint16_t tot = rd_be16(ip + 2u);
    if (ihl < 20u || tot < ihl || (int)(14u + tot) > len) return;

    const uint8_t *src_mac = g_rx_buf + 6u;
    const uint8_t *src_ip  = ip + 12u;
    const uint8_t *pay     = ip + ihl;
    uint16_t plen = (uint16_t)(tot - ihl);

    /* Accept DHCP OFFER/ACK on UDP port 68 before checking destination IP */
    if (ip[9] == IP_PROTO_UDP && plen >= 8u && rd_be16(pay + 2u) == PORT_DHCP_C) {
        uint16_t ulen = rd_be16(pay + 4u);
        if (ulen >= 8u && ulen <= plen)
            handle_dhcp(src_ip, pay + 8u, (uint16_t)(ulen - 8u));
        return;
    }

    if (g_pn.ip[0] == 0u ||
        ip[16] != g_pn.ip[0] || ip[17] != g_pn.ip[1] ||
        ip[18] != g_pn.ip[2] || ip[19] != g_pn.ip[3])
        return;

    if (ip[9] == IP_PROTO_ICMP && plen >= 8u && pay[0] == 8u) {
        /* ICMP Echo Reply */
        send_ipv4_hdr(src_mac, src_ip, IP_PROTO_ICMP, plen);
        uint8_t *icmp = g_tx_buf + 34u;
        mem_cp(icmp, pay, plen);
        icmp[0] = 0u; /* Echo Reply */
        icmp[2] = 0u; icmp[3] = 0u;
        wr_be16(icmp + 2u, ip_csum(icmp, plen, 0u));
        eth_tx(g_tx_buf, (uint16_t)(34u + plen));
    } else if (ip[9] == IP_PROTO_UDP) {
        handle_udp(src_mac, src_ip, pay, plen);
    } else if (ip[9] == IP_PROTO_TCP) {
        handle_tcp(src_mac, src_ip, pay, plen);
    }
}
