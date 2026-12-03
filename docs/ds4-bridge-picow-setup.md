# DS4 bridge on a Raspberry Pi Pico W

The Pico W reads a wireless DualShock 4 over Bluetooth and sends it to Vitox over Wi-Fi, using the same
protocol as the Raspberry Pi bridge (`docs/ds4-bridge-protocol.md`, `source` = 2 "picow"). In Vitox it shows up
in **Settings > DS4 Bridge** as `vitox-ds4-picow`.

Source: `tools/ds4bridge/picow/` (C, Pico SDK 2.x, BTstack HID host + lwIP UDP). The user guide is in the README
("Wireless DualShock 4"); this page has the details.

## What you need

* A Raspberry Pi Pico W or Pico WH (the WH is the same board with headers soldered on). Not the plain Pico (no
  radio) and not the Pico 2 W (different chip; untested).
* A micro-USB cable **that carries data** (some cables only charge), and a USB power source for everyday use
  (any phone charger, or a USB port on the Xbox).
* A 2.4 GHz Wi-Fi network (WPA2 or open). The Pico W cannot join 5 GHz networks.

## Flash and set up Wi-Fi (Windows)

The release contains `ds4-bridge\vitox_ds4_picow.uf2` and `flash-picow.bat` / `flash-picow.ps1`.

1. Double-click `flash-picow.bat`.
2. When it asks, hold the white **BOOTSEL** button on the Pico, plug it into the PC, and let go once a drive
   called **RPI-RP2** appears. (A Pico that already runs the bridge is restarted into this mode automatically.)
3. The script copies the firmware, waits for the Pico to restart, then asks for the Wi-Fi name and password and
   sends them to the Pico over USB. The Pico stores them in its flash and joins the network; the script prints its
   IP address.

To change the network later: `flash-picow.bat -WifiOnly`. To update the firmware but keep the network:
`flash-picow.bat -NoWifi`.

The Wi-Fi password only travels over the USB cable to the Pico; the firmware file itself never contains one.

## Pair the DS4 (once)

1. Unplug any other bridge the DS4 knows (for example the Raspberry Pi bridge), so it cannot grab the controller.
2. Power the Pico. Its green LED blinks fast while it joins Wi-Fi, then slowly once Wi-Fi is up.
3. Hold **Share** and **PS** on the DS4 for about 5 seconds, until the lightbar double-blinks.
4. Within a few seconds the lightbar turns dim blue and the Pico LED stays on.

After that, pressing **PS** reconnects the DS4 (the pairing is stored in the Pico's flash and survives power
cycles and firmware updates).

## Status

| Pico LED | Meaning |
|---|---|
| double blink | no Wi-Fi network set up yet: run `flash-picow.bat -WifiOnly` |
| fast blink | joining Wi-Fi (wrong password or 5 GHz network if it never stops) |
| slow blink | Wi-Fi up, no controller |
| steady | controller connected |

Lightbar colours are the same as the Pi bridge (protocol section 6): dim blue = no subscriber, green = streaming,
orange = battery 10..20 %, red blinking = battery below 10 %.

The Pico prints a log on its USB serial port (any terminal, 115200 baud): Wi-Fi address, Bluetooth events and a
status line every 10 seconds (`reports/s`, `sent/s`, battery, subscriber).

## Radio notes (measured with a DS4, 2026-12-03)

The CYW43439 shares one radio between Bluetooth and Wi-Fi.

* **Coexistence mode:** with the chip's default (`btc_mode` 1) Bluetooth only gets short windows while Wi-Fi is
  active, so DS4 reports arrived in bursts of about 5 every 62.5 ms (~90 reports/s, ~200 gaps over 20 ms per 12 s).
  The firmware sets `btc_mode` 0, which passes the full ~250 reports/s (longest Bluetooth gap ~27 ms), and checks it
  once a second.
* **Wi-Fi power save** stays on (PM2 "performance"): with power save off the Wi-Fi radio listens all the time and
  starves Bluetooth; "aggressive" power save delays the stream.
* `DS4_POLL_MS` (default 4 = 250 reports per second) is the report interval asked for in the DS4 output report.

Serial tuning commands (single characters): `n` / `p` / `a` = Wi-Fi power save none / performance / aggressive,
`0`..`5` = `btc_mode`, `d` = stop forcing `btc_mode`, `s` = print settings. Line commands: `INFO`, and
`WIFI <name as hex> <password as hex>` (what the flash script sends).

## Building the firmware

Needs the Arm GNU toolchain, Pico SDK 2.x, prebuilt `picotool` and `pioasm` (raspberrypi/pico-sdk-tools), CMake and
Ninja. `build.ps1` expects them under `C:\Vitox\tools\pico\{arm,pico-sdk,picotool,sdk-tools}` (`-Pico <dir>` for
another place).

* `.\build.ps1 -Release`: the firmware to share (`build-release\vitox_ds4_picow.uf2`), never with a built-in network.
* `.\build.ps1`: development build. If `wifi_secrets.cmake` exists (copy `wifi_secrets.cmake.example`; ignored by
  git) its network is built in as a fallback when none is stored on the Pico. Do not share such a build.

## Tests

`host_test.c` checks the report parser and packet builder on a PC, and `host_check.py` cross-checks the packets
against the reference implementation:

```
cl /DFW_MAJOR=1 /DFW_MINOR=1 /DFW_PATCH=0 host_test.c ds4_report.c proto.c
host_test.exe | python host_check.py
```
