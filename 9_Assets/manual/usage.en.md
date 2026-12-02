---
date: 2026-10-26
status: publication candidate
---

## Plug in, let it start

Mount the lens and plug in the USB-C. Basilisk powers it, identifies it, lets it do its homing, then returns to the stored mark, if there is one. Commands that need the lens answer busy during start-up. Removing the lens cuts its power.

Drive focus from the bench or the astro software. The allowed range comes from the lens, with a margin of five steps at each end. There is no manual calibration. An out-of-range target is refused. Set the aperture within the announced range; the displayed value is read back from the lens.

## Keep a focus mark

The mark belongs to **the board**, tied to the lens identity and to its nominal focal length rounded to the millimetre. It stores a position and its approach direction. Set it at the position you want to recover; return to it from the bench or the supplied INDI driver. A normal start-up recalls it automatically, with the stored approach direction to take up the mechanical play.

On a lens whose barrel button is supported, the action is decided on release:

| Press duration | Action |
|---|---|
| Less than one second | Go to the mark |
| At least 1, less than 4 seconds | Set the mark here |
| 4 seconds or more | No action |

The button is used only in the ready state, with no move in progress. The board's mark is distinct from any native preset function of the lens.

During a recovery after losing the lens or after a warm restart of the board, Basilisk tries to recover the target of the interrupted move, otherwise the last known position, for the same lens at the same focal length. This information stays in memory, with no flash write; cutting the board's power erases it. The recovery may move the lens and home it again. It does not guarantee physical continuity of focus.

## Ring and aperture

When the lens announces that its ring controls the aperture, Basilisk translates the ring's rotation into thirds of a stop, at most three per second. On the Samyang AF 135, this role depends on the M1/M2 assignment; see [Setup](setup.en.md).

## Read the LED

| Pattern | Meaning |
|---|---|
| Steady for 1 s at power-up | Board powered |
| Three bursts of four quick flashes, from 2 s after power-up | Board powered, but no USB link 2 s after power-up: USB-C cable the wrong way round on board v1.0, power supply only, or a PC port that does not respond. The lens stays controllable with its ring |
| Gentle swell every 10 s | No lens |
| One long flash, then slow, faint blinking | Lens detected, starting up |
| Quick rise, then slow breathing | Ready |
| Fast flicker, then steady for 1 s | Return to the mark, then arrival |
| Short fast pulses / long slow pulses | Focus position increasing / decreasing |
| One brief flash | Aperture changed |
| Three flashes / gradual fade-out | Mark set / cleared |
| Double flash every 2 s | New attempt after a failed start-up or loss of the lens |
| Repeated groups of 1 / 3 flashes, separated by a pause | Stopped after loss of the lens / homing failure |

Brightness is set from 0 to 100 %; zero switches the LED off. The board starts again at 100 % after power-up. The supplied INDI driver can keep the setting in its configuration and send it back on connection.

## Temperature and humidity

The SHT40 reports the local temperature and relative humidity once per second. The board also computes a dew or frost point. **The thermal coupling of the sensor to the air, the lens and the electronics is not characterised**: these values do not measure condensation on the optics.

A missing or invalid measurement, or one older than three seconds, is unavailable in the bench and the Basilisk INDI extension. The computed threshold is also unavailable at zero humidity, above 60 °C or below a frost point of −65 °C. Moonlite has the separate fallback described in [Setup](setup.en.md).

The firmware reports these values; it does not compensate focus and does not control any heating. Ekos can use the temperature property according to its own refocusing policy.

## When the session goes off the rails

If neither of the two status streams arrives for two seconds, the board tries to restart the lens. It stops after four consecutive failed attempts. Restart the lens from the bench or the supplied INDI driver, or remove and remount it.

For a usable report, open the bench log, enable `LOG ON` (`LOG ALL` for every frame), reproduce the event and export the text. Attach `DEBUG`, the board's firmware version and the lens identity, and send it to the [repository's issues](https://github.com/zUrp-Astronomics/basilisk/issues). A lens not yet supported has its own form, [`new-lens.yml`](../../.github/ISSUE_TEMPLATE/new-lens.yml). A power fault is counted in the diagnostics; the board's silence alone does not tell its cause. The board emits log events only after they are enabled.

The [USB contract](../../7_Docs/PROTOCOL.md) defines every command, response and error. The [repository manual](../../7_Docs/MANUAL.md) adds offline operation and the design choices.
