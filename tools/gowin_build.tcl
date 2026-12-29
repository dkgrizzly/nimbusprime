# SPDX-License-Identifier: GPL-3.0-or-later
# NimbusPrime — Headless Gowin EDA (gw_sh) Synthesis / P&R Script

proc req_env {name {def ""}} {
    if {[info exists ::env($name)]} {
        return $::env($name)
    }
    return $def
}

set repo_dir   [pwd]
set top_mod    [req_env GOWIN_TOP "smoke_tp20k_top"]
set proj       [req_env GOWIN_PROJ "smoke_tp20k"]
set out_dir    [file normalize [req_env GOWIN_OUT_DIR "build/gowin_smoke"]]
set srcs       [req_env GOWIN_SRCS ""]
set cst_file   [req_env GOWIN_CST ""]
set sdc_file   [req_env GOWIN_SDC ""]
set inc_dirs   [req_env GOWIN_INC ""]
set mode       [req_env GOWIN_MODE "all"]
set vdefs      [req_env GOWIN_DEFS ""]

set abs_srcs {}
foreach f $srcs {
    if {$f ne ""} {
        lappend abs_srcs [file normalize [file join $repo_dir $f]]
    }
}
set abs_cst ""
if {$cst_file ne ""} {
    set abs_cst [file normalize [file join $repo_dir $cst_file]]
}
set abs_sdc ""
if {$sdc_file ne ""} {
    set abs_sdc [file normalize [file join $repo_dir $sdc_file]]
}
set abs_incs {}
foreach d [split $inc_dirs ";"] {
    if {$d ne ""} {
        lappend abs_incs [file normalize [file join $repo_dir $d]]
    }
}

file mkdir $out_dir
create_project -name $proj -dir $out_dir -pn GW2A-LV18PG256C8/I7 -device_version C -force

set boot_hex_src [file normalize [file join $repo_dir "build/boot.hex"]]
if {[file exists $boot_hex_src]} {
    set proj_build_dir [file join $out_dir $proj "build"]
    file mkdir $proj_build_dir
    file copy -force $boot_hex_src [file join $proj_build_dir "boot.hex"]
}

if {$vdefs ne ""} {
    set defs_file [file normalize [file join $out_dir "${proj}_defs.v"]]
    set df [open $defs_file w]
    foreach d [split $vdefs ";, "] {
        set d [string trim $d]
        if {$d ne ""} {
            puts $df "`define $d 1"
        }
    }
    close $df
    add_file $defs_file
}

foreach f $abs_srcs {
    add_file $f
}
if {$abs_cst ne ""} {
    add_file $abs_cst
}
if {$abs_sdc ne ""} {
    add_file $abs_sdc
}

set_option -top_module $top_mod
set_option -verilog_std sysv2017
set_option -use_mspi_as_gpio 1
set_option -use_sspi_as_gpio 1
set_option -use_ready_as_gpio 1
set_option -use_done_as_gpio 1
set_option -rw_check_on_ram 0
set_option -bit_compress 1
if {[llength $abs_incs] > 0} {
    set_option -include_path [join $abs_incs ";"]
}
if {$vdefs ne ""} {
    set_option -multi_file_compilation_unit 1
}

if {$mode eq "syn"} {
    run syn
} else {
    run all
}
exit
