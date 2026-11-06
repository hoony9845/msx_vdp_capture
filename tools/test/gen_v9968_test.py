"""
Z80 program for the V9968 end-to-end test: plays a V9968 scene (a port
trace of msx_v9990's tools/compare/v9968/scenarios.py) the way MSX software
would, on the openMSX V9968 + geo3d fork, while record.tcl records the port
accesses with their times. The replay (--chip v9968) must reproduce the
fork's screenshots.

The trace becomes a byte table that a small interpreter runs with
interrupts disabled:
  w <port> <value>   OUT
  r <port>           IN
  wait_ce            poll geo3d's busy bit (8Dh), then the command engine's
                     CE (S#2)
  frame              wait for the V9968's frame interrupt: IE0 on, poll S#0
                     bit 7 (the read acknowledges it, as an interrupt
                     handler would); the snooper syncs on these edges
  shot               ignored (record.tcl takes the screenshots)
At the end it keeps waiting for frames. The MSX VDP's interrupt is switched
off, so /INT carries the V9968's frame interrupts only.

--base 98: the V9968 is the MSX's own VDP at 98h-9Fh (MSX2++ built-in, or
the cartridge with its DIP switch on 98h); the scene's ports are moved there.

    python3 gen_v9968_test.py <scene.txt> <program.bin> <loader.tcl> [--base 98]
"""
import sys

ORG = 0x8000
LIMIT = 0xF000
OP_IN, OP_WAIT, OP_FRAME, OP_END = 1, 2, 3, 4


BASE = 0x88


def table(trace_lines):
    t = bytearray()
    r1, latch, second = 0x00, 0, False
    for ln in trace_lines:
        ln = ln.split("#")[0].strip()
        if not ln:
            continue
        p = ln.split()
        if p[0] == "w":
            port, val = int(p[1], 16), int(p[2], 16)
            assert 0x88 <= port <= 0x8F, ln
            t += bytes((port - 0x88 + BASE, val))
            if port == 0x89:                    # follow R#1 (IE0 is ours)
                if second and val & 0x80 and (val & 0x3F) == 1:
                    r1 = latch
                second = not second
                latch = val
            elif port == 0x88:
                second = False
        elif p[0] == "r":
            t += bytes((OP_IN, int(p[1], 16) - 0x88 + BASE))
            if int(p[1], 16) in (0x88, 0x89):
                second = False
        elif p[0] == "wait_ce":
            t.append(OP_WAIT)
        elif p[0] == "frame":
            t += bytes((OP_FRAME, r1 | 0x20))
        elif p[0] == "shot":
            pass
        else:
            raise ValueError(ln)
    t += bytes((OP_END, r1 | 0x20))
    return t


def program(tab):
    c = bytearray()
    lab, fix = {}, []

    def b(*x):
        c.extend(x)

    def L(n):
        lab[n] = ORG + len(c)

    def jr(op, n):
        b(op, 0)
        fix.append((len(c) - 1, n, "rel"))

    def abs16(op, n):
        b(op, 0, 0)
        fix.append((len(c) - 2, n, "abs"))

    def out_a(port, v):
        b(0x3E, v, 0xD3, port)                  # LD A,v / OUT (port),A

    P1, PG = BASE + 1, BASE + 5                 # control/status, geo3d index

    def v_reg(r, v):                            # V9968 register through port 1
        out_a(P1, v)
        out_a(P1, 0x80 | r)

    b(0xF3)                                     # DI
    if BASE != 0x98:
        out_a(0x99, 0x40)                       # MSX VDP R#1: no IE0
        out_a(0x99, 0x81)
        b(0xDB, 0x99)                           # IN A,(99h): clear its F flag
    abs16(0x21, "table")                        # LD HL,table
    L("next")
    b(0x7E, 0x23)                               # LD A,(HL) / INC HL
    b(0xFE, OP_END + 1)                         # CP 5: ports are above
    jr(0x30, "do_out")                          # JR NC
    b(0xFE, OP_IN)
    jr(0x28, "do_in")                           # JR Z
    b(0xFE, OP_WAIT)
    jr(0x28, "do_wait")
    b(0xFE, OP_FRAME)
    jr(0x28, "do_frame")
    # OP_END: remember R#1 and wait for frames for ever
    b(0x7E)                                     # LD A,(HL)
    abs16(0x32, "endr1")                        # LD (endr1),A
    L("end")
    abs16(0x21, "endr1")
    abs16(0xCD, "frame")                        # CALL frame
    jr(0x18, "end")
    L("do_out")
    b(0x4F, 0x7E, 0x23, 0xED, 0x79)             # LD C,A / LD A,(HL) / INC HL / OUT (C),A
    jr(0x18, "next")
    L("do_in")
    b(0x4E, 0x23, 0xED, 0x78)                   # LD C,(HL) / INC HL / IN A,(C)
    jr(0x18, "next")
    L("do_wait")
    abs16(0xCD, "wait")
    jr(0x18, "next")
    L("do_frame")
    abs16(0xCD, "frame")
    jr(0x18, "next")

    L("frame")                                  # (HL) = R#1 with IE0; HL++
    v_reg(15, 0)
    b(0x7E, 0x23, 0xD3, P1)                     # LD A,(HL) / INC HL / OUT (port 1),A
    out_a(P1, 0x81)
    b(0xDB, P1)                                 # IN A,(port 1): stale flag
    L("fw")
    b(0xDB, P1, 0x07)                           # IN A,(port 1) / RLCA
    jr(0x30, "fw")                              # JR NC
    b(0xC9)

    L("wait")
    L("gw")
    b(0xDB, PG, 0x0F)                           # IN A,(geo3d) / RRCA: busy
    jr(0x38, "gw")                              # JR C
    v_reg(15, 2)
    L("cw")
    b(0xDB, P1, 0x0F)                           # S#2 / RRCA: CE
    jr(0x38, "cw")
    v_reg(15, 0)
    b(0xC9)

    L("endr1")
    b(0)
    L("table")
    c.extend(tab)
    for pos, n, kind in fix:
        tgt = lab[n]
        if kind == "rel":
            d = tgt - (ORG + pos + 1)
            assert -128 <= d <= 127, n
            c[pos] = d & 0xFF
        else:
            c[pos], c[pos + 1] = tgt & 0xFF, tgt >> 8
    assert ORG + len(c) <= LIMIT, f"program too large ({len(c)} bytes)"
    return bytes(c)


def main():
    global BASE
    if "--base" in sys.argv:
        BASE = int(sys.argv[sys.argv.index("--base") + 1], 16)
    prog = program(table(open(sys.argv[1]).read().splitlines()))
    with open(sys.argv[2], "wb") as f:
        f.write(prog)
    with open(sys.argv[3], "w") as f:
        f.write(f"""# load and start the test program once C-BIOS has booted
after time 2 {{
    set fd [open {{{sys.argv[2]}}} rb]
    fconfigure $fd -translation binary
    debug write_block memory 0x{ORG:04X} [read $fd]
    close $fd
    reg pc 0x{ORG:04X}
    puts stderr "test program started ({len(prog)} bytes)"
}}
""")
    print(f"{len(prog)} bytes")


if __name__ == "__main__":
    main()
