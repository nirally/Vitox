#!/usr/bin/env python3
"""Vitox DS4 bridge for Linux (Raspberry Pi 3B): DualShock 4 over Bluetooth -> kernel input devices -> UDP protocol v1
(docs/ds4-bridge-protocol.md). Python 3.8+, standard library only. Needs ds4bridge.py in the same folder.

The kernel driver (hid-playstation, or hid-sony on older kernels) splits one DS4 into three input devices that share
the controller's Bluetooth address: the gamepad (buttons, sticks, triggers, D-pad), "... Motion Sensors" (accelerometer
+ gyroscope, factory calibrated by the driver) and "... Touchpad" (two fingers + the touchpad click). This program reads
all three, keeps one protocol STATE, and streams it to the Vitox that subscribed (section 5.1 timing: every new report,
at most max_rate, keep-alive 100 ms, heartbeat 1 s when no controller is connected).

  run        the bridge (what the systemd service starts)
  list       show the input devices this program would use, then exit
  dump       print the live controller state on this console (no network), for the manual checks in section 7
  selftest   feed synthetic kernel events through the parser and check the result (runs on any OS)

Examples:
  sudo python3 ds4bridge_pi.py run
  python3 ds4bridge_pi.py dump
  python3 ds4bridge_pi.py run --gyro-map=+x,+y,+z --accel-map=+x,+y,+z
"""
import argparse
import errno
import glob
import math
import os
import select
import socket
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ds4bridge as d  # noqa: E402

VERSION = "1.0.0"

# ------------------------------------------------------------------------------------------- Linux input constants
EV_SYN, EV_KEY, EV_ABS = 0x00, 0x01, 0x03
SYN_REPORT, SYN_DROPPED = 0, 3
ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ = 0x00, 0x01, 0x02, 0x03, 0x04, 0x05
ABS_HAT0X, ABS_HAT0Y = 0x10, 0x11
ABS_MT_SLOT, ABS_MT_POSITION_X, ABS_MT_POSITION_Y, ABS_MT_TRACKING_ID = 0x2F, 0x35, 0x36, 0x39
BTN_LEFT = 0x110
BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST = 0x130, 0x131, 0x133, 0x134
BTN_TL, BTN_TR, BTN_TL2, BTN_TR2 = 0x136, 0x137, 0x138, 0x139
BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR = 0x13A, 0x13B, 0x13C, 0x13D, 0x13E
KEY_MAX = 0x2FF

# kernel key code -> protocol button bit (section 4.1.1). BTN_NORTH is triangle and BTN_WEST square on both drivers.
PAD_KEYS = {BTN_SOUTH: 0, BTN_EAST: 1, BTN_WEST: 2, BTN_NORTH: 3, BTN_TL: 4, BTN_TR: 5, BTN_TL2: 6, BTN_TR2: 7,
            BTN_SELECT: 8, BTN_START: 9, BTN_THUMBL: 10, BTN_THUMBR: 11, BTN_MODE: 12}
TOUCH_CLICK_BIT = 13
DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT = 14, 15, 16, 17

INPUT_EVENT = struct.Struct("@llHHi")  # struct input_event: timeval (2 x long), type, code, value
ABSINFO = struct.Struct("@6i")         # struct input_absinfo: value, minimum, maximum, fuzz, flat, resolution

# DS4 resolutions used by both drivers when a device reports resolution 0
DEFAULT_ACCEL_RES = 8192   # counts per g
DEFAULT_GYRO_RES = 1024    # counts per degree/s


def _ioc_read(nr, size):
    return (2 << 30) | (size << 16) | (ord("E") << 8) | nr


def EVIOCGABS(axis):
    return _ioc_read(0x40 + axis, ABSINFO.size)


def EVIOCGKEY(length):
    return _ioc_read(0x18, length)


# ------------------------------------------------------------------------------------------- device discovery
def read_proc_devices(text=None):
    """/proc/bus/input/devices -> list of dicts: name, uniq, phys, event (e.g. 'event5'), sysfs."""
    if text is None:
        try:
            with open("/proc/bus/input/devices") as f:
                text = f.read()
        except OSError:
            return []
    out = []
    for block in text.strip().split("\n\n"):
        dev = {"name": "", "uniq": "", "phys": "", "event": None, "sysfs": ""}
        for line in block.splitlines():
            if line.startswith("N: Name="):
                dev["name"] = line[8:].strip().strip('"')
            elif line.startswith("U: Uniq="):
                dev["uniq"] = line[8:].strip().lower()
            elif line.startswith("P: Phys="):
                dev["phys"] = line[8:].strip().lower()
            elif line.startswith("S: Sysfs="):
                dev["sysfs"] = line[9:].strip()
            elif line.startswith("H: Handlers="):
                for h in line[12:].split():
                    if h.startswith("event"):
                        dev["event"] = h
        if dev["event"]:
            out.append(dev)
    return out


def is_controller_name(name):
    n = name.lower()
    return "wireless controller" in n or "dualshock" in n or "dualsense" in n


def role_of(name):
    n = name.lower()
    if n.endswith("motion sensors"):
        return "motion"
    if n.endswith("touchpad"):
        return "touch"
    return "pad"


def find_controllers(devs):
    """Group the controller input devices by their shared identity (Bluetooth address; USB phys prefix otherwise).
    -> list of {'id', 'name', 'pad', 'motion', 'touch'} with event names, controllers that have a gamepad first."""
    groups = {}
    for dev in devs:
        if not is_controller_name(dev["name"]):
            continue
        key = dev["uniq"] or dev["phys"].split("/")[0] or dev["event"]
        g = groups.setdefault(key, {"id": key, "name": "", "pad": None, "motion": None, "touch": None})
        role = role_of(dev["name"])
        g[role] = dev["event"]
        if role == "pad":
            g["name"] = dev["name"]
    return sorted(groups.values(), key=lambda g: (g["pad"] is None, g["id"]))


# ------------------------------------------------------------------------------------------- controller state
def parse_axis_map(spec):
    """'+x,+y,+z' -> [(source index, sign)] for output X, Y, Z."""
    parts = [p.strip().lower() for p in spec.split(",")]
    if len(parts) != 3:
        raise ValueError("axis map needs three entries, e.g. +x,+y,+z")
    out = []
    for p in parts:
        sign = -1.0 if p.startswith("-") else 1.0
        axis = p.lstrip("+-")
        if axis not in ("x", "y", "z"):
            raise ValueError("bad axis %r" % p)
        out.append(("xyz".index(axis), sign))
    if sorted(i for i, _ in out) != [0, 1, 2]:
        raise ValueError("axis map must use x, y and z once each")
    return out


def radial_deadzone(x, y, dz):
    m = math.hypot(x, y)
    if m <= dz or m == 0.0:
        return 0.0, 0.0
    scale = min(1.0, (m - dz) / (1.0 - dz)) / m
    return x * scale, y * scale


class Controller:
    """Kernel events of the three devices -> one protocol state. Pure logic (no I/O), so the selftest can drive it."""

    def __init__(self, absinfo, deadzone=0.05, gyro_map="+x,+y,+z", accel_map="+x,+y,+z"):
        # absinfo: {role: {code: (value, min, max, fuzz, flat, res)}}
        self.absinfo = absinfo
        self.deadzone = deadzone
        self.gyro_map = parse_axis_map(gyro_map)
        self.accel_map = parse_axis_map(accel_map)
        self.keys = 0                       # protocol button bits from the gamepad device
        self.touch_click = False
        self.hat = [0, 0]
        self.abs = {"pad": {}, "motion": {}, "touch": {}}
        self.slot = 0
        self.fingers = [{"id": -1, "x": 0, "y": 0}, {"id": -1, "x": 0, "y": 0}]
        self.has_motion = "motion" in absinfo
        self.has_touch = "touch" in absinfo
        for role, axes in absinfo.items():
            for code, info in axes.items():
                self.abs[role][code] = info[0]
        self.reports = 0

    # --- event input
    def event(self, role, etype, code, value):
        """Feed one kernel event. Returns True on SYN_REPORT (a complete report)."""
        if etype == EV_SYN:
            if code == SYN_REPORT:
                self.reports += 1
                return True
            return False
        if etype == EV_KEY:
            if role == "pad" and code in PAD_KEYS:
                bit = 1 << PAD_KEYS[code]
                self.keys = (self.keys | bit) if value else (self.keys & ~bit)
            elif role == "touch" and code == BTN_LEFT:
                self.touch_click = bool(value)
            return False
        if etype == EV_ABS:
            if role == "pad" and code == ABS_HAT0X:
                self.hat[0] = value
            elif role == "pad" and code == ABS_HAT0Y:
                self.hat[1] = value
            elif role == "touch" and code == ABS_MT_SLOT:
                self.slot = value
            elif role == "touch" and code in (ABS_MT_TRACKING_ID, ABS_MT_POSITION_X, ABS_MT_POSITION_Y):
                if 0 <= self.slot < 2:
                    f = self.fingers[self.slot]
                    if code == ABS_MT_TRACKING_ID:
                        f["id"] = value
                    elif code == ABS_MT_POSITION_X:
                        f["x"] = value
                    else:
                        f["y"] = value
            else:
                self.abs[role][code] = value
        return False

    def set_keys_bitmap(self, role, bitmap):
        """EVIOCGKEY result (bytes) -> key state, used at open and after SYN_DROPPED."""
        def down(code):
            return code // 8 < len(bitmap) and bitmap[code // 8] & (1 << (code % 8))
        if role == "pad":
            self.keys = 0
            for code, bit in PAD_KEYS.items():
                if down(code):
                    self.keys |= 1 << bit
        elif role == "touch":
            self.touch_click = bool(down(BTN_LEFT))

    # --- scaling
    def _norm_stick(self, code):
        info = self.absinfo.get("pad", {}).get(code)
        v = self.abs["pad"].get(code, 0)
        if not info or info[2] == info[1]:
            return 0.0
        mid = (info[1] + info[2]) / 2.0
        half = (info[2] - info[1]) / 2.0
        return max(-1.0, min(1.0, (v - mid) / half))

    def _norm_trigger(self, code):
        info = self.absinfo.get("pad", {}).get(code)
        v = self.abs["pad"].get(code, 0)
        if not info or info[2] == info[1]:
            return 0.0
        return max(0.0, min(1.0, (v - info[1]) / float(info[2] - info[1])))

    def _vec(self, codes, default_res, mapping):
        info = self.absinfo.get("motion", {})
        raw = []
        for c in codes:
            res = (info.get(c) or (0, 0, 0, 0, 0, 0))[5] or default_res
            raw.append(self.abs["motion"].get(c, 0) / float(res))
        return tuple(raw[i] * s for i, s in mapping)

    def _touch_point(self, f):
        if f["id"] < 0:
            return (0, 0, 0, 0)
        tinfo = self.absinfo.get("touch", {})
        xi = tinfo.get(ABS_MT_POSITION_X) or (0, 0, 1919, 0, 0, 0)
        yi = tinfo.get(ABS_MT_POSITION_Y) or (0, 0, 942, 0, 0, 0)
        x = (f["x"] - xi[1]) * 1919.0 / max(1, xi[2] - xi[1])
        y = (f["y"] - yi[1]) * 942.0 / max(1, yi[2] - yi[1])
        return (1, f["id"] & 0x7F, int(round(max(0, min(1919, x)))), int(round(max(0, min(942, y)))))

    def state(self, battery=255, power=0):
        s = d.neutral_state(conn=1)
        buttons = self.keys
        if self.touch_click:
            buttons |= 1 << TOUCH_CLICK_BIT
        if self.hat[1] < 0:
            buttons |= 1 << DPAD_UP
        if self.hat[1] > 0:
            buttons |= 1 << DPAD_DOWN
        if self.hat[0] < 0:
            buttons |= 1 << DPAD_LEFT
        if self.hat[0] > 0:
            buttons |= 1 << DPAD_RIGHT
        s["buttons"] = buttons
        s["lx"], s["ly"] = radial_deadzone(self._norm_stick(ABS_X), self._norm_stick(ABS_Y), self.deadzone)
        s["rx"], s["ry"] = radial_deadzone(self._norm_stick(ABS_RX), self._norm_stick(ABS_RY), self.deadzone)
        s["l2"] = self._norm_trigger(ABS_Z)
        s["r2"] = self._norm_trigger(ABS_RZ)
        caps = 0
        if self.has_motion:
            s["gyro"] = self._vec((ABS_RX, ABS_RY, ABS_RZ), DEFAULT_GYRO_RES, self.gyro_map)
            s["accel"] = self._vec((ABS_X, ABS_Y, ABS_Z), DEFAULT_ACCEL_RES, self.accel_map)
            caps |= 1
        if self.has_touch:
            s["touch"] = [self._touch_point(self.fingers[0]), self._touch_point(self.fingers[1])]
            caps |= 2
        s["caps"] = caps
        s["battery"], s["power"] = battery, power
        return s


# ------------------------------------------------------------------------------------------- sysfs helpers
def hid_sysfs_dir(event):
    """/sys/class/input/eventN -> the HID device directory (holds leds/ and power_supply/)."""
    # /sys/class/input/eventN/device is .../<hid>/input/inputM; its own "device" link is the HID device
    return os.path.realpath("/sys/class/input/%s/device/device" % event)


def read_battery(hid_dir):
    """-> (battery 0..100 or 255, power 0..3)."""
    for ps in glob.glob(os.path.join(hid_dir, "power_supply", "*")):
        try:
            with open(os.path.join(ps, "capacity")) as f:
                cap = max(0, min(100, int(f.read().strip())))
        except (OSError, ValueError):
            continue
        status = ""
        try:
            with open(os.path.join(ps, "status")) as f:
                status = f.read().strip().lower()
        except OSError:
            pass
        power = {"discharging": 1, "charging": 2, "full": 3}.get(status, 0)
        return cap, power
    return 255, 0


class Lightbar:
    """Best effort: the DS4 lightbar through sysfs (multicolour LED on hid-playstation, red/green/blue on hid-sony)."""

    def __init__(self, hid_dir, enabled=True):
        self.multi = None
        self.rgb = None
        self.last = None
        if not enabled:
            return
        leds = glob.glob(os.path.join(hid_dir, "leds", "*"))
        for led in leds:
            if os.path.exists(os.path.join(led, "multi_intensity")) and "indicator" in os.path.basename(led):
                self.multi = led
                return
        parts = {}
        for led in leds:
            base = os.path.basename(led)
            for c in ("red", "green", "blue"):
                if base.endswith(":" + c):
                    parts[c] = led
        if len(parts) == 3:
            self.rgb = parts

    @staticmethod
    def _write(path, text):
        try:
            with open(path, "w") as f:
                f.write(text)
        except OSError:
            pass

    def set(self, r, g, b):
        if (r, g, b) == self.last:
            return
        self.last = (r, g, b)
        if self.multi:
            self._write(os.path.join(self.multi, "multi_intensity"), "%d %d %d" % (r, g, b))
            self._write(os.path.join(self.multi, "brightness"), "255")
        elif self.rgb:
            for c, v in zip(("red", "green", "blue"), (r, g, b)):
                self._write(os.path.join(self.rgb[c], "brightness"), str(v))


def status_colour(subscribed, battery, lightbar_req, now):
    mode, r, g, b = lightbar_req
    if subscribed and mode == 1:
        return (r, g, b)
    if not subscribed:
        return (0, 0, 40)                     # dim blue: connected, nobody listening
    if battery != 255 and battery < 10:
        return (255, 0, 0) if int(now) % 2 == 0 else (0, 0, 0)  # red, slow blink
    if battery != 255 and battery <= 20:
        return (255, 100, 0)                  # orange
    return (0, 255, 0)                        # green


# ------------------------------------------------------------------------------------------- open devices
class OpenController:
    def __init__(self, group, args):
        import fcntl  # Linux only
        self.fcntl = fcntl
        self.group = group
        self.fds = {}
        try:
            for role in ("pad", "motion", "touch"):
                ev = group[role]
                if ev:
                    self.fds[role] = os.open("/dev/input/" + ev, os.O_RDONLY | os.O_NONBLOCK)
        except OSError:
            self.close()
            raise
        absinfo = {}
        codes = {"pad": (ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ, ABS_HAT0X, ABS_HAT0Y),
                 "motion": (ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ),
                 "touch": (ABS_MT_POSITION_X, ABS_MT_POSITION_Y)}
        for role, fd in self.fds.items():
            absinfo[role] = {}
            for c in codes[role]:
                info = self.get_abs(fd, c)
                if info:
                    absinfo[role][c] = info
        self.ctl = Controller(absinfo, args.deadzone, args.gyro_map, args.accel_map)
        self.resync()
        self.hid_dir = hid_sysfs_dir(group["pad"]) if group["pad"] else ""
        self.lightbar = Lightbar(self.hid_dir, not args.no_lightbar)
        self.battery, self.power = read_battery(self.hid_dir)
        self.battery_at = time.monotonic()

    def get_abs(self, fd, code):
        buf = bytearray(ABSINFO.size)
        try:
            self.fcntl.ioctl(fd, EVIOCGABS(code), buf)
        except OSError:
            return None
        return ABSINFO.unpack(bytes(buf))

    def resync(self, role=None):
        """Re-read absolute values and key states (at open and after SYN_DROPPED)."""
        for r, fd in self.fds.items():
            if role and r != role:
                continue
            for c in list(self.ctl.absinfo.get(r, {})):
                info = self.get_abs(fd, c)
                if info:
                    self.ctl.event(r, EV_ABS, c, info[0])
            buf = bytearray(KEY_MAX // 8 + 1)
            try:
                self.fcntl.ioctl(fd, EVIOCGKEY(len(buf)), buf)
                self.ctl.set_keys_bitmap(r, bytes(buf))
            except OSError:
                pass

    def read_all(self, ready_fds):
        """Read pending events. -> True if a complete report arrived. Raises OSError(ENODEV) when the DS4 is gone."""
        got = False
        for role, fd in self.fds.items():
            if fd not in ready_fds:
                continue
            while True:
                try:
                    data = os.read(fd, INPUT_EVENT.size * 64)
                except BlockingIOError:
                    break
                if not data:
                    raise OSError(errno.ENODEV, "device closed")
                dropped = False
                for off in range(0, len(data) - INPUT_EVENT.size + 1, INPUT_EVENT.size):
                    _, _, etype, code, value = INPUT_EVENT.unpack_from(data, off)
                    if etype == EV_SYN and code == SYN_DROPPED:
                        dropped = True
                        continue
                    if dropped:  # ignore everything up to the next SYN_REPORT, then resync from the kernel state
                        if etype == EV_SYN and code == SYN_REPORT:
                            dropped = False
                            self.resync(role)
                            got = True
                        continue
                    if self.ctl.event(role, etype, code, value):
                        got = True
        return got

    def update_battery(self, now):
        if now - self.battery_at >= 5.0:
            self.battery_at = now
            self.battery, self.power = read_battery(self.hid_dir)

    def close(self):
        for fd in self.fds.values():
            try:
                os.close(fd)
            except OSError:
                pass
        self.fds = {}


# ------------------------------------------------------------------------------------------- the bridge
class PiBridge(d.FakeBridge):
    """Reuses the fake bridge's DISCOVER / SUBSCRIBE / PING handling; streams the real controller instead."""

    def __init__(self, args):
        super().__init__(name=args.name, source=d.SRC_PI3B, connected=False, quiet=False)
        self.args = args
        self.ctrl = None
        self.next_scan = 0.0
        self.last_send = 0.0
        self.dirty = False
        self.stats_at = time.monotonic()
        self.stats_reports = 0
        self.stats_sent = 0

    def log(self, *a):
        print(time.strftime("%H:%M:%S"), "[bridge]", *a, flush=True)

    def try_open(self, now):
        if now < self.next_scan:
            return
        self.next_scan = now + 1.0
        groups = [g for g in find_controllers(read_proc_devices()) if g["pad"]]
        if not groups:
            return
        g = groups[0]
        try:
            self.ctrl = OpenController(g, self.args)
        except OSError as e:
            self.log("cannot open %s (%s): %s" % (g["name"], g["id"], e))
            self.ctrl = None
            return
        self.connected = True
        self.battery = self.ctrl.battery if self.ctrl.battery != 255 else 80
        self.dirty = True
        self.log("controller connected: %s [%s] pad=%s motion=%s touch=%s battery=%s lightbar=%s" % (
            g["name"], g["id"], g["pad"], g["motion"], g["touch"],
            "%d%%" % self.ctrl.battery if self.ctrl.battery != 255 else "?",
            "multicolour" if self.ctrl.lightbar.multi else "rgb" if self.ctrl.lightbar.rgb else "none"))

    def drop_controller(self, why):
        if self.ctrl:
            self.log("controller disconnected (%s)" % why)
            self.ctrl.close()
        self.ctrl = None
        self.connected = False
        self.next_scan = time.monotonic() + 1.0

    def send_state(self, s, flags):
        try:
            self.sock.sendto(d.pack(d.T_STATE, self.source, self.next_seq(d.T_STATE), d.now_us(), d.state_body(s), flags),
                             self.sub)
            self.sent += 1
            self.stats_sent += 1
        except OSError:
            pass

    def run(self, seconds=None):
        self.log("Vitox DS4 bridge %s '%s' on UDP %d (protocol v%d)" % (VERSION, self.name, d.CONTROL_PORT, d.VERSION))
        t_start = time.monotonic()
        last_heartbeat = 0.0
        while True:
            now = time.monotonic()
            if seconds is not None and now - t_start >= seconds:
                break
            if not self.ctrl:
                self.try_open(now)
            # wait for a kernel event, a control packet, or the next send deadline
            fds = [self.sock] + (list(self.ctrl.fds.values()) if self.ctrl else [])
            min_interval = 1.0 / max(1, self.max_rate)
            if self.sub and self.ctrl:
                if self.dirty:
                    timeout = max(0.0, self.last_send + min_interval - now)
                else:
                    timeout = max(0.0, self.last_send + 0.1 - now)
            else:
                timeout = 0.25
            try:
                ready, _, _ = select.select(fds, [], [], timeout)
            except (OSError, ValueError):
                ready = []
            if self.sock in ready:
                while True:
                    try:
                        pkt, addr = self.sock.recvfrom(2048)
                    except (BlockingIOError, socket.timeout):
                        break
                    except ConnectionResetError:
                        continue
                    self.handle(pkt, addr)
            now = time.monotonic()
            if self.ctrl:
                try:
                    if self.ctrl.read_all(set(ready)):
                        self.dirty = True
                        self.stats_reports += 1
                except OSError as e:
                    self.drop_controller(e.strerror or str(e))
            if self.sub and now > self.sub_until:
                self.log("subscription from %s expired (no SUBSCRIBE for 3 s)" % self.sub[0])
                self.sub = None
            if self.ctrl:
                self.ctrl.update_battery(now)
                if self.ctrl.battery != 255:
                    self.battery = self.ctrl.battery
                self.ctrl.lightbar.set(*status_colour(self.sub is not None, self.ctrl.battery, self.lightbar, now))
            if self.sub:
                if self.ctrl:
                    if self.dirty and now - self.last_send >= min_interval:
                        self.send_state(self.ctrl.ctl.state(self.ctrl.battery, self.ctrl.power), 0)
                        self.last_send, self.dirty = now, False
                    elif now - self.last_send >= 0.1:
                        self.send_state(self.ctrl.ctl.state(self.ctrl.battery, self.ctrl.power), d.FLAG_HEARTBEAT)
                        self.last_send = now
                elif now - last_heartbeat >= 1.0:
                    self.send_state(d.neutral_state(0), d.FLAG_HEARTBEAT)
                    last_heartbeat = now
            if now - self.stats_at >= 30.0:
                span = now - self.stats_at
                self.log("%s | reports %.0f/s | sent %.0f/s | %s" % (
                    "controller on" if self.ctrl else "no controller", self.stats_reports / span,
                    self.stats_sent / span, "streaming to %s:%d" % self.sub if self.sub else "no subscriber"))
                self.stats_at, self.stats_reports, self.stats_sent = now, 0, 0
        if self.ctrl:
            self.ctrl.close()
        self.sock.close()


# ------------------------------------------------------------------------------------------- commands
def cmd_list(args):
    devs = read_proc_devices()
    groups = find_controllers(devs)
    if not groups:
        print("No DualShock 4 input devices found. Is the controller paired and connected (bluetoothctl info)?")
        return 1
    for g in groups:
        print("%s  [%s]  pad=%s motion=%s touch=%s" % (g["name"] or "(no gamepad device)", g["id"], g["pad"],
                                                       g["motion"], g["touch"]))
    return 0


def cmd_dump(args):
    groups = [g for g in find_controllers(read_proc_devices()) if g["pad"]]
    if not groups:
        print("No DualShock 4 found.")
        return 1
    oc = OpenController(groups[0], args)
    print("Reading %s [%s]. Ctrl+C to stop." % (groups[0]["name"], groups[0]["id"]))
    last = 0.0
    try:
        while True:
            ready, _, _ = select.select(list(oc.fds.values()), [], [], 0.5)
            oc.read_all(set(ready))
            now = time.monotonic()
            if now - last >= 0.1:
                last = now
                s = oc.ctl.state(*read_battery(oc.hid_dir))
                t = s["touch"][0]
                sys.stdout.write("\rbtn %-22s L %+.2f %+.2f R %+.2f %+.2f L2 %.2f R2 %.2f | gyro %+7.1f %+7.1f %+7.1f "
                                 "| accel %+.2f %+.2f %+.2f | touch %s   " % (
                                     d.button_names(s["buttons"])[:22], s["lx"], s["ly"], s["rx"], s["ry"], s["l2"],
                                     s["r2"], *s["gyro"], *s["accel"], "%d,%d" % (t[2], t[3]) if t[0] else "-"))
                sys.stdout.flush()
    except KeyboardInterrupt:
        print()
    except OSError as e:
        print("\ncontroller gone: %s" % e)
    oc.close()
    return 0


def cmd_selftest(args):
    ok = True

    def check(name, cond):
        nonlocal ok
        print(("PASS " if cond else "FAIL ") + name)
        ok = ok and cond

    proc = """I: Bus=0005 Vendor=054c Product=09cc Version=8100
N: Name="Sony Interactive Entertainment Wireless Controller"
P: Phys=b8:27:eb:00:00:01
S: Sysfs=/devices/platform/soc/hci0/0005:054C:09CC.0001/input/input5
U: Uniq=a4:ae:12:34:56:78
H: Handlers=event5 js0

I: Bus=0005 Vendor=054c Product=09cc Version=8100
N: Name="Sony Interactive Entertainment Wireless Controller Motion Sensors"
P: Phys=b8:27:eb:00:00:01
U: Uniq=a4:ae:12:34:56:78
H: Handlers=event6

I: Bus=0005 Vendor=054c Product=09cc Version=8100
N: Name="Sony Interactive Entertainment Wireless Controller Touchpad"
P: Phys=b8:27:eb:00:00:01
U: Uniq=a4:ae:12:34:56:78
H: Handlers=mouse0 event7

I: Bus=0003 Vendor=046d Product=c52b Version=0111
N: Name="Logitech USB Receiver"
U: Uniq=
H: Handlers=kbd event0
"""
    groups = find_controllers(read_proc_devices(proc))
    check("discovery groups the 3 DS4 devices", len(groups) == 1 and groups[0]["pad"] == "event5"
          and groups[0]["motion"] == "event6" and groups[0]["touch"] == "event7")

    # hid-playstation DS4 ranges
    absinfo = {
        "pad": {ABS_X: (128, 0, 255, 0, 0, 0), ABS_Y: (128, 0, 255, 0, 0, 0), ABS_RX: (128, 0, 255, 0, 0, 0),
                ABS_RY: (128, 0, 255, 0, 0, 0), ABS_Z: (0, 0, 255, 0, 0, 0), ABS_RZ: (0, 0, 255, 0, 0, 0),
                ABS_HAT0X: (0, -1, 1, 0, 0, 0), ABS_HAT0Y: (0, -1, 1, 0, 0, 0)},
        "motion": {ABS_X: (0, -32768, 32767, 0, 0, 8192), ABS_Y: (8192, -32768, 32767, 0, 0, 8192),
                   ABS_Z: (0, -32768, 32767, 0, 0, 8192), ABS_RX: (0, -2097152, 2097152, 0, 0, 1024),
                   ABS_RY: (0, -2097152, 2097152, 0, 0, 1024), ABS_RZ: (0, -2097152, 2097152, 0, 0, 1024)},
        "touch": {ABS_MT_POSITION_X: (0, 0, 1919, 0, 0, 0), ABS_MT_POSITION_Y: (0, 0, 941, 0, 0, 0)},
    }
    c = Controller(absinfo, deadzone=0.05)
    s = c.state()
    check("idle: no buttons, centred sticks", s["buttons"] == 0 and abs(s["lx"]) < 1e-6 and abs(s["ry"]) < 1e-6)
    check("idle: accel (0, +1, 0) g", abs(s["accel"][1] - 1.0) < 1e-6 and s["accel"][0] == 0 and s["accel"][2] == 0)
    check("caps motion + touch", s["caps"] == 3 and s["conn"] == 1)

    for code, val in ((BTN_SOUTH, 1), (BTN_NORTH, 1), (BTN_MODE, 1)):
        c.event("pad", EV_KEY, code, val)
    c.event("pad", EV_ABS, ABS_HAT0X, -1)
    c.event("pad", EV_ABS, ABS_HAT0Y, -1)
    c.event("touch", EV_KEY, BTN_LEFT, 1)
    check("report boundary", c.event("pad", EV_SYN, SYN_REPORT, 0))
    s = c.state()
    want = (1 << 0) | (1 << 3) | (1 << 12) | (1 << 13) | (1 << 14) | (1 << 16)
    check("buttons cross+triangle+PS+touch click+up+left = 0x%X (got 0x%X)" % (want, s["buttons"]), s["buttons"] == want)
    c.event("pad", EV_KEY, BTN_NORTH, 0)
    c.event("pad", EV_ABS, ABS_HAT0X, 0)
    check("release triangle + left", not c.state()["buttons"] & ((1 << 3) | (1 << 16)))

    c.event("pad", EV_ABS, ABS_X, 255)
    c.event("pad", EV_ABS, ABS_Y, 0)
    c.event("pad", EV_ABS, ABS_RX, 130)  # inside the deadzone
    c.event("pad", EV_ABS, ABS_Z, 255)
    s = c.state()
    check("left stick up-right reaches the rim", s["lx"] > 0.69 and s["ly"] < -0.69 and math.hypot(s["lx"], s["ly"]) <= 1.0001)
    check("right stick small push is in the deadzone", s["rx"] == 0.0)
    check("L2 full = 1.0", abs(s["l2"] - 1.0) < 1e-6 and s["r2"] == 0.0)

    c.event("motion", EV_ABS, ABS_RY, 1024 * 90)   # 90 deg/s yaw
    c.event("motion", EV_ABS, ABS_Z, -8192)
    s = c.state()
    check("gyro yaw 90 deg/s", abs(s["gyro"][1] - 90.0) < 1e-6)
    check("accel z -1 g", abs(s["accel"][2] + 1.0) < 1e-6)
    c2 = Controller(absinfo, gyro_map="-x,+z,-y")
    c2.event("motion", EV_ABS, ABS_RX, 1024 * 10)
    c2.event("motion", EV_ABS, ABS_RZ, 1024 * 20)
    g = c2.state()["gyro"]
    check("axis map -x,+z,-y", abs(g[0] + 10) < 1e-6 and abs(g[1] - 20) < 1e-6 and abs(g[2]) < 1e-6)

    c.event("touch", EV_ABS, ABS_MT_SLOT, 0)
    c.event("touch", EV_ABS, ABS_MT_TRACKING_ID, 5)
    c.event("touch", EV_ABS, ABS_MT_POSITION_X, 1919)
    c.event("touch", EV_ABS, ABS_MT_POSITION_Y, 941)
    c.event("touch", EV_ABS, ABS_MT_SLOT, 1)
    c.event("touch", EV_ABS, ABS_MT_TRACKING_ID, 6)
    c.event("touch", EV_ABS, ABS_MT_POSITION_X, 0)
    c.event("touch", EV_ABS, ABS_MT_POSITION_Y, 0)
    t = c.state()["touch"]
    check("two fingers, corner scaled to 1919,942", t[0] == (1, 5, 1919, 942) and t[1] == (1, 6, 0, 0))
    c.event("touch", EV_ABS, ABS_MT_TRACKING_ID, -1)
    check("finger 2 lifted", c.state()["touch"][1] == (0, 0, 0, 0))

    bitmap = bytearray(KEY_MAX // 8 + 1)
    bitmap[BTN_EAST // 8] |= 1 << (BTN_EAST % 8)
    c.set_keys_bitmap("pad", bytes(bitmap))
    check("key resync: only circle down", c.state()["buttons"] & 0x1FFF == (1 << 1))

    body = d.state_body(c.state(77, 1))
    back = d.parse_state(body)
    check("state packs into the 68-byte body", len(body) == 68 and back["battery"] == 77 and back["caps"] == 3)
    check("status colours", status_colour(False, 80, (0, 0, 0, 0), 0) == (0, 0, 40)
          and status_colour(True, 80, (0, 0, 0, 0), 0) == (0, 255, 0)
          and status_colour(True, 15, (0, 0, 0, 0), 0) == (255, 100, 0)
          and status_colour(True, 80, (1, 1, 2, 3), 0) == (1, 2, 3))
    check("input_event struct is 16 or 24 bytes", INPUT_EVENT.size in (16, 24))
    print("SELFTEST", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description="Vitox DS4 bridge for Linux (protocol v1)")
    ap.add_argument("command", choices=["run", "list", "dump", "selftest"])
    ap.add_argument("--name", default=socket.gethostname()[:32] or "pi3b-bridge", help="name shown in Vitox")
    ap.add_argument("--deadzone", type=float, default=0.05, help="radial stick deadzone (spec: 0.06 or less)")
    ap.add_argument("--gyro-map", default="+x,+y,+z", help="kernel gyro axes -> protocol X,Y,Z, e.g. +x,-z,+y")
    ap.add_argument("--accel-map", default="+x,+y,+z", help="kernel accel axes -> protocol X,Y,Z")
    ap.add_argument("--no-lightbar", action="store_true", help="leave the lightbar alone")
    ap.add_argument("--seconds", type=float, default=None, help="run: stop after this many seconds")
    args = ap.parse_args(argv)
    if args.command == "selftest":
        return cmd_selftest(args)
    if not sys.platform.startswith("linux"):
        print("This command needs Linux (the Raspberry Pi). Only 'selftest' runs elsewhere.")
        return 2
    if args.command == "list":
        return cmd_list(args)
    if args.command == "dump":
        return cmd_dump(args)
    try:
        bridge = PiBridge(args)
    except OSError as e:
        print("Cannot open UDP port %d: %s" % (d.CONTROL_PORT, e))
        return 2
    try:
        bridge.run(args.seconds)
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
