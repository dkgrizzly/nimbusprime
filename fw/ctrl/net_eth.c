/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PanoNimbus Ethernet Driver Skeleton (Expanded to full IPv4/TFTP/HTTP/SIO-B bridge in M5) */

#include "regs.h"

void net_init(void)
{
    /* Reset MAC rings safely without touching eth_rst_n (Y13 CLK125 stays active!) */
    ETH_CTRL = ETH_CTRL_RST;
    for (volatile int i = 0; i < 32; ++i) {
    }
    ETH_CTRL = ETH_CTRL_RX_EN | ETH_CTRL_TX_EN;

    /* Default locally-configured IPv4 (192.0.2.186 RFC 5737 TEST-NET-1 placeholder) */
    g_pn.ip[0] = 192u; g_pn.ip[1] = 0u; g_pn.ip[2] = 2u; g_pn.ip[3] = 186u;
}

void net_poll(void)
{
    /* Full ARP/ICMP/UDP/TFTP/HTTP + SIO-B TCP/UDP bridge implemented in M5 */
}
