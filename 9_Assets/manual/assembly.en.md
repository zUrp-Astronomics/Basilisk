---
date: 2026-10-26
status: publication candidate
---

## Before you start

What it takes:

- ordering an assembled PCB from the Gerber, BoM and placement files; or, if you assemble it yourself, soldering a QFN and 0402 parts by hand;
- printing PC-CF: 285 °C at the nozzle, 115 °C on the bed;
- flashing a board over USB;
- for the extended INDI driver only: Linux, CMake and libindi 2.

What can stop you, each explained where it bites:

- parts low or out of stock: Order the board, below;
- pogo contact, and an assembly nobody has verified from these files: Assembly status, below;
- a USB-C connector that works one way round: the Setup tab.

## The parts on the workbench

| Part | Source |
|---|---|
| Basilisk v1.0 board and components | [Fabrication package](../../1_Board/README.md) |
| Enclosure, upper and lower parts | [Enclosure 3MF](../../3_3D-Models/Basilisk_v1.0_enclosure.3mf) |
| USB surround | [USB 3MF](../../3_3D-Models/Basilisk_v1.0_USB.3mf) |
| Male metal barrel, screws and latch | Half of a Meike MK-S-AF3A 10/16 mm extension tube kit |
| Camera mounting | Three M2.5×12 screws |
| Camera | A model listed in [The beast](overview.en.md) |

The [mechanical bill of materials](../../2_Hardware/Basilisk_v1.0_BoM.csv) is separate from the board's. The [STEP assembly](../../2_Hardware/Basilisk_v1.0_enclosure.step) contains the enclosure parts to adapt.

## Order the board

Use the Gerber, BoM and placement files from the fabrication package. The settings are **2 layers, 1.0 mm thickness, 1 oz copper, black solder mask, white silkscreen, HASL RoHS**. Assembly is on the top side only. P1–P10 are ten individual pogo pins; CN2 is not fitted as a separate connector.

JLCPCB assembly is the documented route. By hand, you have to solder a QFN microcontroller, 0402 passives and small exposed-pad power components.

**Check stock first.** `P70-6000045R` (the pogo pin, ten per board) was at 0 at LCSC on 2026-11-05. `SHT40-AD1F-R2`, `GT-USB-7101A` and `T527I476M010ATE200` are low in the JLCPCB stock column of the BoM, a file from October 2026 (299, 613 and 822 units). Check all four before ordering. No substitute has been established.

## Print and fit

For the structural upper and lower parts, **PC-CF is the material used and validated on the project's parts**. PETG is a considered alternative; ABS and ASA have not been tried. Do not use PLA for these structural parts. The USB surround is in clear PETG so the LED shows through.

The 3MF files carry their slicer settings (PrusaSlicer 2.9.6, profile Prusa CORE One, HF 0.4 mm nozzle). Here they are, so you can tell before printing whether your machine reaches them. On another printer, they say what the author's profile asks for, not what yours needs.

| Setting | Enclosure | USB surround |
|---|---|---|
| Filament profile | Prusament PC Blend Carbon Fiber | Prusament PETG |
| Nozzle | 285 °C | 255 °C |
| Bed | 115 °C, first layer 110 °C | 85 °C |
| Layer height | 0.2 mm | 0.1 mm |
| Perimeters | 2 | 2 |
| Infill | 15 %, grid | 15 %, grid |
| Supports | Automatic, from the build plate only | Automatic off, no enforcer in the file |

Check the latch fit with your material and your printer: a rework of a few tenths of a millimetre may be needed. The three M2.5×12 screws replace the M2.5×8 screws of the camera's front plate; they make up for the added height and keep the threads engaged.

## Assembly status

The final v1.0 assembly with the supplied 3MF files has not been checked yet, and no step-by-step assembly sequence has been validated. One point is already known: on the author's board, the pogo pins only made contact after a tolerance adjustment ([confidence report § 1](../../7_Docs/TRUST.md#1-what-the-firmware-promises)). Whether the published 3MF files include that adjustment is not known yet. The files and material guidance are available; that last fit check and its photographs are still missing to make a complete reproduction guide. No torque, shim thickness or tightening order is invented to fill this gap.

![Basilisk enclosure, CAD render of the previous v1.0b revision](../basilisk-enclosure.webp)

The illustration shows **v1.0b**, the previous revision; use the v1.0 files linked above.

Do not close the enclosure yet: [Setup](setup.en.md) puts the firmware on, then gives the check to run first.
