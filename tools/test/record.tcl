# Record every Z80 access to the VDP ports (98h-9Bh) with its time, the VDP
# interrupt edges and a raw screenshot every N frames (format: host/replay.c).
#
# Environment:
#   CAP_RECORD      output directory (trace.txt + <name>.png)
#   CAP_SHOT_EVERY  screenshot interval in frames (default 30)
#   CAP_FRAMES      stop after this many frames
#   CAP_EXTRA       optional extra script (e.g. a program loader)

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
        screenshot -raw [file join $::rec_dir "$name.png"]
        puts $::rec_fd "s $name [rec_clk]"
    }
    if {$::rec_frame >= $::rec_limit} {
        close $::rec_fd
        puts stderr "recorded $::rec_frame frames into $::rec_dir"
        exit
    }
    after frame rec_next_frame
}

debug set_watchpoint write_io {0x98 0x9B} {} rec_write
debug set_watchpoint read_io  {0x98 0x9B} {} rec_read
debug probe set_bp VDP.IRQvertical {} {rec_irq VDP.IRQvertical}
debug probe set_bp VDP.IRQhorizontal {} {rec_irq VDP.IRQhorizontal}
after frame rec_next_frame
if {[info exists ::env(CAP_EXTRA)]} { source $::env(CAP_EXTRA) }
