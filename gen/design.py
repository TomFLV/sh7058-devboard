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
           "NMI", "WDTOVF"})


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
    {"1": "XTAL_Y", "3": "XTAL_OUT", "2": "GND", "4": "GND"}, "clock", "AT-cut, CL 18-20 pF, ESR <= 50R")
cap("XTAL_Y", "GND", "20p", group="clock", note="CL2")
add(nxt("JP"), "Jumper:SolderJumper_2_Open", "XTAL", "SJ2O", {"1": "XTAL_Y", "2": "XTAL_IN"}, "clock",
    "fallback: close (and cut RPCLK) to run from the 10 MHz crystal")
add(nxt("JP"), "Jumper:SolderJumper_2_Bridged", "RPCLK", "SJ2B", {"1": "RP_CLK_S", "2": "XTAL_IN"}, "clock",
    "default: EXTAL driven by RP2350 GPIO47 (10 MHz run / 6 MHz PROM, Table 23.13)")
res("RP_CLK", "RP_CLK_S", "33", group="clock", note="RP_CLK source termination")
cap("XTAL_OUT", "GND", "20p", group="clock", note="CL1")

# --- system straps
res("+3V3", "HSTBY", "10k", group="mode")
res("+3V3", "NMI", "10k", group="mode")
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
add("U2", "Power_Supervisor:MAX811MEUS-T", "MAX811MEUS-T", "Package_TO_SOT_SMD:SOT-143",
    {"1": "GND", "2": "~{RES}", "3": "~{MR}", "4": "+5V"}, "reset", "4.38 V on switched +5V: RES releases last")
cap("+5V", "GND", "100n", group="reset")
res("~{RES}", "GND", "100k", group="reset", note="holds RES low while U2 is unpowered")
add(nxt("SW"), "Switch:SW_Push", "RESET", "BTN", {"1": "~{MR}", "2": "GND"}, "reset")

# ------------------------------------------------------------------ rev C: integrated RP2350B debug/dump engine
# Only the balls needed to dump/program are connected (user decision: unused balls left open).
# RP2350B GPIO map (PIO-friendly, contiguous):
#   GPIO0-19 = A0-A19 (PE0-15, PF0-3)      GPIO20-27 = D0-D7 (PH0-7)       programmer-mode PROM bus, 3.3 V direct
#   GPIO28-30 = CE/OE/WE (PL2/PL12/PL9)    via U13 TXB0108 (PVCC2 5 V domain)
#   GPIO31-37 = AUDCK AUDSYNC AUDATA0-3 AUDRST   via U12 TXB0108 (AUD is PVCC2 5 V domain, AUDRST needs >= 4.5 V)
#   GPIO38-42 = TCK TMS TDI TDO TRST (H-UDI, VCC 3.3 V domain, direct)
#   GPIO43 = reset out (BAT54 to ~MR)      GPIO44/45 = UART0 TX/RX -> RxD1/TxD1 (PC1/PC0) via U13
#   GPIO46 = FWE sense (3.3 V)             GPIO47 = status LED
# RP2350 support circuit per "Hardware design with RP2350" (RP-008280-DS-2) s2-5: 4.7u VREG_VIN/DVDD,
# 33R+4.7u VREG_AVDD, 3.3 uH AOTA-B201610S3R3-101-T (polarity!), 100n per supply pin, ABM8-272-T3 12 MHz
# with 15p + 1k on XOUT, 27R USB series, 1k BOOTSEL on QSPI_SS.
RPN = {}
for i in range(16):
    RPN[i] = f"PE{i}"
for i in range(4):
    RPN[16 + i] = f"PF{i}"
for i in range(8):
    RPN[20 + i] = f"PH{i}"
RPN.update({28: "R_CE", 29: "R_OE", 30: "R_WE", 31: "R_AUDCK", 32: "R_AUDSYNC", 33: "R_AUDATA0", 34: "R_AUDATA1",
            35: "R_AUDATA2", 36: "R_AUDATA3", 37: "R_AUDRST", 38: "TCK", 39: "TMS", 40: "TDI", 41: "TDO",
            42: "~{TRST}", 43: "R_RST", 44: "R_TX", 45: "R_RX", 46: "MODE_SENSE", 47: "RP_CLK"})
RP_GPIO_PIN = {0: 77, 1: 78, 2: 79, 3: 80, 4: 1, 5: 2, 6: 3, 7: 4, 8: 6, 9: 7, 10: 8, 11: 9, 12: 11, 13: 12, 14: 13,
               15: 14, 16: 16, 17: 17, 18: 18, 19: 19, 20: 20, 21: 21, 22: 22, 23: 23, 24: 25, 25: 26, 26: 27,
               27: 28, 28: 36, 29: 37, 30: 38, 31: 39, 32: 40, 33: 42, 34: 43, 35: 44, 36: 45, 37: 46, 38: 47,
               39: 48, 40: 49, 41: 52, 42: 53, 43: 54, 44: 55, 45: 56, 46: 57, 47: 58}
rp = {str(RP_GPIO_PIN[g]): n for g, n in RPN.items()}
for p in (5, 15, 24, 29, 41, 50, 60, 76):
    rp[str(p)] = "+3V3"                                   # IOVDD
for p in (10, 32, 51):
    rp[str(p)] = "DVDD"
rp.update({"30": "RP_XIN", "31": "RP_XOUT", "33": None, "34": None, "35": "RP_RUN",
           "59": "+3V3", "61": "VREG_AVDD", "62": "GND", "63": "VREG_LX", "64": "+3V3", "65": "DVDD",
           "66": "RP_DM", "67": "RP_DP", "68": "+3V3", "69": "+3V3",
           "70": "QSPI_SD3", "71": "QSPI_SCLK", "72": "QSPI_SD0", "73": "QSPI_SD2", "74": "QSPI_SD1",
           "75": "QSPI_SS", "81": "GND"})
assert len(rp) == 81, len(rp)
add("U10", "MCU_RaspberryPi:RP2350B", "RP2350B", "Package_DFN_QFN:QFN-80-1EP_10x10mm_P0.4mm_EP3.4x3.4mm_ThermalVias",
    rp, "debug", "dump/program engine: PROM mode, AUD, H-UDI JTAG, SCI1 UART over one USB")
for i in range(8):
    cap("+3V3", "GND", "100n", group="debug", note="RP IOVDD")
for i in range(3):
    cap("DVDD", "GND", "100n", group="debug", note="RP DVDD")
cap("+3V3", "GND", "100n", group="debug", note="RP ADC_AVDD")
cap("+3V3", "GND", "100n", group="debug", note="RP USB_OTP/QSPI_IOVDD")
cap("+3V3", "GND", "4.7u", fp="rp_ref:generic_capc1005x50_wide", group="debug", note="RP VREG_VIN")
cap("DVDD", "GND", "4.7u", fp="rp_ref:generic_capc1005x50_wide", group="debug", note="RP DVDD out")
res("+3V3", "VREG_AVDD", "33", group="debug", note="VREG_AVDD RC")
cap("VREG_AVDD", "GND", "4.7u", group="debug", note="VREG_AVDD RC")
add("L1", "Device:L_Small", "3.3uH AOTA-B201610S3R3-101-T", "rp_ref:abracon_aota-b201610s3r3-101-t",
    {"1": "DVDD", "2": "VREG_LX"}, "debug", "polarity dot per RP2350 datasheet layout section")
add("Y2", "Device:Crystal_GND24_Small", "12MHz ABM8-272-T3", "Crystal:Crystal_SMD_3225-4Pin_3.2x2.5mm",
    {"1": "RP_XIN", "3": "RP_XTAL", "2": "GND", "4": "GND"}, "debug")
cap("RP_XIN", "GND", "15p", group="debug", note="RP xtal")
cap("RP_XTAL", "GND", "15p", group="debug", note="RP xtal")
res("RP_XOUT", "RP_XTAL", "1k", group="debug", note="XOUT series")
add("U11", "Memory_Flash:W25Q16JVSS", "W25Q16JVSS", "Package_SO:SOIC-8_5.3x5.3mm_P1.27mm",
    {"1": "QSPI_SS", "2": "QSPI_SD1", "3": "QSPI_SD2", "4": "GND", "5": "QSPI_SD0", "6": "QSPI_SCLK",
     "7": "QSPI_SD3", "8": "+3V3"}, "debug")
cap("+3V3", "GND", "100n", group="debug", note="flash")
res("QSPI_SS", "BOOTSEL_K", "1k", group="debug", note="BOOTSEL")
add(nxt("SW"), "Switch:SW_Push", "BOOTSEL", "BTN", {"1": "BOOTSEL_K", "2": "GND"}, "debug")
res("+3V3", "RP_RUN", "10k", group="debug", note="RUN pull-up")
add(nxt("SW"), "Switch:SW_Push", "RP_RESET", "BTN", {"1": "RP_RUN", "2": "GND"}, "debug")
res("RP_DP", "USB_DP", "27", group="debug", note="USB series")
res("RP_DM", "USB_DM", "27", group="debug", note="USB series")
# MODE_SENSE (V4): conductance-weighted sum of FWE/MD2/MD1/MD0 into ADC6, decoded by the firmware
res("FWE", "MODE_SENSE", "100k", group="debug", note="MODE_SENSE weight 8 (1%)")
res("MD2", "MODE_SENSE", "200k", group="debug", note="MODE_SENSE weight 4 (1%)")
res("MD1", "MODE_SENSE", "402k", group="debug", note="MODE_SENSE weight 2 (1%)")
res("MD0", "MODE_SENSE", "806k", group="debug", note="MODE_SENSE weight 1 (1%)")
cap("MODE_SENSE", "GND", "10n", group="debug", note="MODE_SENSE filter")

# level translators to the 5 V (PVCC2) domain; TXB0108: keep pulls on its I/Os >= 50k
add("U12", "Logic_LevelTranslator:TXB0108PW", "TXB0108PW", "Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm",
    {"1": "R_AUDCK", "3": "R_AUDSYNC", "4": "R_AUDATA0", "5": "R_AUDATA1", "6": "R_AUDATA2", "7": "R_AUDATA3",
     "8": "R_AUDRST", "9": None, "2": "+3V3", "10": "TXB_OE", "11": "GND", "19": "+5V",
     "20": "AUDCK", "18": "AUDSYNC", "17": "AUDATA0", "16": "AUDATA1", "15": "AUDATA2", "14": "AUDATA3",
     "13": "AUDRST", "12": None}, "debug", "AUD 3.3 <-> 5 V")
add("U13", "Logic_LevelTranslator:TXB0108PW", "TXB0108PW", "Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm",
    {"1": "R_CE", "3": "R_OE", "4": "R_WE", "5": "R_TX", "6": "R_RX", "7": None, "8": None, "9": None,
     "2": "+3V3", "10": "TXB_OE", "11": "GND", "19": "+5V",
     "20": "PL2", "18": "PL12", "17": "PL9", "16": "PC1", "15": "PC0", "14": None, "13": None, "12": None},
    "debug", "PROM CE/OE/WE + SCI1 3.3 <-> 5 V")
for u in ("U12", "U13"):
    cap("+3V3", "GND", "100n", group="debug", note=f"{u} VCCA")
    cap("+5V", "GND", "100n", group="debug", note=f"{u} VCCB")

# AUD / H-UDI straps
res("~{TRST}", "GND", "10k", group="debug", note="TAP held in reset unless driven")
res("AUDRST", "GND", "100k", group="debug", note="AUD held in reset; >= 50k for TXB0108")
res("+5V", "AUDMD", "10k", group="debug", note="AUDMD high = RAM monitor mode")

# reset from the debug engine: diode keeps U2's 5 V MR pull-up off the 3.3 V GPIO
add(nxt("D"), "Device:D_Schottky_Small", "BAT54J", "SOD323", {"1": "R_RST", "2": "~{MR}"}, "reset",
    "RP2350 GPIO43 pulls ~MR low")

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
add("U5", "Regulator_Linear:AP2112K-3.3", "AP2112K-3.3", "Package_TO_SOT_SMD:SOT-23-5",
    {"1": "+5V_IN", "2": "GND", "3": "+5V_IN", "4": None, "5": "+3V3"}, "power")
cap("+5V_IN", "GND", "1u", group="power")
add("U8", "Power_Supervisor:MCP100-300D", "MCP100T-300I/TT", "Package_TO_SOT_SMD:SOT-23",
    {"1": "PWR_EN", "2": "+3V3", "3": "GND"}, "power", "+3V3 good + 350 ms -> enable +5V")
add("U9", "Power_Management:AP22804AW5", "AP22804AW5", "Package_TO_SOT_SMD:SOT-23-5",
    {"1": "+5V", "2": "GND", "3": None, "4": "PWR_EN", "5": "+5V_IN"}, "power", "switched +5V for PVCC/AVCC/IO")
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
res("PWR_EN", "TXB_OE", "10k", group="debug", note="TXB OE delay")
cap("TXB_OE", "GND", "1u", group="debug", note="TXB OE delay")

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
