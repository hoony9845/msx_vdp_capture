# Record every Z80 access to the VDP ports (98h-9Bh) with its time, the VDP
# interrupt edges and a raw screenshot every N frames (format: host/replay.c).
#
# Environment:
#   CAP_RECORD      output directory (trace.txt + <name>.png)
#   CAP_SHOT_EVERY  screenshot interval in frames (default 30)
#   CAP_FRAMES      stop after this many frames
#   CAP_EXTRA       optional extra script (e.g. a program loader)
#   CAP_PORTS       port ranges to record, e.g. "0x98-0x9B 0x60-0x6F"
#                   (default 0x98-0x9B)
#   CAP_INT         "wired": /INT edges as the slot sees them (the Z80's
#                   pending interrupt, any source); default: the MSX VDP's
#                   own interrupt sources
#   CAP_VIDEOSOURCE screenshot source, e.g. GFX9000
#   CAP_SHOT_OPTS   screenshot options (default -raw; V9990: -raw -doublesize)

set ::rec_dir   $::env(CAP_RECORD)
set ::rec_every [expr {[info exists ::env(CAP_SHOT_EVERY)] ? $::env(CAP_SHOT_EVERY) : 30}]
set ::rec_limit [expr {[info exists ::env(CAP_FRAMES)] ? $::env(CAP_FRAMES) : 600}]
set ::rec_frame 0
file mkdir $::rec_dir
set ::rec_fd [open [file join $::rec_dir trace.txt] w]
fconfigure $::rec_fd -buffering full

# Z80 clock count (3579545 Hz) of the current emulated time
proc rec_clk {} { return [expr {wide([machine_info time] * 3579545.0 + 0.5)}] }

proc rec_write {} {
    puts $::rec_fd [format "w %02X %02X %d" [expr {$::wp_last_address & 0xFF}] $::wp_last_value [rec_clk]]
}
proc rec_read {} {
    puts $::rec_fd [format "r %02X %d" [expr {$::wp_last_address & 0xFF}] [rec_clk]]
}
# /INT is shared: both VDP interrupt sources pull it low
proc rec_irq {probe} {
    if {[debug probe read $probe] == 1} { puts $::rec_fd "i [rec_clk]" }
}

proc rec_next_frame {} {
    incr ::rec_frame
    if {$::rec_frame % $::rec_every == 0} {
        set name [format "f%06d" $::rec_frame]
        set opts [expr {[info exists ::env(CAP_SHOT_OPTS)] ? $::env(CAP_SHOT_OPTS) : "-raw"}]
        screenshot {*}$opts [file join $::rec_dir "$name.png"]
        puts $::rec_fd "s $name [rec_clk]"
    }
    if {$::rec_frame >= $::rec_limit} {
        close $::rec_fd
        puts stderr "recorded $::rec_frame frames into $::rec_dir"
        exit
    }
    after frame rec_next_frame
}

set ::rec_ports [expr {[info exists ::env(CAP_PORTS)] ? $::env(CAP_PORTS) : "0x98-0x9B"}]
foreach range $::rec_ports {
    lassign [split $range -] lo hi
    debug set_watchpoint write_io [list $lo $hi] {} rec_write
    debug set_watchpoint read_io  [list $lo $hi] {} rec_read
}
if {[info exists ::env(CAP_INT)] && $::env(CAP_INT) eq "wired"} {
    debug probe set_bp z80.pendingIRQ {} {rec_irq z80.pendingIRQ}
} else {
    debug probe set_bp VDP.IRQvertical {} {rec_irq VDP.IRQvertical}
    debug probe set_bp VDP.IRQhorizontal {} {rec_irq VDP.IRQhorizontal}
}
# cartridge video sources exist once the machine runs
if {[info exists ::env(CAP_VIDEOSOURCE)]} {
    after time 1 {
        if {[catch {set ::videosource $::env(CAP_VIDEOSOURCE)} err]} { puts stderr "ERROR: $err"; exit 1 }
    }
}
after frame rec_next_frame
if {[info exists ::env(CAP_EXTRA)] && $::env(CAP_EXTRA) ne ""} { source $::env(CAP_EXTRA) }
