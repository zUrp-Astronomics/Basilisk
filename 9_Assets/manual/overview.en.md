---
date: 2026-10-26
status: publication candidate
---

## Eighteen millimetres. Deal with it.

The Sony E mount leaves 18 mm between the bayonet and the sensor. Basilisk fits the barrel, the contacts, the controller and the USB port into that space, while keeping room for the astro camera. A questionable idea. A very satisfying object.

It plays the camera body for an E-mount lens: power, focus and aperture over a single USB-C cable. Control goes through Ekos/INDI, ASCOM or the web bench on this page. The lens supplies its focus limits; the board remembers a reference position. No motor to strap to the barrel, no belt to tension.

## What you build

An open hardware adapter built around an ESP32-C3, a ring-shaped board, a printed enclosure and the metal barrel of a Meike extension tube. The project starts from Pinefeat; the board, the firmware and the fabrication files are in this repository.

The enclosure is designed for the uncooled hexagonal Player One planetary cameras: Mars-C, Mars-C II, Mars-M II, Mars 662M; Neptune-C, Neptune-M, Neptune-C II, Neptune 664C; Uranus-C and Uranus-M; Saturn-C SQR and Saturn-M SQR. Cooled models are outside this design. Adaptation to ZWO and ToupTek has not been established.

The bench work documented here involves a Samyang AF 135 F1.8 FE and a Sony FE 24–105 mm F4 G OSS. The [E-mount reference](../../7_Docs/E-Mount/README.md) separates observations from deductions about other lenses. Describing a protocol does not certify compatibility.

## From parts to stars

[Assembly](assembly.en.md) covers the board, the printed parts and the camera interface. [Setup](setup.en.md) connects the firmware to your software. [Usage](usage.en.md) covers focus, aperture, the mark and diagnostics.

The [repository manual](../../7_Docs/MANUAL.md) also details the design and offline work. The files are there to build, examine and adapt. The result is what counts; the workshop is the price of admission.

## Words used here

- **Ekos**: the imaging suite of KStars. It drives equipment through INDI.
- **INDI**: the open protocol and driver system for astronomy equipment, mostly on Linux.
- **ASCOM**: the driver standard for astronomy equipment on Windows.
- **Pinefeat**: the maker of a Canon EF lens controller. Basilisk starts from that design and answers its USB commands, so drivers written for it can talk to this board.
- **Moonlite**: a telescope focuser whose serial protocol many astronomy programs speak. Basilisk answers it too.
- **Focuser**: what astronomy software calls anything that moves focus on command, usually a motor on a telescope. Here no motor is added: the lens's own does the work.
- **Web Serial**: the browser feature that lets a page open a serial port.
- **Homing**: the run a lens makes at start-up to find its mechanical references.
- **Pogo pin**: a spring-loaded contact. Ten of them press on the lens's contacts.
- **M1/M2**: the two positions of the Custom switch on the Samyang AF 135.
- **HASL**: hot-air solder levelling, a board finish.
- **QFN**: a chip package with no legs, its pads under its edges. **0402**: a passive part of 1.0 × 0.5 mm. Neither is a beginner's first solder joint.
- **PC-CF**: polycarbonate loaded with carbon fibre, a printing filament.
