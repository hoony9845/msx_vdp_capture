"""
Single source of truth for the capture cartridge netlist.

Both gen_schematic.py and gen_pcb.py read this file, so the schematic and
the PCB always describe the same circuit (DRC checks schematic parity).
See docs/hardware.md for the reasoning behind the circuit.

The cartridge only listens: every slot signal it uses goes through a
74LVC245 (A = slot, B = RP2350, always enabled, always A -> B). Nothing is
driven back onto the MSX bus.
"""

PROJECT = "msx_vdp_capture"
LIB = "msx_vdp_capture"    # project symbol / footprint library nickname

# ---------------------------------------------------------------------------
# MSX cartridge slot (pin -> signal). Odd pins on the back (B.Cu),
# even pins on the front (F.Cu). Source: msx.org wiki "MSX Cartridge slot".
# ---------------------------------------------------------------------------
MSX_SLOT = {
    1: "CS1", 2: "CS2", 3: "CS12", 4: "SLTSL", 5: "RSV5", 6: "RFSH",
    7: "WAIT", 8: "INT", 9: "M1", 10: "BUSDIR", 11: "IORQ", 12: "MERQ",
    13: "WR", 14: "RD", 15: "RESET", 16: "RSV16", 17: "A9", 18: "A15",
    19: "A11", 20: "A10", 21: "A7", 22: "A6", 23: "A12", 24: "A8",
    25: "A14", 26: "A13", 27: "A1", 28: "A0", 29: "A3", 30: "A2",
    31: "A5", 32: "A4", 33: "D1", 34: "D0", 35: "D3", 36: "D2",
    37: "D5", 38: "D4", 39: "D7", 40: "D6", 41: "GND", 42: "CLOCK",
    43: "GND", 44: "SW1", 45: "+5V", 46: "SW2", 47: "+5V", 48: "+12V",
    49: "SOUNDIN", 50: "-12V",
}

# Slot signals this design uses, mapped to net names. Active-low signals get
# an _N suffix. Everything else on the slot is left unconnected.
SLOT_NETS = {
    **{f"A{i}": f"MSX_A{i}" for i in range(8)},
    **{f"D{i}": f"MSX_D{i}" for i in range(8)},
    "IORQ": "IORQ_N", "M1": "M1_N", "RD": "RD_N", "WR": "WR_N",
    "RESET": "RESET_N", "INT": "INT_N", "CLOCK": "MSX_CLK",
    "GND": "GND", "+5V": "+5V",
}

POWER_NETS = {"GND", "+5V", "+3V3"}

# ---------------------------------------------------------------------------
# Custom symbols: name -> (description, left pins, right pins)
# pin = (number, name, electrical type); None = spacer
# ---------------------------------------------------------------------------
I, O, B, P, OC, PI, PO = ("input", "output", "bidirectional", "passive",
                          "open_collector", "power_in", "power_out")

SYMBOLS = {
    # used here only as a fixed A -> B buffer (DIR = H), so A = in, B = out
    "74LVC245": ("Octal bus transceiver, 3-state, 5V tolerant inputs (wired A -> B)",
        [("1", "DIR", I), ("19", "~{OE}", I), None,
         ("2", "A1", I), ("3", "A2", I), ("4", "A3", I), ("5", "A4", I),
         ("6", "A5", I), ("7", "A6", I), ("8", "A7", I), ("9", "A8", I)],
        [("20", "VCC", PI), None, None,
         ("18", "B1", O), ("17", "B2", O), ("16", "B3", O), ("15", "B4", O),
         ("14", "B5", O), ("13", "B6", O), ("12", "B7", O), ("11", "B8", O),
         None, ("10", "GND", PI)]),
    "AP2112K-3.3": ("600mA LDO regulator, 3.3V, SOT-23-5",
        [("1", "VIN", PI), None, ("3", "EN", I), None, ("2", "GND", PI)],
        [("5", "VOUT", PO), None, ("4", "NC", P)]),
    "MicroSD_DM3AT": ("micro SD card socket with card detect (Hirose DM3AT-SF-PEJM5)",
        [("1", "DAT2", B), ("2", "DAT3/CD", B), ("3", "CMD", I), ("5", "CLK", I),
         ("7", "DAT0", B), ("8", "DAT1", B)],
        [("4", "VDD", PI), ("6", "VSS", PI), None, ("9", "DET_B", P), ("10", "DET_A", P),
         ("11", "SHIELD", P)]),
    "PCM1808": ("Stereo 24-bit audio ADC, I2S/left-justified, master/slave, TSSOP-14",
        [("13", "VINL", I), ("14", "VINR", I), None, ("1", "VREF", P), None,
         ("3", "VCC", PI), ("4", "VDD", PI), None, ("2", "AGND", PI), ("5", "DGND", PI)],
        [("6", "SCKI", I), ("7", "LRCK", B), ("8", "BCK", B), ("9", "DOUT", O), None,
         ("10", "MD0", I), ("11", "MD1", I), ("12", "FMT", I)]),
    "AudioJack_TRS": ("3.5mm stereo audio jack, through-hole (CUI SJ1-3523N): T, R, S",
        [("T", "T", P), ("R", "R", P)],
        [("S", "S", P)]),
    "MSX_Cartridge": ("MSX cartridge edge connector (50 pins, 2.54mm)",
        [(str(n), MSX_SLOT[n], P) for n in range(1, 50, 2)],
        [(str(n), MSX_SLOT[n], P) for n in range(2, 51, 2)]),
}

# ---------------------------------------------------------------------------
# Components: ref -> dict(symbol, value, footprint, mpn, pins{pin: net})
# symbol "Device:R" etc. come from the KiCad standard libraries.
# A pin missing from `pins` gets a no-connect flag.
# ---------------------------------------------------------------------------
FP_SOIC20W = "Package_SO:SOIC-20W_7.5x12.8mm_P1.27mm"
FP_R = "Resistor_SMD:R_0805_2012Metric"
FP_C = "Capacitor_SMD:C_0805_2012Metric"
FP_LED = "LED_SMD:LED_0805_2012Metric"

COMPONENTS = {}


def comp(ref, symbol, value, footprint, mpn, pins, description=""):
    COMPONENTS[ref] = dict(symbol=symbol, value=value, footprint=footprint,
                           mpn=mpn, pins=pins, description=description)


# J1: MSX edge connector
comp("J1", f"{LIB}:MSX_Cartridge", "MSX_Cartridge", f"{LIB}:MSX_Cartridge_Edge", "",
     {str(n): SLOT_NETS[sig] for n, sig in MSX_SLOT.items() if sig in SLOT_NETS})


def buffer(ref, inputs, outputs):
    """74LVC245 fixed A -> B (DIR = H), always enabled (/OE = L)."""
    pins = {"1": "+3V3", "19": "GND", "10": "GND", "20": "+3V3"}
    for i, (a, b) in enumerate(zip(inputs, outputs)):
        pins[str(2 + i)] = a
        if b:
            pins[str(18 - i)] = b
    comp(ref, f"{LIB}:74LVC245", "74LVC245", FP_SOIC20W, "SN74LVC245ADWR", pins)


# U1: address A0-A7, U2: data D0-D7, U3: control + CLOCK (channel 8 unused,
# input tied low)
buffer("U1", [f"MSX_A{i}" for i in range(8)], [f"GP_A{i}" for i in range(8)])
buffer("U2", [f"MSX_D{i}" for i in range(8)], [f"GP_D{i}" for i in range(8)])
buffer("U3", ["RD_N", "WR_N", "IORQ_N", "M1_N", "INT_N", "RESET_N", "MSX_CLK", "GND"],
       ["GP_RD_N", "GP_WR_N", "GP_IORQ_N", "GP_M1_N", "GP_INT_N", "GP_RESET_N", "GP_CLK", None])

# RP2350 GPIO -> net (= firmware/src/board_pins.h)
GPIO_NETS = {
    **{i: f"GP_A{i}" for i in range(8)},
    **{8 + i: f"GP_D{i}" for i in range(8)},
    16: "GP_RD_N", 17: "GP_WR_N", 18: "GP_IORQ_N", 19: "GP_M1_N",
    20: "GP_INT_N", 21: "GP_RESET_N", 23: "GP_CLK",
    32: "SD_DAT0", 33: "SD_DAT3", 34: "SD_SCK", 35: "SD_CMD", 36: "SD_CD",
    37: "BTN_SHOT", 38: "BTN_REC",
    40: "LED_STAT", 41: "LED_REC", 42: "LED_SD",
    45: "LED_MSX", 46: "LED_V9968", 44: "LED_V9990",      # module's top-left corner
    30: "DIP_V9968", 31: "DIP_V9990", 43: "DIP_98H",      # VDP select DIP switch
    24: "ADC_SCKI_MCU", 26: "ADC_BCK", 27: "ADC_LRCK", 28: "ADC_DOUT",
}

# Waveshare Core2350B: four 2x8 headers P1..P4 (schematic Core2350B.pdf),
# numbered here as pads 1-16 (P1), 17-32 (P2), 33-48 (P3), 49-64 (P4).
CORE_HEADERS = {
    "P1": ["GND", "GP0", "GP2", "GP1", "GP4", "GP3", "GP6", "GP5",
           "GP8", "GP7", "GP10", "GP9", "GP12", "GP11", "GP14", "GP13"],
    "P2": ["GND", "GP45", "GP47", "GP46", "BOOTSEL", "SWD", "USBD_N", "GND",
           "USBD_P", "SWCLK", "RUN", "ADC_VREF", "3V3_EN", "GND", "VBUS", "3V3"],
    "P3": ["GND", "GP15", "GP17", "GP16", "GP19", "GP18", "GP21", "GP20",
           "GP23", "GP22", "GP25", "GP24", "GP27", "GP26", "GP29", "GP28"],
    "P4": ["GND", "GP30", "GP32", "GP31", "GP34", "GP33", "GP36", "GP35",
           "GP38", "GP37", "GP40", "GP39", "GP42", "GP41", "GP44", "GP43"],
}
CORE_PADS = {}          # pad number -> signal name
for h, (name, sigs) in enumerate(CORE_HEADERS.items()):
    for i, sig in enumerate(sigs):
        CORE_PADS[str(h * 16 + i + 1)] = sig


def _core_type(sig):
    if sig in ("GND", "VBUS"):
        return PI
    if sig == "3V3":
        return PO
    if sig in ("BOOTSEL", "RUN", "3V3_EN"):
        return I
    if sig == "ADC_VREF":
        return P
    return B


SYMBOLS["Core2350B"] = (
    "Waveshare Core2350B (RP2350B, 16MB flash, PSRAM on B1/B2), four 2x8 headers",
    [(n, sig, _core_type(sig)) for n, sig in
     sorted(CORE_PADS.items(), key=lambda x: int(x[0])) if int(n) <= 32],
    [(n, sig, _core_type(sig)) for n, sig in
     sorted(CORE_PADS.items(), key=lambda x: int(x[0])) if int(n) > 32],
)

core = {}
for pad, sig in CORE_PADS.items():
    if sig.startswith("GP") and int(sig[2:]) in GPIO_NETS:
        core[pad] = GPIO_NETS[int(sig[2:])]
    elif sig in ("GND", "VBUS"):
        core[pad] = sig
    elif sig == "3V3":
        core[pad] = "+3V3"
comp("M1", f"{LIB}:Core2350B", "Waveshare Core2350B", f"{LIB}:Waveshare_Core2350B",
     "Core2350B2", core)

# Power: MSX +5V -> D1 -> module VBUS. USB (firmware upload, serial console)
# comes in through the module's FFC connector and Waveshare's USB adapter
# board, which also has the BOOTSEL/RESET buttons; D1 keeps USB power out of
# the MSX.
comp("D1", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", "B5819W",
     {"1": "VBUS", "2": "+5V"})

# U4: separate 3.3V for the SD card (write current peaks of 100-200mA stay
# off the RP2350 supply). Fed from VBUS, so it is on whenever the module is.
comp("U4", f"{LIB}:AP2112K-3.3", "AP2112K-3.3", "Package_TO_SOT_SMD:SOT-23-5", "AP2112K-3.3TRG1",
     {"1": "VBUS", "3": "VBUS", "2": "GND", "5": "+3V3_SD"})

# J2: micro SD card, SPI mode. Pull-ups on every data line (DAT1/DAT2 are
# unused in SPI mode but must not float), 33R in the clock line.
comp("J2", f"{LIB}:MicroSD_DM3AT", "microSD", "Connector_Card:microSD_HC_Hirose_DM3AT-SF-PEJM5",
     "DM3AT-SF-PEJM5", {
         "1": "SD_DAT2", "2": "SD_DAT3", "3": "SD_CMD", "4": "+3V3_SD", "5": "SD_CLK",
         "6": "GND", "7": "SD_DAT0", "8": "SD_DAT1",
         "9": "SD_CD", "10": "GND", "11": "GND"})
for i, net in enumerate(["SD_DAT0", "SD_DAT1", "SD_DAT2", "SD_DAT3", "SD_CMD"]):
    comp(f"R{i + 1}", "Device:R", "10k", FP_R, "0805W8F1002T5E", {"1": "+3V3_SD", "2": net})
comp("R6", "Device:R", "33", FP_R, "0805W8F330JT5E", {"1": "SD_SCK", "2": "SD_CLK"})

# LEDs: GPIO high = on (~3mA)
for k, (name, colour, mpn) in enumerate([("STAT", "green", "KT-0805G"), ("REC", "red", "KT-0805R"),
                                         ("SD", "yellow", "KT-0805Y")]):
    comp(f"R{7 + k}", "Device:R", "470", FP_R, "0805W8F4700T5E",
         {"1": f"LED_{name}", "2": f"LED_{name}_A"})
    comp(f"D{2 + k}", "Device:LED", colour, FP_LED, mpn,
         {"2": f"LED_{name}_A", "1": "GND"}, description=f"{name} LED ({colour})")

# VDP LEDs (top left): which VDP is captured, one of them on. Blue: 220R
# for ~2mA at 3.3V (Vf ~2.8V)
for k, name in enumerate(["MSX", "V9968", "V9990"]):
    comp(f"R{12 + k}", "Device:R", "220", FP_R, "0805W8F2200T5E",
         {"1": f"LED_{name}", "2": f"LED_{name}_A"})
    comp(f"D{5 + k}", "Device:LED", "blue", FP_LED, "KT-0805B",
         {"2": f"LED_{name}_A", "1": "GND"}, description=f"VDP LED: {name} (blue)")

# Buttons: right-angle tact switches at the top edge, pressed from above
# (a cartridge in the slot in front would cover switches on the board face).
# To GND, internal pull-ups, debounced in firmware.
FP_TACT = f"{LIB}:SW_Tactile_Angled_KLT-1105V"
comp("SW1", "Switch:SW_Push", "SHOT", FP_TACT, "KLT-1105VE",
     {"1": "BTN_SHOT", "2": "GND"}, description="Screenshot button (right-angle tact switch)")
comp("SW2", "Switch:SW_Push", "REC", FP_TACT, "KLT-1105VE",
     {"1": "BTN_REC", "2": "GND"}, description="Record start/stop button (right-angle tact switch)")

# SW3: VDP select, 3-position piano DIP switch at the top of the left edge
# (keys out of the side). Switch k = pins k / 7-k; pins 1-3 (edge row) GND, 4-6 the GPIOs
# (internal pull-ups, ON = low). Measured on the real board: the number printed on
# the part is switch 1 = pin 4 (GP30), 3 = pin 6 (GP43). 1 = V9968, 2 = V9990, 3 = V9968 at 98h.
comp("SW3", "Switch:SW_DIP_x03", "VDP", f"{LIB}:SW_DIP_x03_Piano_NPH", "KSP03H (OTAX) / NPH03GR",
     {"1": "GND", "2": "GND", "3": "GND", "4": "DIP_V9968", "5": "DIP_V9990", "6": "DIP_98H"},
     description="VDP select: 1 = V9968, 2 = V9990, 3 = V9968 at 98h (piano DIP switch)")

# Audio input: MSX audio out -> J3 (3.5mm stereo THT jack, tip = L, ring = R,
# sleeve = GND) -> 1u coupling -> U5 PCM1808 (inputs
# biased at VREF inside, 3Vpp full scale at 5V). Master mode, 256 fs: the
# RP2350 gives SCKI = clk_sys / 20 = 12MHz (GPOUT2 on GP24), the ADC drives
# BCK/LRCK, fs = 46.875kHz. I2S format (FMT low).
comp("J3", f"{LIB}:AudioJack_TRS", "AUDIO IN", "Connector_Audio:Jack_3.5mm_CUI_SJ1-3523N_Horizontal",
     "SJ1-3523N", {"T": "AUDIO_L", "R": "AUDIO_R", "S": "GND"},
     description="Audio input from the MSX (line level)")
comp("C11", "Device:C", "1u", FP_C, "CL21B105KBFNNNE", {"1": "AUDIO_L", "2": "ADC_VINL"})
comp("C12", "Device:C", "1u", FP_C, "CL21B105KBFNNNE", {"1": "AUDIO_R", "2": "ADC_VINR"})
comp("U5", f"{LIB}:PCM1808", "PCM1808", "Package_SO:TSSOP-14_4.4x5mm_P0.65mm", "PCM1808PWR", {
    "13": "ADC_VINL", "14": "ADC_VINR", "1": "ADC_VREF",
    "3": "+5V_A", "4": "+3V3", "2": "GND", "5": "GND",
    "6": "ADC_SCKI", "7": "ADC_LRCK", "8": "ADC_BCK", "9": "ADC_DOUT",
    "10": "+3V3", "11": "+3V3",          # MD1 = MD0 = H: master, 256 fs
    "12": "GND"})                        # FMT = L: I2S
comp("R10", "Device:R", "10", FP_R, "0805W8F100JT5E", {"1": "+5V", "2": "+5V_A"})
comp("R11", "Device:R", "33", FP_R, "0805W8F330JT5E", {"1": "ADC_SCKI_MCU", "2": "ADC_SCKI"})
comp("C13", "Device:C", "10u", FP_C, "CL21A106KAYNNNE", {"1": "ADC_VREF", "2": "GND"})
comp("C15", "Device:C", "10u", FP_C, "CL21A106KAYNNNE", {"1": "+5V_A", "2": "GND"})
comp("C16", "Device:C", "100n", FP_C, "CL21B104KBCNNNC", {"1": "+5V_A", "2": "GND"})
comp("C17", "Device:C", "100n", FP_C, "CL21B104KBCNNNC", {"1": "+3V3", "2": "GND"})

# Decoupling and bulk
for i, ref in enumerate(["U1", "U2", "U3"]):
    comp(f"C{i + 1}", "Device:C", "100n", FP_C, "CL21B104KBCNNNC", {"1": "+3V3", "2": "GND"})
comp("C4", "Device:C", "10u", FP_C, "CL21A106KAYNNNE", {"1": "+5V", "2": "GND"})
comp("C5", "Device:C", "10u", FP_C, "CL21A106KAYNNNE", {"1": "+3V3", "2": "GND"})
comp("C6", "Device:C", "10u", FP_C, "CL21A106KAYNNNE", {"1": "VBUS", "2": "GND"})
comp("C7", "Device:C", "10u", FP_C, "CL21A106KAYNNNE", {"1": "+3V3_SD", "2": "GND"})
comp("C8", "Device:C", "100n", FP_C, "CL21B104KBCNNNC", {"1": "+3V3_SD", "2": "GND"})

# Nets that need a PWR_FLAG (driven only by passive pins)
PWR_FLAG_NETS = ["+5V", "GND", "VBUS", "+5V_A"]
