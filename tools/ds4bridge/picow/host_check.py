"""Cross-checks the packets printed by host_test.exe against the reference implementation (ds4bridge.py).

Usage: host_test.exe | python host_check.py
"""
import os
import sys
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import ds4bridge as d  # noqa: E402

fails = 0


def check(name, cond):
    global fails
    print(("PASS " if cond else "FAIL ") + name)
    if not cond:
        fails += 1


pkts = {}
for line in sys.stdin:
    line = line.strip()
    if line.startswith("PKT "):
        _, name, h = line.split(" ", 2)
        pkts[name] = bytes.fromhex(h)
    elif line.startswith("FAIL") or line.startswith("ALL PASS") or line.startswith("PASS"):
        print("c: " + line)
        if line.startswith("FAIL"):
            fails += 1

h, body = d.unpack(pkts["state"])
check("py: state header", h["type"] == d.T_STATE and h["source"] == 2 and h["seq"] == 7 and h["t_us"] == 123456789)
s = d.parse_state(body)
check("py: state values", abs(s["lx"] - 1) < 0.01 and abs(s["ry"] + 1) < 0.01 and s["conn"] == 1 and s["caps"] == 3)
check("py: state buttons", s["buttons"] == (1 | 32 | 512 | 8192 | 16384 | 131072))
check("py: state gyro/accel", abs(s["gyro"][1] - 90) < 0.2 and abs(s["accel"][1] - 1) < 0.01)
check("py: state touch", s["touch"][0][0] == 1 and s["touch"][0][2] == 1919 and s["touch"][0][3] == 942)

h, body = d.unpack(pkts["heartbeat"])
s = d.parse_state(body)
check("py: heartbeat neutral", h["flags"] == 1 and s["conn"] == 0 and s["buttons"] == 0 and s["caps"] == 0
      and s["lx"] == 0 and s["battery"] == 255 and all(t[0] == 0 for t in s["touch"]))

h, body = d.unpack(pkts["announce"])
check("py: announce", h["type"] == d.T_ANNOUNCE and body[:15] == b"vitox-ds4-picow" and body[35] == 1 and body[36] == 55
      and int.from_bytes(body[38:40], "little") == d.CONTROL_PORT)

h, body = d.unpack(pkts["pong"])
check("py: pong", h["type"] == d.T_PONG and int.from_bytes(body[0:8], "little") == 1000
      and int.from_bytes(body[8:16], "little") == 2000 and h["t_us"] == 3000)

o = pkts["output"]
crc = zlib.crc32(b"\xa2" + o[:74]) & 0xFFFFFFFF
check("py: DS4 output report CRC (seed 0xA2)", len(o) == 78 and int.from_bytes(o[74:78], "little") == crc)
check("py: DS4 output report fields", o[0] == 0x11 and o[1] == 0xC4 and o[3] == 0x06 and o[8:11] == b"\x00\xff\x00")

print("ALL PASS" if not fails else "FAIL (%d)" % fails)
sys.exit(1 if fails else 0)
