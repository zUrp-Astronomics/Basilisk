The board's manufacturing files, as the CAD tool outputs them.

[Français](README.fr.md)

## Files

| File | What it is for |
|---|---|
| [`Basilisk-v1.0_0-README.txt`](Basilisk-v1.0_0-README.txt) | the fabrication settings in plain text ([French](Basilisk-v1.0_0-README.fr.txt): `Basilisk-v1.0_0-README.fr.txt`) |
| [`Basilisk-v1.0_1-Schematics.pdf`](Basilisk-v1.0_1-Schematics.pdf) | the schematic |
| [`Basilisk-v1.0_1-Schematics.png`](Basilisk-v1.0_1-Schematics.png) | the schematic, as an image |
| [`Basilisk-v1.0_2-view_top.png`](Basilisk-v1.0_2-view_top.png) | top view of the board |
| [`Basilisk-v1.0_2-view_bot.png`](Basilisk-v1.0_2-view_bot.png) | bottom view of the board |
| [`Basilisk-v1.0_2-view_3D.png`](Basilisk-v1.0_2-view_3D.png) | 3D view of the assembled board |
| [`Basilisk-v1.0_2-view_3D.step.zip`](Basilisk-v1.0_2-view_3D.step.zip) | the 3D model of the assembled board, a STEP file in a zip |
| [`Basilisk-v1.0_3-Gerber.zip`](Basilisk-v1.0_3-Gerber.zip) | Gerber and drill files, for the board maker. Its `How-to-order-PCB.txt` is only a link to EasyEDA's ordering guide |
| [`Basilisk-v1.0_4-BoM.xlsx`](Basilisk-v1.0_4-BoM.xlsx) | the bill of materials, with LCSC part numbers. Its stock and price columns are a snapshot, not today's values |
| [`Basilisk-v1.0_5-PnP.xlsx`](Basilisk-v1.0_5-PnP.xlsx) | the placement file, coordinates in mm |

## Before you order

The views are blue. The fabrication asks for a **black solder mask**: order black, and expect a board that does not match the
pictures.

The placement file lists CN2, the mount connector of the schematic, and the BoM does not: CN2 is not fitted. P1–P10, ten
individual pogo pins, take its place, and they are fitted.

The settings and the parts to check before ordering are in the [manual](../7_Docs/MANUAL.md#order-the-board).
