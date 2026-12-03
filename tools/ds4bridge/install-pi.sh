#!/bin/sh
# Installs the Vitox DS4 bridge on Raspberry Pi OS. Run from the folder that holds this script:
#   sudo sh install-pi.sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
if [ "$(id -u)" != 0 ]; then echo "Run with sudo: sudo sh install-pi.sh"; exit 1; fi

echo "== 1/5 files -> /opt/vitox-bridge"
install -d /opt/vitox-bridge
install -m 644 "$HERE/ds4bridge.py" "$HERE/ds4bridge_pi.py" /opt/vitox-bridge/

echo "== 2/5 self-test"
python3 /opt/vitox-bridge/ds4bridge_pi.py selftest | tail -1

echo "== 3/5 Bluetooth: always on, reconnect the paired DS4 automatically"
if [ -f /etc/bluetooth/main.conf ]; then
  sed -i 's/^#\?AutoEnable=.*/AutoEnable=true/' /etc/bluetooth/main.conf
  grep -q '^AutoEnable=' /etc/bluetooth/main.conf || printf '\n[Policy]\nAutoEnable=true\n' >> /etc/bluetooth/main.conf
fi
rfkill unblock bluetooth 2>/dev/null || true

echo "== 4/5 Wi-Fi power saving off (it adds 50-200 ms bursts of latency)"
if command -v nmcli >/dev/null 2>&1; then
  for c in $(nmcli -t -f NAME,TYPE connection show | awk -F: '$2=="802-11-wireless"{print $1}'); do
    nmcli connection modify "$c" 802-11-wireless.powersave 2 && echo "   $c: powersave off"
  done
fi
iw dev wlan0 set power_save off 2>/dev/null || true

echo "== 5/5 service"
install -m 644 "$HERE/vitox-ds4-bridge.service" /etc/systemd/system/vitox-ds4-bridge.service
systemctl daemon-reload
systemctl enable --now vitox-ds4-bridge.service
sleep 2
systemctl --no-pager --lines=5 status vitox-ds4-bridge.service || true
echo "Done. Live log: journalctl -u vitox-ds4-bridge -f"
