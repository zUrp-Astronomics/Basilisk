---
date: 2026-10-26
status: publication candidate
---

## Firmware and first connection

**Board v1.0 has one right way round.** Its USB-C connector works in one orientation only: flipped, the cable powers the board without reaching the PC. No serial port? Flip the cable before blaming anything else. A blank board has no firmware to tell you with its LED.

The **Install** block below programs the board over USB. It needs a browser with Web Serial: Firefox 151 or later, Chrome or Edge, on a computer. Firefox is listed because it has Web Serial; it has not been tried with the installer or the bench. A blank board takes the other route: First programming of a blank board, below. The block writes the release's full image: **this installation erases the focus mark stored in the board**. For an update that keeps it, use the release's `_flash.zip` package and its `flash.sh` or `flash.cmd` script; the [repository manual](../../7_Docs/MANUAL.md) describes this offline route.

Open this page's **Bench**, select the board's USB port and connect. Bench and firmware come from the same release. Mount a lens and wait for the ready state. Its identity, focus limits and aperture range must appear before you command a move. Only one application can use the serial port: disconnect the bench before opening the astro software.

For a night without network, download the release's `_bench.html` file beforehand: it is the standalone bench. If access from a local file is refused, serve its folder with `python3 -m http.server` and open it from `http://localhost:8000/`. The browser must provide Web Serial, as above.

### First programming of a blank board

**Take esptool.** The five prototypes were programmed this way, sometimes on the second try. The web installer has also flashed a board from this page, but nothing records that the board was blank.

Download the `_flash.zip` of the latest [release](https://github.com/zUrp-Astronomics/basilisk/releases), extract it and, from its folder, with the board's actual port:

```sh
pip install esptool
bash flash.sh /dev/ttyACM0   # Linux
flash.cmd COM3               # Windows
```

Run it again if the first attempt fails to connect. The [repository manual](../../7_Docs/MANUAL.md) says what these scripts write.

Before the first flashing, the board may appear and disappear in a loop in Windows: the ESP32-C3 tries to boot from an empty flash, restarts automatically and resets its USB interface. This behaviour is [documented by Espressif in its FAQ](https://documentation.espressif.com/api/resource/path/docs%2Fprojects%2Fesp-faq%2Fen%2Flatest%2Fesp-faq-en-master.pdf). After a successful full flashing, the USB connection became stable.

## Check before you close the enclosure

Firmware on, enclosure still open. Nothing new to install: the LED and the bench say enough.

1. **Board alone.** Plug in the USB-C, right way round. Steady for 1 s, then a gentle swell every 10 s: powered, no lens. The bench connects.
2. **With a lens.** Mount one. One long flash, faint slow blinking, then a quick rise and slow breathing: ready. The bench shows its identity, focus limits and aperture range.
3. **It moves.** Ask for a small focus move and an aperture change. The bench shows the new values.

Still swelling with a lens on, or a double flash every 2 s: the board does not see the lens, or cannot start it. Pogo contact is the known suspect on this build; a suspect, not a diagnosis. Read the LED, in the Usage tab, lists the other patterns.

Run it again once closed: closing is what can part the pins from the lens. If you cannot seat a lens with the enclosure open, steps 2 and 3 wait until then. Passing says the board talks to this lens, and nothing more about the mechanics.

## Ekos / INDI

Select **Pinefeat CEF** as the focuser and choose the board's serial port. The standard INDI driver handles focus and aperture. The one in this repository adds the mark, aperture readback, lens identity and lens restart, LED brightness, the reported focus limits and the sensor properties.

The supplied driver requires **libindi 2**. From the repository root:

```sh
cmake -S 6_Driver/indi -B build/indi
cmake --build build/indi
sudo cmake --install build/indi
```

Install the C/C++ build tools, CMake, pkg-config and the libindi development package first. On Ubuntu, that package comes from [INDI's PPA](https://launchpad.net/~mutlaqja/+archive/ubuntu/ppa) (`sudo add-apt-repository ppa:mutlaqja/ppa`): it is there to provide libindi 2, because `cmake` refuses to build this driver against libindi 1.9.9. In October 2026 it published libindi 2 for Ubuntu 26.04 only. By default, installation goes to `/usr/local`; keep this prefix to leave the distribution's driver intact. `command -v indi_pinefeat_cef_focus` shows which binary is found. The INDI device keeps the upstream name **Pinefeat EF Lens Controller**. The serial baud rate setting has no effect on native USB.

The [driver reference](../../6_Driver/indi/README.md) details its properties, its provenance and its patch series.

## ASCOM and other clients

Use the [Pinefeat ASCOM driver](https://github.com/pinefeat/cef135) and choose the board's COM port. Basilisk implements its USB command contract. State: the commands this driver sends are played against the simulator ([USB contract § 2.1](../../7_Docs/PROTOCOL.md#21-pinefeats-ascom-driver)). No trial on a board is published.

Moonlite clients can drive focus and read the temperature. This protocol returns **0 °C when the temperature is unknown**; the bench and the Basilisk INDI extension can represent this absence explicitly. For any other client, follow the [USB contract](../../7_Docs/PROTOCOL.md).

## Samyang AF 135 Custom switch

For this recognised model, the [tool station](../../5_App/tool_station/) lets you read and set the M1/M2 assignments: AF, MF or aperture control by the ring (AP). This setting lives **in the lens's flash**, unlike Basilisk's mark.

The [repository manual](../../7_Docs/MANUAL.md) gives the commands and the scope. The tool asks for confirmation before writing and reads the setting back. **Switch the lens's power off and on again after a read as well as after a write.** This configuration is optional; normal focus and aperture control does not need it.
