#!/usr/bin/env python3
"""SH7058 dev board: single source of truth for parts and connectivity.

Electrical basis (SH7058 HW manual REJ09B0046-0300H Rev.3.00):
  * VCC = PLLVCC = 3.3 V +-0.3 (abs max 4.3 V); EXTAL, CK, H-UDI (JTAG) are VCC-domain.
  * rev B: PVCC1 = 3.3 V = VCC (Table 4.1/27.3): the DDU runs expanded mode 2 and programmer mode
    needs 3.3 V; single-chip modes 3/5/7/9 (PVCC1 = 5 V) are deliberately not supported.
    PVCC2 = AVCC = 5 V +-0.5, AVref 4.5 V..AVCC (Table 27.4).
  * Power sequencing (27.3.1): VCC up before PVCC -> +5V is a load switch enabled 350 ms after
    +3V3 is good (MCP100-300D); MAX811M watches +5V, so RES releases last.
  * VCL: 0.33-0.47 uF to GND per pin, never driven.  PLL: Rp 200R VCC->PLLVCC, 0.1 uF
    PLLVCC-PLLVSS, PLLCAP tied to PLLVSS (Fig. 5.9).  Crystal 10 MHz (as DDU310), Rd = 0,
    CL 18-22 pF, ESR <= 50R (Tables 5.4/5.5).
  * Modes (rev B): FWE on its own shunt header (pulled low = flash hardware-protected, red LED when
    high); DIP: MD2 (pull-up, ON = 0), MD1 (pull-up, ON = 0), MD0 (pull-down, ON = 1).
    All off = mode 2 (DDU native).  PROM read = MD2+MD0 ON, FWE off.  See REWORK_PLAN.md.
  * CAN RX inputs PG0/PL11 are CMOS 0.7*PVCC2 -> 5 V-logic transceivers (TJA1051T).
  * HCAN0 = PB10/PB11 (default) or PD13/PG0 via solder jumpers; HCAN1 = PL10/PL11 (Fig. 16.14).
  * Boot mode loader uses SCI1: TxD1 = PC0 (V11), RxD1 = PC1 (U11) -> RP2350 UART0 via TXB0108.
  * rev C: no breakout headers; only dump/program balls connected, all parts top side (hot-plate reflow).
"""
import json
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
BALLS = json.load(open(HERE.parent / "lib" / "sh7058_bp272_balls.json"))
ROWS = "ABCDEFGHJKLMNPRTUVWY"

# ------------------------------------------------------------------ footprints
FP = {
    "C0402": "Capacitor_SMD:C_0402_1005Metric",
    "C0603": "Capacitor_SMD:C_0603_1608Metric",
    "R0402": "Resistor_SMD:R_0402_1005Metric",
    "LED": "LED_SMD:LED_0603_1608Metric",
    "FUSE": "Fuse:Fuse_1206_3216Metric",
    "FB": "Inductor_SMD:L_0603_1608Metric",
    "XTAL": "Crystal:Crystal_SMD_5032-4Pin_5.0x3.2mm",
    "SOD323": "Diode_SMD:D_SOD-323",
    "SJ3": "Jumper:SolderJumper-3_P1.3mm_Bridged12_RoundedPad1.0x1.5mm",
    "SJ2B": "Jumper:SolderJumper-2_P1.3mm_Bridged_RoundedPad1.0x1.5mm",
    "SJ2O": "Jumper:SolderJumper-2_P1.3mm_Open_RoundedPad1.0x1.5mm",
    "DIP3": "Button_Switch_SMD:SW_DIP_SPSTx03_Slide_6.7x9.18mm_W6.73mm_P2.54mm_LowProfile_JPin",
    "BTN": "Button_Switch_SMD:SW_SPST_PTS810",
    "USBC": "Connector_USB:USB_C_Receptacle_HRO_TYPE-C-31-M-12",
    "H2x26": "Connector_PinHeader_2.54mm:PinHeader_2x26_P2.54mm_Vertical",
    "H2x05": "Connector_PinHeader_2.54mm:PinHeader_2x05_P2.54mm_Vertical",
    "H2x06": "Connector_PinHeader_2.54mm:PinHeader_2x06_P2.54mm_Vertical",
    "H1x05": "Connector_PinHeader_2.54mm:PinHeader_1x05_P2.54mm_Vertical",
}

parts = {}   # ref -> dict(lib, value, fp, pins{pin: net}, group, note)


def add(ref, lib, value, fp, pins, group, note=""):
    assert ref not in parts, ref
    parts[ref] = dict(lib=lib, value=value, fp=FP.get(fp, fp), pins=pins, group=group, note=note)


_n = {"C": 0, "R": 0, "D": 0, "JP": 0, "SW": 0, "FB": 0, "F": 0, "Y": 0}


def nxt(p):
    _n[p] += 1
    return f"{p}{_n[p]}"


def cap(a, b, value, fp="C0402", group="", note=""):
    add(nxt("C"), "Device:C_Small", value, fp, {"1": a, "2": b}, group, note)


def res(a, b, value, group="", note=""):
    add(nxt("R"), "Device:R_Small", value, "R0402", {"1": a, "2": b}, group, note)


# ------------------------------------------------------------------ MCU
SUPPLY = {"Vcc": "+3V3", "PVcc1": "+3V3", "PVcc2": "+5V", "AVcc": "AVCC", "AVref": "AVCC",
          "Vss": "GND", "AVss": "GND", "PLLVss": "GND", "PLLCAP": "GND", "PLLVcc": "PLLVCC"}
SYSTEM = {"EXTAL": "XTAL_IN", "XTAL": "XTAL_OUT", "RES": "~{RES}", "HSTBY": "HSTBY",
          "MD0": "MD0", "MD1": "MD1", "MD2": "MD2", "FWE": "FWE",
          "TCK": "TCK", "TMS": "TMS", "TDI": "TDI", "TDO": "TDO", "TRST": "~{TRST}"}


NEEDED = ({f"PE{i}" for i in range(16)} | {f"PF{i}" for i in range(4)} | {f"PH{i}" for i in range(8)} |
          {"PL2", "PL9", "PL12", "PC0", "PC1", "PB10", "PB11", "PD13", "PG0", "PL10", "PL11", "PF8", "PF15",
           "NMI", "WDTOVF", "PF11", "PF12", "PF13"})


def port_net(name):
    """Net name for a signal ball: its primary function (PA0, AN12, NMI, CK, WDTOVF...)."""
    return name.split("/")[0]


u1 = {}
vcl_i = 0
for ball, name in sorted(BALLS.items(), key=lambda kv: (ROWS.index(re.match(r"[A-Z]", kv[0]).group()), int(kv[0][1:]))):
    if name in SUPPLY:
        u1[ball] = SUPPLY[name]
    elif name == "VCL":
        vcl_i += 1
        u1[ball] = f"VCL_{ball}"
    elif name in SYSTEM:
        u1[ball] = SYSTEM[name]
    elif name.startswith("AUD"):
        u1[ball] = name
    elif port_net(name) in NEEDED:
        u1[ball] = port_net(name)
    else:
        u1[ball] = None                   # unused: left open (user decision, rev C)
for b in ("A1", "A20", "Y1", "Y20"):
    u1[b] = None                      # NC corner balls
add("U1", "SH7058:SH7058", "HD64F7058BP80", "SH7058:Renesas_BP-272_21.0x21.0mm_Layout20x20_P1.0mm",
    u1, "mcu", "SH7058 SH-2E, 1 MB flash, 80 MHz")

# --- decoupling: one 100 nF per supply ball (placed under the BGA), bulk near the chip
for ball, name in sorted(BALLS.items()):
    if name == "Vcc":
        cap("+3V3", "GND", "100n", group="decouple", note=f"at {ball}")
    elif name == "PVcc1":
        cap("+3V3", "GND", "100n", group="decouple", note=f"PVCC1 at {ball}")
    elif name == "PVcc2":
        cap("+5V", "GND", "100n", group="decouple", note=f"at {ball}")
    elif name in ("AVcc", "AVref"):
        cap("AVCC", "GND", "100n", group="decouple", note=f"at {ball}")
    elif name == "VCL":
        cap(f"VCL_{ball}", "GND", "470n", group="decouple", note=f"VCL at {ball}, 0.33-0.47u")
cap("+3V3", "GND", "10u", "C0603", group="decouple", note="VCC bulk")
cap("+5V", "GND", "10u", "C0603", group="decouple", note="PVCC bulk")
cap("+5V", "GND", "10u", "C0603", group="decouple", note="PVCC bulk")
cap("AVCC", "GND", "10u", "C0603", group="analog", note="AVCC bulk")
add(nxt("FB"), "Device:FerriteBead_Small", "600R@100MHz", "FB", {"1": "+5V", "2": "AVCC"}, "analog")

# --- PLL (Fig. 5.9)
res("+3V3", "PLLVCC", "200", group="clock", note="Rp")
cap("PLLVCC", "GND", "100n", group="clock", note="CPB at A17")

# --- crystal (Fig. 5.4, Rd = 0 at 10 MHz)
add(nxt("Y"), "Device:Crystal_GND24_Small", "10MHz", "XTAL",
    {"1": "XTAL_Y", "3": "XTAL_Y2", "2": "GND", "4": "GND"}, "clock", "AT-cut, CL 18-20 pF, ESR <= 50R")
cap("XTAL_Y", "GND", "20p", group="clock", note="CL2")
add(nxt("JP"), "Jumper:SolderJumper_2_Open", "XTAL", "SJ2O", {"1": "XTAL_Y", "2": "XTAL_IN"}, "clock",
    "fallback: close (and cut RPCLK) to run from the 10 MHz crystal")
add(nxt("JP"), "Jumper:SolderJumper_2_Bridged", "RPCLK", "SJ2B", {"1": "RP_CLK_S", "2": "XTAL_IN"}, "clock",
    "default: EXTAL driven by RP2350 GPIO47 (10 MHz run / 6 MHz PROM, Table 23.13)")
res("RP_CLK", "RP_CLK_S", "33", group="clock", note="RP_CLK source termination")
cap("XTAL_Y2", "GND", "20p", group="clock", note="CL1")
add(nxt("JP"), "Jumper:SolderJumper_2_Open", "XTAL2", "SJ2O", {"1": "XTAL_Y2", "2": "XTAL_OUT"}, "clock",
    "fallback: close together with XTAL; open keeps the XTAL pin <= 10 pF (s5.3.2)")

# --- system straps
res("+3V3", "HSTBY", "10k", group="mode")
res("NMI", "GND", "10k", group="mode", note="NMI = Vss in programmer mode (Table 1.3); edge-triggered, idle low")
res("+3V3", "PF11", "10k", group="mode", note="PF11/CS1 = Vcc in programmer mode (Table 1.3)")
res("+3V3", "PF12", "10k", group="mode", note="PF12/CS2 = Vcc in programmer mode (Table 1.3)")
res("PF13", "GND", "10k", group="mode", note="PF13/CS3 = Vss in programmer mode (Table 1.3)")
res("+3V3", "MD2", "10k", group="mode", note="MD2 = 1 unless DIP ON")
res("+3V3", "MD1", "10k", group="mode", note="MD1 = 1 unless DIP ON")
res("MD0", "GND", "10k", group="mode", note="MD0 = 0 unless DIP ON")
res("FWE", "GND", "10k", group="mode", note="FWE = 0: flash hardware-protected")
res("+3V3", "PF8", "10k", group="mode", note="PF8 = WAIT after reset in expanded mode")
res("+3V3", "PF15", "10k", group="mode", note="PF15 = BREQ")
add(nxt("SW"), "Switch:SW_DIP_x03", "MODE", "DIP3",
    {"1": "GND", "2": "GND", "3": "+3V3", "6": "MD2", "5": "MD1", "4": "MD0"}, "mode",
    "1: MD2 ON=0, 2: MD1 ON=0, 3: MD0 ON=1; all off = mode 2")
add("J9", "Connector_Generic:Conn_01x02", "FLASH WRITE", "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical",
    {"1": "+3V3", "2": "FWE"}, "mode", "shunt = FWE high (flash writable)")

# --- reset: MAX811M (4.38 V on switched +5V) drives RES; ~MR from button or RP2350 GPIO43
add("U2", "Power_Supervisor:MAX811LEUS-T", "MAX811LEUS-T", "Package_TO_SOT_SMD:SOT-143",
    {"1": "GND", "2": "~{RES}", "3": "~{MR}", "4": "+5V"}, "reset", "4.63 V on switched +5V (PVCC2 >= 4.5 V, Table 27.4): RES releases last")
cap("+5V", "GND", "100n", group="reset")
res("~{RES}", "GND", "100k", group="reset", note="holds RES low while U2 is unpowered")
add(nxt("SW"), "Switch:SW_Push", "RESET", "BTN", {"1": "~{MR}", "2": "GND"}, "reset")

# ------------------------------------------------------------------ rev D: RP2350B debug/dump engine = Solder Party RP2350 Stamp XL
# Module (CERN-OHL, footprint CC0) carries the RP2350B, regulator, 12 MHz crystal, 16 MB flash, 27R USB series,
# BOOTSEL/RESET buttons. Its ME6211 LDO is DISABLED (LDO_EN = GND): the whole board runs from one +3V3 (U5), so the
# RP2350 and the SH7058 cannot back-power each other. Module +5V pin = +5V_IN keeps ME6211 VIN > VOUT (abs max
# VOUT <= VIN + 0.3). Pad map taken from the module's own PCB (rp2350_stamp_xl_hw).
# GPIO map:
#   GPIO0-19 = A0-A19 (PE0-15, PF0-3)      GPIO20-27 = D0-D7 (PH0-7)       programmer-mode bus, 3.3 V direct
#   GPIO28-30 = CE/OE/WE (PL2/PL12/PL9)    via U12 SN74LVC8T245 (A->B) + 1k (PVCC2 port pins)
#   GPIO31/32 = AUDCK/AUDSYNC via U12      GPIO33-36 = AUDATA0-3 via U13/U14 SN74LVC2T45 (DIR = GPIO42)
#   GPIO37 = ~TRST (direct, VCC domain) and AUDRST (via U12): debug-block reset, 1k pull-down
#   GPIO38-41 = TCK TMS TDI TDO (direct)   GPIO42 = AUD_DIR
#   GPIO43 = RST_DRV -> Q1 2N7002 pulls ~MR low (GPIO never sees the MAX811 5 V pull-up)
#   GPIO44 = UART0 TX -> U12 -> 1k -> PC1/RxD1      GPIO45 = UART0 RX <- 10k/20k divider <- PC0/TxD1
#   GPIO46 = MODE_SENSE (ADC6)             GPIO47 = RP_CLK -> EXTAL
RPN = {}
for i in range(16):
    RPN[i] = f"PE{i}"
for i in range(4):
    RPN[16 + i] = f"PF{i}"
for i in range(8):
    RPN[20 + i] = f"PH{i}"
RPN.update({28: "R_CE", 29: "R_OE", 30: "R_WE", 31: "R_AUDCK", 32: "R_AUDSYNC", 33: "R_AUDATA0", 34: "R_AUDATA1",
            35: "R_AUDATA2", 36: "R_AUDATA3", 37: "~{TRST}", 38: "TCK", 39: "TMS", 40: "TDI", 41: "TDO",
            42: "AUD_DIR", 43: "RST_DRV", 44: "R_TX", 45: "R_RX", 46: "MODE_SENSE", 47: "RP_CLK"})
STAMP_PAD = {g: g + 1 for g in range(30)}                 # pads 1-30 = GPIO0-29
STAMP_PAD.update({g: g + 11 for g in range(30, 48)})      # pads 41-58 = GPIO30-47
st = {str(STAMP_PAD[g]): n for g, n in RPN.items()}
st.update({"31": "GND", "32": None, "33": "+5V_IN", "34": "+3V3", "35": "USB_DM", "36": "USB_DP",
           "37": None, "38": None, "39": None, "40": None, "59": None, "60": "GND"})
assert len(st) == 60, len(st)
add("U10", "RP2xxx_Stamp:RP2350_Stamp_XL", "RP2350 Stamp XL", "stamp:RP2xxx_Stamp_XL_SMD", st, "debug",
    "Solder Party RP2350 Stamp XL; pad 60 LDO_EN = GND (module LDO off), 37/38 SWD, 39 RESET, 40 BOOTSEL open")
cap("+3V3", "GND", "10u", "C0603", group="debug", note="Stamp +3V3 bulk")
cap("+3V3", "GND", "100n", group="debug", note="Stamp +3V3")

# MODE_SENSE (V4): conductance-weighted sum of FWE/MD2/MD1/MD0 into ADC6, decoded by the firmware
res("FWE", "MODE_SENSE", "100k", group="debug", note="MODE_SENSE weight 8 (1%)")
res("MD2", "MODE_SENSE", "200k", group="debug", note="MODE_SENSE weight 4 (1%)")
res("MD1", "MODE_SENSE", "402k", group="debug", note="MODE_SENSE weight 2 (1%)")
res("MD0", "MODE_SENSE", "806k", group="debug", note="MODE_SENSE weight 1 (1%)")
cap("MODE_SENSE", "GND", "10n", group="debug", note="MODE_SENSE filter")

# level translation to the 5 V (PVCC2) domain: push-pull SN74LVC translators (TI SCES584 / SCES515).
# Outputs that may meet a port pin the SH7058 drives in MCU modes (PL2/PL9/PL12/PC1) get 1k series resistors.
add("U12", "Logic_LevelTranslator:SN74LVC8T245", "SN74LVC8T245PWR", "Package_SO:TSSOP-24_4.4x7.8mm_P0.65mm",
    {"1": "+3V3", "2": "+3V3", "3": "R_CE", "4": "R_OE", "5": "R_WE", "6": "R_AUDCK", "7": "R_AUDSYNC",
     "8": "~{TRST}", "9": "R_TX", "10": "GND", "11": "GND", "12": "GND", "13": "GND",
     "21": "CE_B", "20": "OE_B", "19": "WE_B", "18": "AUDCK", "17": "AUDSYNC", "16": "AUDRST", "15": "TX_B",
     "14": None, "22": "GND", "23": "+5V", "24": "+5V"}, "debug",
    "A->B fixed (DIR = VCCA); outputs Hi-Z while either supply is off (Ioff / VCC isolation)")
res("CE_B", "PL2", "1k", group="debug", note="contention limit")
res("OE_B", "PL12", "1k", group="debug", note="contention limit")
res("WE_B", "PL9", "1k", group="debug", note="contention limit")
res("TX_B", "PC1", "1k", group="debug", note="contention limit")
for i, ref in ((0, "U13"), (2, "U14")):
    add(ref, "Logic_LevelTranslator:SN74LVC2T45DCUR", "SN74LVC2T45DCUR", "Package_SO:VSSOP-8_2.3x2mm_P0.5mm",
        {"1": "+3V3", "2": f"R_AUDATA{i}", "3": f"R_AUDATA{i + 1}", "4": "GND", "5": "AUD_DIR",
         "7": f"AUDATA{i}", "6": f"AUDATA{i + 1}", "8": "+5V"}, "debug", "AUDATA, DIR high = RP -> SH")
for u in ("U12", "U13", "U14"):
    cap("+3V3", "GND", "100n", group="debug", note=f"{u} VCCA")
    cap("+5V", "GND", "100n", group="debug", note=f"{u} VCCB")
# SCI1 TxD1 (5 V) -> RP2350 GPIO45: divider (3.33 V nominal)
res("PC0", "R_RX", "10k", group="debug", note="TxD1 divider top")
res("R_RX", "GND", "20k", group="debug", note="TxD1 divider bottom")
# defaults while the RP2350 is in reset/boot (its pads come up with pull-downs)
for n in ("R_CE", "R_OE", "R_WE", "R_TX", "R_AUDSYNC"):
    res("+3V3", n, "10k", group="debug", note="idle high while RP2350 not driving")
res("R_AUDCK", "GND", "100k", group="debug", note="idle low")
res("AUD_DIR", "GND", "100k", group="debug", note="default SH -> RP (RP never drives AUDATA unless asked)")
res("~{TRST}", "GND", "1k", group="debug",
    note="TAP and AUD held in reset unless driven: beats the 350 uA internal TRST pull-up (VIL 0.5 V)")
res("+5V", "AUDMD", "10k", group="debug", note="AUDMD high = RAM monitor mode")

# reset from the debug engine: N-MOSFET, so the GPIO never sees U2's 5 V ~MR pull-up
add("Q1", "Transistor_FET:2N7002", "2N7002", "Package_TO_SOT_SMD:SOT-23", {"1": "RST_DRV", "2": "GND", "3": "~{MR}"},
    "reset", "RP2350 GPIO43 high = SH7058 reset")
res("RST_DRV", "GND", "100k", group="reset", note="Q1 off while RP2350 not driving")

# --- USB-C: power + RP2350 USB
add("J5", "Connector:USB_C_Receptacle_USB2.0_16P", "USB-C", "USBC",
    {"A1": "GND", "A12": "GND", "B1": "GND", "B12": "GND", "A4": "VBUS", "A9": "VBUS", "B4": "VBUS",
     "B9": "VBUS", "A5": "CC1", "B5": "CC2", "A6": "USB_DP", "B6": "USB_DP", "A7": "USB_DM",
     "B7": "USB_DM", "A8": None, "B8": None, "SH": "GND"}, "usb")
res("CC1", "GND", "5k1", group="usb")
res("CC2", "GND", "5k1", group="usb")
add("U3", "Power_Protection:USBLC6-2SC6", "USBLC6-2SC6", "Package_TO_SOT_SMD:SOT-23-6",
    {"1": "USB_DP", "6": "USB_DP", "3": "USB_DM", "4": "USB_DM", "2": "GND", "5": "VBUS"}, "usb")
add(nxt("F"), "Device:Polyfuse_Small", "500mA", "FUSE", {"1": "VBUS", "2": "+5V_IN"}, "power")

# --- 3.3 V LDO
add("U5", "Regulator_Linear:AP7361C-33E", "AP7361C-33E-13", "Package_TO_SOT_SMD:SOT-223-3_TabPin2",
    {"1": "+5V_IN", "2": "GND", "3": "+3V3"}, "power", "1 A LDO, SOT-223 for dissipation")
cap("+5V_IN", "GND", "4.7u", "C0603", group="power", note="AP7361C CIN 4.7 uF")
add("U8", "Power_Supervisor:MCP100-300D", "MCP100T-300I/TT", "Package_TO_SOT_SMD:SOT-23",
    {"1": "PWR_EN", "2": "+3V3", "3": "GND"}, "power", "+3V3 good + 350 ms -> enable +5V")
add("U9", "Power_Management:AP22804AW5", "AP22804AW5", "Package_TO_SOT_SMD:SOT-23-5",
    {"1": "+5V", "2": "GND", "3": None, "4": "PWR_EN", "5": "+5V_IN"}, "power", "switched +5V for PVCC/AVCC/IO")
cap("+5V_IN", "GND", "1u", group="power", note="U9 CIN (AP22804 datasheet)")
cap("+3V3", "GND", "10u", "C0603", group="power")

# --- CAN: TJA1051T x2, termination via solder jumpers, CAN0 pin-set select
for ch, txd, rxd in ((0, "CAN0_TXD", "CAN0_RXD"), (1, "PL10", "PL11")):
    ref = f"U{6 + ch}"
    add(ref, "Interface_CAN_LIN:TJA1051T", "TJA1051T", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
        {"1": txd, "2": "GND", "3": "+5V", "4": rxd, "5": None, "6": f"CAN{ch}L", "7": f"CAN{ch}H", "8": "GND"},
        "can", f"HCAN{ch}")
    cap("+5V", "GND", "100n", group="can")
    res(f"CAN{ch}H", f"CAN{ch}_T", "120", group="can", note="termination")
    add(nxt("JP"), "Jumper:SolderJumper_2_Bridged", f"TERM{ch}", "SJ2B",
        {"1": f"CAN{ch}_T", "2": f"CAN{ch}L"}, "can", "cut to remove 120R")
add(nxt("JP"), "Jumper:SolderJumper_3_Bridged12", "CAN0_TX_SEL", "SJ3",
    {"1": "PB10", "2": "CAN0_TXD", "3": "PD13"}, "can", "1-2 PB10 (default), 2-3 PD13")
add(nxt("JP"), "Jumper:SolderJumper_3_Bridged12", "CAN0_RX_SEL", "SJ3",
    {"1": "PB11", "2": "CAN0_RXD", "3": "PG0"}, "can", "1-2 PB11 (default), 2-3 PG0")
add("J8", "Connector_Generic:Conn_01x05", "CAN", "H1x05",
    {"1": "CAN0H", "2": "CAN0L", "3": "GND", "4": "CAN1H", "5": "CAN1L"}, "can")

# --- LEDs
add(nxt("D"), "Device:LED_Small", "green", "LED", {"1": "LED_PWR_K", "2": "+3V3"}, "led", "3V3 present")
res("LED_PWR_K", "GND", "1k", group="led")
add(nxt("D"), "Device:LED_Small", "red", "LED", {"1": "WDTOVF", "2": "LED_WDT_A"}, "led", "lit on WDT overflow")
res("+5V", "LED_WDT_A", "2k2", group="led")
add(nxt("D"), "Device:LED_Small", "red", "LED", {"1": "LED_FWE_K", "2": "FWE"}, "led", "flash writable")
res("LED_FWE_K", "GND", "1k", group="led")

# TXB0108 OE (V6): low until 10 ms after the +5V switch is enabled (TI SCES643L sec. 9)

# mounting holes (V10)
for i in range(1, 5):
    add(f"H{i}", "Mechanical:MountingHole", "M3", "MountingHole:MountingHole_3.2mm_M3", {}, "mech")

# ------------------------------------------------------------------ checks + output
def nets():
    out = {}
    for ref, p in parts.items():
        for pin, net in p["pins"].items():
            if net:
                out.setdefault(net, []).append(f"{ref}.{pin}")
    return out


if __name__ == "__main__":
    N = nets()
    singles = {n: v for n, v in N.items() if len(v) < 2}
    print(f"{len(parts)} parts, {len(N)} nets, {sum(len(p['pins']) for p in parts.values())} pins")
    print("single-pin nets:", singles)
    json.dump({"parts": parts}, open(HERE / "design.json", "w"), indent=1)
