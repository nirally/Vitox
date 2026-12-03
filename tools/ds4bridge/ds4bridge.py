#!/usr/bin/env python3
"""DS4 bridge protocol v1 test tool (docs/ds4-bridge-protocol.md). Python 3.8+, standard library only.

  fake      act as a bridge: answer DISCOVER / SUBSCRIBE / PING and stream synthetic controller states
  listen    act as Vitox: discover bridges, subscribe to one, dump states, measure rate and latency, --check compliance
  selftest  run a fake bridge and a listener on this PC (loopback) and check every rule

Examples:
  python ds4bridge.py fake
  python ds4bridge.py listen                      (discover, pick the first bridge)
  python ds4bridge.py listen --bridge 192.168.1.50 --check --seconds 30
  python ds4bridge.py listen --csv pi.csv         (one CSV row per STATE, for comparing two bridges)
  python ds4bridge.py selftest
"""
import argparse
import csv
import math
import socket
import struct
import sys
import threading
import time
import zlib

MAGIC = b"DS4B"
VERSION = 1
CONTROL_PORT = 47410
DATA_PORT = 47411

T_STATE, T_DISCOVER, T_ANNOUNCE, T_SUBSCRIBE, T_UNSUBSCRIBE, T_PING, T_PONG = 1, 2, 3, 4, 5, 6, 7
TYPE_NAMES = {1: "STATE", 2: "DISCOVER", 3: "ANNOUNCE", 4: "SUBSCRIBE", 5: "UNSUBSCRIBE", 6: "PING", 7: "PONG"}
SIZES = {T_STATE: 92, T_DISCOVER: 28, T_ANNOUNCE: 64, T_SUBSCRIBE: 32, T_UNSUBSCRIBE: 24, T_PING: 32, T_PONG: 40}
SRC_OTHER, SRC_PI3B, SRC_PICOW, SRC_VITOX, SRC_PCFAKE = 0, 1, 2, 3, 4
SOURCE_NAMES = {0: "other", 1: "pi3b", 2: "picow", 3: "vitox", 4: "pc-fake"}
FLAG_HEARTBEAT = 1

BUTTONS = ["cross", "circle", "square", "triangle", "L1", "R1", "L2", "R2", "share", "options", "L3", "R3", "PS",
           "touch", "up", "down", "left", "right"]

HEADER = struct.Struct("<4sBBBBIQ")            # 20 bytes
STATE_BODY = struct.Struct("<I6f3f3f" "BBHH" "BBHH" "BBBB")  # 68 bytes
DISCOVER_BODY = struct.Struct("<HH")
ANNOUNCE_BODY = struct.Struct("<32sBBBBBBH")
SUBSCRIBE_BODY = struct.Struct("<HHBBBB")
PING_BODY = struct.Struct("<Q")
PONG_BODY = struct.Struct("<QQ")
assert HEADER.size == 20 and STATE_BODY.size == 68
assert 20 + ANNOUNCE_BODY.size + 4 == SIZES[T_ANNOUNCE] and 20 + SUBSCRIBE_BODY.size + 4 == SIZES[T_SUBSCRIBE]

_T0 = time.perf_counter_ns()


def now_us():
    return (time.perf_counter_ns() - _T0) // 1000


def pack(mtype, source, seq, t_us, body=b"", flags=0):
    data = HEADER.pack(MAGIC, VERSION, mtype, source, flags, seq & 0xFFFFFFFF, t_us & 0xFFFFFFFFFFFFFFFF) + body
    pkt = data + struct.pack("<I", zlib.crc32(data) & 0xFFFFFFFF)
    assert len(pkt) == SIZES[mtype], (mtype, len(pkt))
    return pkt


class BadPacket(Exception):
    pass


def unpack(pkt):
    """-> (header dict, body bytes). Raises BadPacket for anything the spec says to drop."""
    if len(pkt) < 24:
        raise BadPacket("short (%d bytes)" % len(pkt))
    magic, ver, mtype, source, flags, seq, t_us = HEADER.unpack_from(pkt)
    if magic != MAGIC:
        raise BadPacket("bad magic")
    if ver != VERSION:
        raise BadPacket("unknown version %d" % ver)
    if mtype in SIZES and len(pkt) != SIZES[mtype]:
        raise BadPacket("%s has %d bytes, spec says %d" % (TYPE_NAMES[mtype], len(pkt), SIZES[mtype]))
    (crc,) = struct.unpack_from("<I", pkt, len(pkt) - 4)
    if zlib.crc32(pkt[:-4]) & 0xFFFFFFFF != crc:
        raise BadPacket("bad CRC")
    return dict(type=mtype, source=source, flags=flags, seq=seq, t_us=t_us), pkt[20:-4]


def state_body(s):
    t = s["touch"]
    return STATE_BODY.pack(s["buttons"], s["lx"], s["ly"], s["rx"], s["ry"], s["l2"], s["r2"], *s["gyro"], *s["accel"],
                           t[0][0], t[0][1], t[0][2], t[0][3], t[1][0], t[1][1], t[1][2], t[1][3],
                           s["battery"], s["power"], s["conn"], s["caps"])


def parse_state(body):
    v = STATE_BODY.unpack(body)
    return dict(buttons=v[0], lx=v[1], ly=v[2], rx=v[3], ry=v[4], l2=v[5], r2=v[6], gyro=v[7:10], accel=v[10:13],
                touch=[v[13:17], v[17:21]], battery=v[21], power=v[22], conn=v[23], caps=v[24])


def neutral_state(conn=0):
    return dict(buttons=0, lx=0.0, ly=0.0, rx=0.0, ry=0.0, l2=0.0, r2=0.0, gyro=(0.0, 0.0, 0.0),
                accel=(0.0, 1.0 if conn else 0.0, 0.0), touch=[(0, 0, 0, 0), (0, 0, 0, 0)],
                battery=255, power=0, conn=conn, caps=3 if conn else 0)


def button_names(bits):
    return "+".join(n for i, n in enumerate(BUTTONS) if bits & (1 << i)) or "-"


def synthetic_state(t, pattern="full"):
    """A moving test pattern. full: sticks circle, triggers ramp, one button at a time, gyro/accel sway, one finger
    sweeps. safe: the same without buttons and with a small right-stick circle only, so it cannot drive menus."""
    s = neutral_state(conn=1)
    if pattern == "full":
        s["lx"], s["ly"] = math.cos(t), math.sin(t)
        s["rx"], s["ry"] = math.cos(-t * 0.5) * 0.5, math.sin(-t * 0.5) * 0.5
        s["buttons"] = 1 << (int(t) % len(BUTTONS))
    else:
        s["rx"], s["ry"] = math.cos(-t * 0.5) * 0.3, math.sin(-t * 0.5) * 0.3
    s["l2"] = (math.sin(t * 0.7) + 1) / 2
    s["r2"] = (math.cos(t * 0.7) + 1) / 2
    yaw = 45.0 * math.sin(t * 0.8)
    s["gyro"] = (10.0 * math.sin(t * 1.3), yaw, -5.0 * math.cos(t * 1.1))
    tilt = math.radians(20.0) * math.sin(t * 0.5)
    s["accel"] = (math.sin(tilt), math.cos(tilt), 0.0)
    phase = (t * 0.25) % 1.0
    if phase < 0.8:
        s["touch"][0] = (1, 7, int(phase / 0.8 * 1919), int(471 + 400 * math.sin(t)))
    s["battery"] = 80
    s["power"] = 1
    return s


# --------------------------------------------------------------------------------------------- fake bridge
class FakeBridge:
    def __init__(self, name="pc-fake-bridge", port=CONTROL_PORT, rate=250, source=SRC_PCFAKE, bind="0.0.0.0",
                 lightbar_log=True, quiet=False, pattern=synthetic_state, connected=True):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        self.sock.bind((bind, port))
        self.sock.setblocking(False)  # Windows rounds socket timeouts up to the 15.6 ms tick; time.sleep is precise
        self.name, self.rate, self.source, self.quiet = name, rate, source, quiet
        self.pattern, self.connected = pattern, connected
        self.sub = None          # (ip, port)
        self.sub_until = 0.0
        self.max_rate = 500
        self.seq = {T_STATE: 0, T_ANNOUNCE: 0, T_PONG: 0}
        self.stop = threading.Event()
        self.sent = 0
        self.battery = 80           # ANNOUNCE battery while a controller is connected (real bridges update it)
        self.lightbar = (0, 0, 0, 0)  # last SUBSCRIBE lightbar request: (mode, r, g, b)

    def log(self, *a):
        if not self.quiet:
            print("[fake]", *a, flush=True)

    def next_seq(self, t):
        self.seq[t] += 1
        return self.seq[t]

    def handle(self, pkt, addr):
        try:
            h, body = unpack(pkt)
        except BadPacket as e:
            self.log("dropped packet from %s: %s" % (addr[0], e))
            return
        if h["type"] == T_DISCOVER:
            reply_port, _ = DISCOVER_BODY.unpack(body)
            st = 1 if self.connected else 0
            b = ANNOUNCE_BODY.pack(self.name.encode()[:32], 1, 0, 0, st, self.battery if st else 255, 1 if self.sub else 0, CONTROL_PORT)
            self.sock.sendto(pack(T_ANNOUNCE, self.source, self.next_seq(T_ANNOUNCE), now_us(), b), (addr[0], reply_port))
            self.log("DISCOVER from %s -> ANNOUNCE to port %d" % (addr[0], reply_port))
        elif h["type"] == T_SUBSCRIBE:
            data_port, max_rate, lb_mode, r, g, b = SUBSCRIBE_BODY.unpack(body)
            new = (addr[0], data_port)
            if new != self.sub:
                self.log("SUBSCRIBE from %s, streaming to port %d (max %s Hz, lightbar %s)" % (
                    addr[0], data_port, max_rate or "default", "bridge" if lb_mode == 0 else "#%02X%02X%02X" % (r, g, b)))
            self.sub = new
            self.lightbar = (lb_mode, r, g, b)
            self.sub_until = time.monotonic() + 3.0
            self.max_rate = min(500, max_rate or 500)
        elif h["type"] == T_UNSUBSCRIBE:
            if self.sub and self.sub[0] == addr[0]:
                self.log("UNSUBSCRIBE from %s" % addr[0])
                self.sub = None
        elif h["type"] == T_PING:
            (t0,) = PING_BODY.unpack(body)
            t1 = now_us()
            dest = self.sub if self.sub and self.sub[0] == addr[0] else addr
            self.sock.sendto(pack(T_PONG, self.source, self.next_seq(T_PONG), now_us(), PONG_BODY.pack(t0, t1)), dest)

    def run(self, seconds=None):
        self.log("bridge '%s' on UDP %d, %d Hz pattern, source=%s. Ctrl+C to stop." % (
            self.name, self.sock.getsockname()[1], self.rate, SOURCE_NAMES[self.source]))
        t_start = time.monotonic()
        next_send = 0.0
        last_report = 0.0
        while not self.stop.is_set():
            now = time.monotonic()
            if seconds is not None and now - t_start >= seconds:
                break
            while True:
                try:
                    pkt, addr = self.sock.recvfrom(2048)
                except (socket.timeout, BlockingIOError):
                    break
                except ConnectionResetError:  # Windows: ICMP port unreachable from an earlier send
                    continue
                self.handle(pkt, addr)
            now = time.monotonic()
            if self.sub and now > self.sub_until:
                self.log("subscription from %s expired (no SUBSCRIBE for 3 s)" % self.sub[0])
                self.sub = None
            if not self.sub:
                time.sleep(0.005)
                continue
            rate = min(self.rate, self.max_rate)
            if self.connected:
                interval = 1.0 / rate if rate > 0 else 0.1
            else:
                interval = 1.0
            if now < next_send:
                time.sleep(min(next_send - now, 0.001))
                continue
            if now >= next_send:
                next_send = max(next_send + interval, now)  # keep the cadence, never burst
                t_us = now_us()
                if self.connected:
                    s = self.pattern(now - t_start)
                    flags = 0
                else:
                    s, flags = neutral_state(0), FLAG_HEARTBEAT
                try:
                    self.sock.sendto(pack(T_STATE, self.source, self.next_seq(T_STATE), t_us, state_body(s), flags), self.sub)
                    self.sent += 1
                except OSError:
                    pass
                if not self.quiet and now - last_report >= 5:
                    last_report = now
                    self.log("streaming to %s:%d, %d packets sent" % (self.sub[0], self.sub[1], self.sent))
        self.sock.close()


# --------------------------------------------------------------------------------------------- listener
def local_broadcasts():
    out = {"255.255.255.255"}
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ip = info[4][0]
            if not ip.startswith("127."):
                out.add(ip.rsplit(".", 1)[0] + ".255")  # assumes /24, the common home network
    except OSError:
        pass
    return sorted(out)


class Listener:
    def __init__(self, port=DATA_PORT, bind="0.0.0.0"):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        self.sock.bind((bind, port))
        self.port = port
        self.seq = 0

    def send(self, mtype, body, dest):
        self.seq += 1
        self.sock.sendto(pack(mtype, SRC_VITOX, self.seq, now_us(), body), dest)

    def discover(self, timeout=1.5, targets=None):
        targets = targets or local_broadcasts()
        for b in targets:
            try:
                self.send(T_DISCOVER, DISCOVER_BODY.pack(self.port, 0), (b, CONTROL_PORT))
            except OSError as e:
                print("  (could not send to %s: %s)" % (b, e))
        found = {}
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            self.sock.settimeout(max(0.01, end - time.monotonic()))
            try:
                pkt, addr = self.sock.recvfrom(2048)
            except (socket.timeout, ConnectionResetError):
                continue
            try:
                h, body = unpack(pkt)
            except BadPacket:
                continue
            if h["type"] != T_ANNOUNCE:
                continue
            name, fa, fb, fc, conn, batt, subscribed, cport = ANNOUNCE_BODY.unpack(body)
            found[addr[0]] = dict(ip=addr[0], name=name.rstrip(b"\0").decode("utf-8", "replace"), fw="%d.%d.%d" % (fa, fb, fc),
                                  conn=conn, battery=batt, subscribed=subscribed, control_port=cport,
                                  source=SOURCE_NAMES.get(h["source"], str(h["source"])))
        return list(found.values())


class Checker:
    """Automatic protocol checks on a received stream (section 7, first paragraph)."""

    def __init__(self):
        self.errors = {}
        self.count = 0
        self.last_seq = None
        self.last_rx = None
        self.max_gap = 0.0
        self.gaps_over_100ms = 0
        self.min_interval = 1e9
        self.intervals = []
        self.dropped_seq = 0
        self.reordered = 0
        self.conn_seen = set()

    def err(self, what):
        self.errors[what] = self.errors.get(what, 0) + 1

    def feed(self, h, s, rx):
        self.count += 1
        if self.last_seq is not None:
            d = (h["seq"] - self.last_seq) & 0xFFFFFFFF
            if d == 0 or d >= 0x80000000:
                self.reordered += 1
                return
            self.dropped_seq += d - 1
        self.last_seq = h["seq"]
        if self.last_rx is not None:
            gap = rx - self.last_rx
            self.max_gap = max(self.max_gap, gap)
            if gap > 0.100 and s["conn"]:
                self.gaps_over_100ms += 1
            self.min_interval = min(self.min_interval, gap)
            self.intervals.append(gap)
        self.last_rx = rx
        self.conn_seen.add(s["conn"])
        for k in ("lx", "ly", "rx", "ry"):
            if not -1.0001 <= s[k] <= 1.0001 or math.isnan(s[k]):
                self.err("%s out of -1..1" % k)
        for k in ("l2", "r2"):
            if not -0.0001 <= s[k] <= 1.0001 or math.isnan(s[k]):
                self.err("%s out of 0..1" % k)
        if s["buttons"] >> 18:
            self.err("reserved button bits set")
        for v in s["gyro"]:
            if math.isnan(v) or abs(v) > 2500:
                self.err("gyro beyond 2500 deg/s (raw counts sent?)")
        for v in s["accel"]:
            if math.isnan(v) or abs(v) > 8.5:
                self.err("accel beyond 8 g (raw counts or m/s^2 sent?)")
        for i, tp in enumerate(s["touch"]):
            active, tid, x, y = tp
            if active not in (0, 1):
                self.err("touch[%d].active not 0/1" % i)
            if active and (x > 1919 or y > 942 or tid > 127):
                self.err("touch[%d] out of 1920x943 / id 0..127" % i)
            if not active and (x or y or tid):
                self.err("touch[%d] inactive but x/y/id not 0" % i)
        if s["conn"] not in (0, 1):
            self.err("conn not 0/1")
        if s["conn"] == 0:
            if s["buttons"] or any(abs(s[k]) > 1e-6 for k in ("lx", "ly", "rx", "ry", "l2", "r2")) or s["touch"][0][0] or s["touch"][1][0] or s["caps"]:
                self.err("conn=0 but inputs not neutral / caps not 0")
        if not (0 <= s["battery"] <= 100 or s["battery"] == 255):
            self.err("battery not 0..100 or 255")
        if s["power"] > 3:
            self.err("power not 0..3")

    def report(self, seconds):
        lines = []
        rate = self.count / seconds if seconds > 0 else 0
        lines.append("packets %d in %.1f s = %.0f Hz | sequence gaps (lost) %d | reordered/duplicate %d" % (
            self.count, seconds, rate, self.dropped_seq, self.reordered))
        if self.intervals:
            iv = sorted(self.intervals)
            lines.append("interval ms: min %.2f  median %.2f  p99 %.2f  max %.2f" % (
                iv[0] * 1000, iv[len(iv) // 2] * 1000, iv[int(len(iv) * 0.99)] * 1000, iv[-1] * 1000))
        ok = True
        # receive timing on Windows can bunch packets; allow some slack on the rate cap
        if rate > 550:
            ok = False
            lines.append("FAIL rate above the 500 Hz cap")
        if 1 in self.conn_seen and self.gaps_over_100ms:
            ok = False
            lines.append("FAIL %d gap(s) over 100 ms while connected (keep-alive rule)" % self.gaps_over_100ms)
        for what, n in sorted(self.errors.items()):
            ok = False
            lines.append("FAIL %s (%d packet(s))" % (what, n))
        if self.count == 0:
            ok = False
            lines.append("FAIL no STATE packets received")
        lines.append("RESULT %s" % ("PASS" if ok else "FAIL"))
        return ok, lines


def fmt_state(h, s, latency_ms):
    t0, t1 = s["touch"]
    touch = " ".join("T%d(%d,%d)#%d" % (i, tp[2], tp[3], tp[1]) for i, tp in enumerate((t0, t1)) if tp[0]) or "-"
    lat = "%5.1fms" % latency_ms if latency_ms is not None else "  ?   "
    return ("#%-8d %-7s%s conn=%d bat=%3s L(%+.2f,%+.2f) R(%+.2f,%+.2f) L2 %.2f R2 %.2f | gyro(%+7.1f,%+7.1f,%+7.1f) "
            "accel(%+.2f,%+.2f,%+.2f) | %s | %s | lat %s" % (
                h["seq"], SOURCE_NAMES.get(h["source"], "?"), " HB" if h["flags"] & FLAG_HEARTBEAT else "   ", s["conn"],
                s["battery"] if s["battery"] != 255 else "?", s["lx"], s["ly"], s["rx"], s["ry"], s["l2"], s["r2"],
                *s["gyro"], *s["accel"], button_names(s["buttons"]), touch, lat))


def run_listen(args):
    try:
        lis = Listener(port=args.port)
    except OSError as e:
        print("Cannot open UDP port %d: %s\n(Is Vitox or another listener already running on this PC?)" % (args.port, e))
        return 2
    if args.bridge:
        target = (args.bridge, CONTROL_PORT)
        print("Using bridge %s (manual IP, no discovery)" % args.bridge)
    else:
        print("Discovering bridges (broadcast to %s, port %d)..." % (", ".join(local_broadcasts()), CONTROL_PORT))
        found = lis.discover()
        if not found:
            print("No bridge answered. Check: bridge powered and on the same network, Windows firewall allows Python "
                  "(see README), or use --bridge <ip>.")
            return 1
        for i, b in enumerate(found):
            print("  [%d] %-15s %-24s source=%-7s fw %s conn=%d battery=%s%s" % (
                i, b["ip"], b["name"], b["source"], b["fw"], b["conn"], b["battery"] if b["battery"] != 255 else "?",
                " (already has a subscriber)" if b["subscribed"] else ""))
        pick = found[min(args.pick, len(found) - 1)]
        target = (pick["ip"], pick["control_port"])
        print("Subscribing to %s (%s)" % (pick["ip"], pick["name"]))

    writer = None
    if args.csv:
        fcsv = open(args.csv, "w", newline="")
        writer = csv.writer(fcsv)
        writer.writerow(["rx_s", "seq", "source", "flags", "bridge_t_us", "latency_ms", "conn", "battery", "power", "caps", "buttons",
                         "lx", "ly", "rx", "ry", "l2", "r2", "gyro_x", "gyro_y", "gyro_z", "accel_x", "accel_y", "accel_z",
                         "t0_active", "t0_id", "t0_x", "t0_y", "t1_active", "t1_id", "t1_x", "t1_y"])
    checker = Checker()
    sub_body = SUBSCRIBE_BODY.pack(args.port, args.rate, 0, 0, 0, 0)
    t_start = time.monotonic()
    next_sub = 0.0
    next_ping = 0.0
    next_print = 0.0
    offset_samples = []  # (rtt_us, offset_us)
    offset = None
    last = None
    lat_hist = []
    lis.sock.settimeout(0.05)
    try:
        while True:
            now = time.monotonic()
            if args.seconds and now - t_start >= args.seconds:
                break
            if now >= next_sub:
                lis.send(T_SUBSCRIBE, sub_body, target)
                next_sub = now + 1.0
            if now >= next_ping:
                lis.send(T_PING, PING_BODY.pack(now_us()), target)
                next_ping = now + 1.0
            try:
                pkt, addr = lis.sock.recvfrom(2048)
            except (socket.timeout, ConnectionResetError):
                pkt = None
            rx_us = now_us()
            rx = time.monotonic()
            if pkt is not None:
                try:
                    h, body = unpack(pkt)
                except BadPacket as e:
                    checker.err("dropped: " + str(e))
                    continue
                if h["type"] == T_PONG:
                    t0, t1 = PONG_BODY.unpack(body)
                    t2, t3 = h["t_us"], rx_us
                    rtt = (t3 - t0) - (t2 - t1)
                    off = ((t1 - t0) + (t2 - t3)) / 2
                    offset_samples = (offset_samples + [(rtt, off)])[-10:]
                    offset = min(offset_samples)[1]
                elif h["type"] == T_STATE:
                    s = parse_state(body)
                    checker.feed(h, s, rx)
                    lat = (rx_us - (h["t_us"] - offset)) / 1000 if offset is not None else None
                    if lat is not None:
                        lat_hist.append(lat)
                    last = (h, s, lat)
                    if writer:
                        writer.writerow(["%.6f" % (rx - t_start), h["seq"], SOURCE_NAMES.get(h["source"], h["source"]), h["flags"], h["t_us"],
                                         "" if lat is None else "%.3f" % lat, s["conn"], s["battery"], s["power"], s["caps"], s["buttons"],
                                         *("%.4f" % s[k] for k in ("lx", "ly", "rx", "ry", "l2", "r2")),
                                         *("%.3f" % v for v in s["gyro"]), *("%.4f" % v for v in s["accel"]),
                                         *s["touch"][0], *s["touch"][1]])
            if not args.quiet and last and rx >= next_print:
                next_print = rx + (1.0 / args.print_hz)
                print(fmt_state(*last), flush=True)
            if last and rx - checker.last_rx > 0.2 and not args.quiet and rx >= next_print:
                next_print = rx + 1.0
                print("  ... no STATE for %.0f ms -> Vitox would treat the DS4 as NEUTRAL (failsafe)" % ((rx - checker.last_rx) * 1000))
    except KeyboardInterrupt:
        pass
    try:
        lis.send(T_UNSUBSCRIBE, b"", target)
    except OSError:
        pass
    elapsed = time.monotonic() - t_start
    if writer:
        fcsv.close()
        print("CSV written: %s" % args.csv)
    print("\n--- summary ---")
    ok, lines = checker.report(elapsed)
    if lat_hist:
        lh = sorted(lat_hist)
        print("latency bridge->PC (ms): median %.2f  p95 %.2f  max %.2f   (network + bridge processing, not Bluetooth)" % (
            lh[len(lh) // 2], lh[int(len(lh) * 0.95)], lh[-1]))
    if offset_samples:
        print("ping round trip (ms): best %.2f" % (min(offset_samples)[0] / 1000))
    if args.check:
        for ln in lines:
            print(ln)
        return 0 if ok else 1
    print(lines[0])
    return 0


def run_fake(args):
    try:
        fb = FakeBridge(name=args.name, port=args.port, rate=args.rate, source=SOURCE_NAMES_REV[args.source],
                        connected=not args.no_controller, pattern=lambda t: synthetic_state(t, args.pattern))
    except OSError as e:
        print("Cannot open UDP port %d: %s" % (args.port, e))
        return 2
    try:
        fb.run(args.seconds)
    except KeyboardInterrupt:
        pass
    return 0


SOURCE_NAMES_REV = {v: k for k, v in SOURCE_NAMES.items()}


def run_selftest(args):
    global CONTROL_PORT
    print("selftest: fake bridge on 127.0.0.1:%d, listener on 127.0.0.1:%d" % (CONTROL_PORT + 100, DATA_PORT + 100))
    ok = True
    # 1. encode/decode round trip + CRC rejection
    s = synthetic_state(1.234)
    pkt = pack(T_STATE, SRC_PCFAKE, 5, 123456, state_body(s))
    h, body = unpack(pkt)
    s2 = parse_state(body)
    if len(pkt) != 92 or h["seq"] != 5 or abs(s2["lx"] - s["lx"]) > 1e-6 or s2["touch"][0] != s["touch"][0]:
        ok = False
        print("FAIL round trip")
    bad = bytearray(pkt)
    bad[30] ^= 1
    try:
        unpack(bytes(bad))
        ok = False
        print("FAIL corrupted packet accepted")
    except BadPacket:
        pass
    for t, n in SIZES.items():
        body_len = n - 24
        try:
            unpack(pack(t, 0, 1, 1, b"\0" * body_len))
        except BadPacket as e:
            ok = False
            print("FAIL size table", t, e)
    print("  encode/decode/CRC/sizes:", "ok" if ok else "FAIL")
    # 2. live loopback: discovery, subscribe, stream, ping, check
    saved = CONTROL_PORT
    CONTROL_PORT = saved + 100
    fb = FakeBridge(port=CONTROL_PORT, rate=250, bind="127.0.0.1", quiet=True)
    th = threading.Thread(target=fb.run, args=(6.0,), daemon=True)
    th.start()
    time.sleep(0.2)
    lis = Listener(port=DATA_PORT + 100, bind="127.0.0.1")
    found = lis.discover(timeout=0.8, targets=["127.0.0.1"])
    if len(found) != 1 or found[0]["source"] != "pc-fake":
        ok = False
        print("FAIL discovery:", found)
    else:
        print("  discovery: ok (%s, source %s)" % (found[0]["name"], found[0]["source"]))
    lis.sock.close()

    class A:
        pass

    a = A()
    a.port, a.bridge, a.rate, a.seconds, a.csv, a.check, a.quiet, a.pick, a.print_hz = DATA_PORT + 100, "127.0.0.1", 0, 4.0, None, True, True, 0, 2
    rc = run_listen(a)
    CONTROL_PORT = saved
    fb.stop.set()
    th.join(2)
    if rc != 0:
        ok = False
    print("SELFTEST", "PASS" if ok else "FAIL")
    return 0 if ok else 1


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    f = sub.add_parser("fake", help="act as a bridge with a synthetic controller")
    f.add_argument("--name", default="pc-fake-bridge")
    f.add_argument("--rate", type=int, default=250, help="STATE packets per second (max 500)")
    f.add_argument("--port", type=int, default=CONTROL_PORT)
    f.add_argument("--source", default="pc-fake", choices=sorted(SOURCE_NAMES_REV))
    f.add_argument("--seconds", type=float, default=None)
    f.add_argument("--no-controller", action="store_true", help="pretend no DS4 is connected (conn=0 heartbeats)")
    f.add_argument("--pattern", choices=["safe", "full"], default="safe",
                   help="safe (default): touch, motion, triggers, a small right-stick circle, NO buttons (cannot drive "
                        "menus or start games); full: also every button in turn and full left-stick circles")
    l = sub.add_parser("listen", help="act as Vitox: discover, subscribe, dump")
    l.add_argument("--bridge", help="bridge IP (skip discovery)")
    l.add_argument("--pick", type=int, default=0, help="which discovered bridge to use (index)")
    l.add_argument("--port", type=int, default=DATA_PORT)
    l.add_argument("--rate", type=int, default=0, help="max_rate_hz to request (0 = bridge default)")
    l.add_argument("--seconds", type=float, default=None, help="stop after this long (default: Ctrl+C)")
    l.add_argument("--check", action="store_true", help="print PASS/FAIL protocol checks at the end")
    l.add_argument("--csv", help="write every STATE to this CSV file")
    l.add_argument("--quiet", action="store_true", help="no live lines, summary only")
    l.add_argument("--print-hz", type=float, default=10, help="live lines per second")
    sub.add_parser("selftest", help="loopback test of the tool itself")
    args = p.parse_args(argv)
    return {"fake": run_fake, "listen": run_listen, "selftest": run_selftest}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
