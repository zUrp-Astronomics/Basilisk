The ready-to-print files, taken from `2_Hardware/`.

[Français](README.fr.md)

## Files

| File | Parts |
|---|---|
| `Basilisk-v1.0_enclosure.3mf` | the enclosure core: the top and the bottom |
| `Basilisk-v1.0_usb.3mf` | the USB surround |

**Validation status**: to be validated. The author has not yet validated these two files at the final assembly.

## Materials

**Core (top and bottom)**

- **PC-CF: validated.** Stable in temperature, strong and stiff; the material of the author's finished parts.
- **PETG: should do the job**, slightly less durable.
- **ABS, ASA: should hold**, not practised by the author.
- **PLA: not to be used.**

**USB surround**

- **Clear PETG: the chosen material**, to let the light of the LEDs through.
- **Clear PLA: should be suitable**, untried, so no opinion.

The USB surround is not the most critical part.

## Print settings

Each 3MF carries its own. The values are in the [manual](../7_Docs/MANUAL.md#print-and-fit).

## Tolerances

They work for the author. Depending on the material and the printer, they may need a marginal touch-up: to the tenth of
a millimetre for the latch, for example.

One point is already known: on the author's board, the pogo pins only made contact after a tolerance adjustment
([confidence report § 1](../7_Docs/TRUST.md#1-what-the-firmware-promises)). Whether these two files include that adjustment is not
known yet. The [manual](../7_Docs/MANUAL.md#check-before-you-close-the-enclosure) says how to check before closing.
