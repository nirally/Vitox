# DS4 bridge on a Raspberry Pi 3B

The Pi pairs with a DualShock 4 over Bluetooth and streams it to Vitox over Wi-Fi (protocol: `ds4-bridge-protocol.md`).
Software: `tools/ds4bridge/ds4bridge_pi.py` (Python standard library only) plus `ds4bridge.py` (shared protocol code).

## 1. SD card (Raspberry Pi Imager on the PC)

* Device **Raspberry Pi 3**, OS **Raspberry Pi OS Lite (64-bit)**, your microSD card.
* OS customisation: hostname `vitox-bridge`, username `vitox` + a password, your Wi-Fi (the Pi 3B only sees
  **2.4 GHz** networks), your country / time zone, **SSH on** (public-key only, key `~/.ssh/vitox_bridge_ed25519.pub`).
* Put the card in the Pi, power it on, wait about 3 minutes (the first boot resizes the card and reboots).

## 2. Install (from the PC)

```
scp -i ~/.ssh/vitox_bridge_ed25519 tools/ds4bridge/{ds4bridge.py,ds4bridge_pi.py,install-pi.sh,vitox-ds4-bridge.service} vitox@vitox-bridge.local:
ssh -i ~/.ssh/vitox_bridge_ed25519 vitox@vitox-bridge.local "sudo sh install-pi.sh"
```

The script copies the files to `/opt/vitox-bridge`, runs the self-test, keeps Bluetooth on, turns Wi-Fi power saving
off (it causes latency bursts) and starts the `vitox-ds4-bridge` service (starts at boot, restarts on failure).

## 3. Pair the DS4 (once)

1. On the Pi: `bluetoothctl`, then `scan on`.
2. On the DS4: hold **Share** and **PS** together until the lightbar flashes quickly in pairs.
3. When `Wireless Controller` appears with its address `XX:XX:...`: `pair XX:XX:...`, `trust XX:XX:...`,
   `connect XX:XX:...`, then `scan off`, `quit`.

After that, pressing **PS** on the DS4 reconnects it to the Pi. The lightbar shows the bridge status: dim blue = no
Vitox listening, green = streaming, orange = battery low, blinking red = battery critical.

## 4. Checks

* `python3 /opt/vitox-bridge/ds4bridge_pi.py list` shows the three input devices of the controller.
* `python3 /opt/vitox-bridge/ds4bridge_pi.py dump` prints live values; run the manual checks in section 7 of the
  protocol. If a motion axis has the wrong sign or order, add `--gyro-map` / `--accel-map` to `ExecStart` in
  `/etc/systemd/system/vitox-ds4-bridge.service` (e.g. `--gyro-map=+x,-z,+y`), then
  `sudo systemctl daemon-reload && sudo systemctl restart vitox-ds4-bridge`.
* From the PC: `python ds4bridge.py listen --bridge vitox-bridge.local --check --seconds 30`.
* Log: `journalctl -u vitox-ds4-bridge -f` (a line every 30 s with report and send rates).

## Notes

* The Pi 3B has one radio for Wi-Fi and Bluetooth. If the stream shows lag spikes, the usual fixes are: a 2.4 GHz
  channel away from crowded ones, the Pi closer to the router, or Ethernet.
