"""
Z80 test program for the end-to-end test: draws a SCREEN 5 (GRAPHIC4)
picture with the command engine, two 16x16 sprites, and every frame
  - scrolls the top part (R#23 = frame counter) and resets the scroll at a
    line interrupt (R#19), polled with interrupts disabled: a raster split
  - moves sprite 0, cycles palette entry 1, draws a moving HMMV block,
  - toggles LMMV with XOR (logical operation) on a strip.
openMSX runs it from RAM (C-BIOS MSX2+) while record.tcl records the VDP
port accesses with their times; the replay must reproduce openMSX's
screenshots.

    python3 gen_selftest.py <program.bin> <loader.tcl>
"""
import sys

ORG = 0x8000
CNT = 0xC000                 # frame counter (RAM, page 3)


class Asm:
    def __init__(self):
        self.code = bytearray()
        self.labels = {}
        self.fix = []        # (pos, label, kind)

    def b(self, *bs):
        self.code += bytes(bs)

    def label(self, name):
        self.labels[name] = ORG + len(self.code)

    def jr(self, op, name):
        self.b(op, 0)
        self.fix.append((len(self.code) - 1, name, "rel"))

    def abs16(self, op, name):
        self.b(op, 0, 0)
        self.fix.append((len(self.code) - 2, name, "abs"))

    def ld_hl(self, name):
        self.abs16(0x21, name)

    def finish(self):
        for pos, name, kind in self.fix:
            t = self.labels[name]
            if kind == "rel":
                d = t - (ORG + pos + 1)
                assert -128 <= d <= 127, name
                self.code[pos] = d & 0xFF
            else:
                self.code[pos] = t & 0xFF
                self.code[pos + 1] = t >> 8
        return bytes(self.code)

    # ---- MSX VDP helpers ----
    def lda(self, n):            self.b(0x3E, n & 0xFF)
    def out(self, p):            self.b(0xD3, p)

    def reg(self, r, v):
        self.lda(v); self.out(0x99); self.lda(0x80 | r); self.out(0x99)

    def vram_addr(self, addr):   # write address (17 bits)
        self.reg(14, addr >> 14)
        self.lda(addr & 0xFF); self.out(0x99)
        self.lda(((addr >> 8) & 0x3F) | 0x40); self.out(0x99)

    def otir(self, name, n, port):
        self.ld_hl(name); self.b(0x06, n, 0x0E, port, 0xED, 0xB3)

    def wait_ce(self):
        self.reg(15, 2)
        here = f"ce{len(self.code)}"
        self.label(here)
        self.b(0xDB, 0x99, 0xE6, 0x01)          # IN A,(99h) / AND 1
        self.jr(0x20, here)                      # JR NZ
        self.reg(15, 0)

    def command(self, regs_from_36):             # R#36.. via R#17 indirect
        self.reg(17, 36)
        for v in regs_from_36:
            self.lda(v); self.out(0x9B)

    def hmmv(self, x, y, w, h, col):
        self.command([x & 0xFF, x >> 8, y & 0xFF, y >> 8, w & 0xFF, w >> 8, h & 0xFF, h >> 8, col, 0, 0xC0])
        self.wait_ce()


def program():
    a = Asm()
    data = {}
    a.b(0xF3)                                    # DI
    a.reg(9, 0x80)                               # 212 lines, NTSC
    a.reg(0, 0x06 | 0x10)                        # GRAPHIC4, IE1
    a.reg(1, 0x62)                               # display, IE0, 16x16 sprites
    a.reg(2, 0x1F)                               # page 0
    a.reg(5, 0xEF); a.reg(11, 0x00)              # sprite attributes 7600h (colours 7400h)
    a.reg(6, 0x0F)                               # sprite patterns 7800h
    a.reg(7, 0x04)                               # border colour 4
    a.reg(8, 0x08)                               # VR
    a.reg(19, 100)                               # line interrupt
    a.reg(23, 0)
    # palette: 16 entries
    pal = [(0, 0, 0), (7, 0, 0), (0, 7, 0), (0, 0, 7), (7, 7, 0), (7, 0, 7), (0, 7, 7), (7, 7, 7),
           (3, 1, 0), (5, 3, 1), (1, 3, 5), (2, 5, 2), (6, 2, 4), (4, 4, 4), (2, 2, 2), (6, 6, 6)]
    a.reg(16, 0)
    data["pal"] = bytes(b for r, g, bb in pal for b in ((r << 4) | bb, g))
    a.otir("pal", 32, 0x9A)
    # background: horizontal stripes and vertical bars
    for i in range(8):
        a.hmmv(0, i * 27, 256, 27, 0x11 * (8 + i))
    for i in range(16):
        a.hmmv(i * 16, 120, 8, 60, 0x11 * i)
    # sprites: pattern 0 = solid 16x16, colours, attributes
    data["spat"] = bytes([0xFF] * 32)
    a.vram_addr(0x7800); a.otir("spat", 32, 0x98)
    data["scol"] = bytes([0x0F] * 16 + [0x02] * 8 + [0x05] * 8)
    a.vram_addr(0x7400); a.otir("scol", 32, 0x98)
    data["sat"] = bytes([50, 20, 0, 0, 140, 100, 0, 0, 216, 0, 0, 0])
    a.vram_addr(0x7600); a.otir("sat", 12, 0x98)
    a.b(0xAF, 0x32, CNT & 0xFF, CNT >> 8)        # XOR A / LD (CNT),A

    a.label("main")
    # wait for the vertical blanking flag (S#0 bit 7)
    a.reg(15, 0)
    a.label("vb")
    a.b(0xDB, 0x99, 0xE6, 0x80)
    a.jr(0x28, "vb")
    # frame counter
    a.b(0x3A, CNT & 0xFF, CNT >> 8, 0x3C, 0x32, CNT & 0xFF, CNT >> 8)   # LD A,(CNT) / INC A / LD (CNT),A
    # top part scroll: R#23 = counter
    a.out(0x99); a.lda(0x80 | 23); a.out(0x99)
    # sprite 0 x = counter: 7601h
    a.vram_addr(0x7601)
    a.b(0x3A, CNT & 0xFF, CNT >> 8); a.out(0x98)
    # palette entry 1 red level = counter & 7
    a.reg(16, 1)
    a.b(0x3A, CNT & 0xFF, CNT >> 8, 0xE6, 0x07, 0x07, 0x07, 0x07, 0x07)   # AND 7 / RLCA x4
    a.out(0x9A); a.lda(0); a.out(0x9A)
    # moving block: HMMV x = counter, y = 190, 16x12, colour = counter
    a.reg(17, 36)
    a.b(0x3A, CNT & 0xFF, CNT >> 8); a.out(0x9B)      # DX low = counter
    for v in [0, 190, 0, 16, 0, 12, 0]:
        a.lda(v); a.out(0x9B)
    a.b(0x3A, CNT & 0xFF, CNT >> 8); a.out(0x9B)      # colour
    a.lda(0); a.out(0x9B); a.lda(0xC0); a.out(0x9B)
    a.wait_ce()
    # XOR strip: LMMV 64x4 at (96, 206), colour 5, XOR
    a.command([96, 0, 206, 0, 64, 0, 4, 0, 5, 0, 0x83])
    a.wait_ce()
    # wait for the line interrupt flag (S#1 bit 0), then reset the scroll
    a.reg(15, 1)
    a.label("li")
    a.b(0xDB, 0x99, 0x0F)                        # IN A,(99h) / RRCA
    a.jr(0x30, "li")                             # JR NC
    a.reg(23, 0)
    a.reg(15, 0)
    a.abs16(0xC3, "main")

    for name, d in data.items():
        a.label(name)
        a.code += d
    return a.finish()


if __name__ == "__main__":
    prog = program()
    with open(sys.argv[1], "wb") as f:
        f.write(prog)
    with open(sys.argv[2], "w") as f:
        f.write(f"""# load and start the test program once C-BIOS has booted
after time 2 {{
    set fd [open {{{sys.argv[1]}}} rb]
    fconfigure $fd -translation binary
    debug write_block memory 0x{ORG:04X} [read $fd]
    close $fd
    reg pc 0x{ORG:04X}
    puts stderr "test program started ({len(prog)} bytes)"
}}
""")
    print(f"{len(prog)} bytes")
