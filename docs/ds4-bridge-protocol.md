# DS4 bridge protocol (version 1)

A **bridge** reads a wireless DualShock 4 over Bluetooth and forwards its state to **Vitox** over UDP.
Two bridges use this protocol: a Raspberry Pi 3B (prototype, Ethernet) and a Raspberry Pi Pico W (final, Wi-Fi).
Vitox treats every bridge the same way. The only difference is the `source` byte, which is shown for information.

The reference implementation of both ends is `tools/ds4bridge/ds4bridge.py` (fake bridge + listener/checker).

## 1. Overview

```
DS4 --Bluetooth--> bridge (Pi 3B / Pico W)  <--UDP-->  Vitox (Xbox)
                   control port 47410                  data port 47411
```

1. Vitox broadcasts `DISCOVER` to port **47410**. Every bridge on the network answers with `ANNOUNCE`.
2. Vitox sends `SUBSCRIBE` to one bridge (picked from the list, or typed in as a manual IP).
   It repeats `SUBSCRIBE` every second as a lease renewal.
3. The bridge streams `STATE` packets to the subscriber's address and port until the lease runs out
   (3 s with no renewal) or Vitox sends `UNSUBSCRIBE`.
4. Vitox may send `PING` at any time. The bridge answers with `PONG`, which is used to measure latency.

A bridge has **one** subscriber at a time. A new `SUBSCRIBE` from another address replaces the old one.

## 2. General rules

* **Byte order:** little-endian for every field. Floats are IEEE-754 binary32.
* **Fixed size:** each message type has one exact size (table in section 4). A packet with the wrong size for its
  type, a bad magic, an unknown version or a bad CRC is **dropped silently**.
* **CRC:** the last 4 bytes of every packet are a CRC-32 (IEEE 802.3 polynomial, as in zlib's `crc32` / Ethernet,
  reflected, init `0xFFFFFFFF`, final XOR `0xFFFFFFFF`) over every byte before them.
* **Latest state wins:** no queueing anywhere. A receiver keeps only the newest `STATE`, by sequence number
  (see 5.3). A sender never buffers old reports.
* **Physical units:** a bridge does all calibration and scaling itself. No raw sensor counts go on the wire.
* **Reserved** fields are sent as 0 and ignored on receipt.

## 3. Common header (20 bytes)

| Offset | Type  | Field      | Meaning |
|-------:|-------|------------|---------|
| 0      | u8[4] | `magic`    | ASCII `"DS4B"` (bytes `44 53 34 42`) |
| 4      | u8    | `version`  | `1` |
| 5      | u8    | `type`     | message type (section 4) |
| 6      | u8    | `source`   | who sent it: `0` other, `1` pi3b, `2` picow, `3` vitox, `4` pc-fake (the test tool) |
| 7      | u8    | `flags`    | per type. `STATE`: bit 0 = heartbeat (no new controller report since the last packet) |
| 8      | u32   | `seq`      | sender's sequence number: +1 for every packet the sender sends of this type, wraps at 2^32 |
| 12     | u64   | `time_us`  | sender's monotonic clock in microseconds (any epoch; only differences matter). In `STATE`: the time the bridge **received the controller report** |

## 4. Message types

| `type` | Name          | Direction        | Size (bytes) |
|-------:|---------------|------------------|-------------:|
| 1      | `STATE`       | bridge -> Vitox  | 92 |
| 2      | `DISCOVER`    | Vitox -> broadcast | 28 |
| 3      | `ANNOUNCE`    | bridge -> Vitox  | 64 |
| 4      | `SUBSCRIBE`   | Vitox -> bridge  | 32 |
| 5      | `UNSUBSCRIBE` | Vitox -> bridge  | 24 |
| 6      | `PING`        | Vitox -> bridge  | 32 |
| 7      | `PONG`        | bridge -> Vitox  | 40 |

Every size includes the 20-byte header and the 4-byte CRC.

### 4.1 `STATE` (92 bytes)

| Offset | Type   | Field | Units / range |
|-------:|--------|-------|---------------|
| 20 | u32    | `buttons` | bitfield, section 4.1.1 |
| 24 | f32    | `lx` | left stick X, −1 (left) .. +1 (right) |
| 28 | f32    | `ly` | left stick Y, −1 (up) .. +1 (down) |
| 32 | f32    | `rx` | right stick X, −1 .. +1 |
| 36 | f32    | `ry` | right stick Y, −1 (up) .. +1 (down) |
| 40 | f32    | `l2` | left trigger, 0 (released) .. 1 (fully pressed) |
| 44 | f32    | `r2` | right trigger, 0 .. 1 |
| 48 | f32[3] | `gyro` | angular rate in **degrees per second** about X, Y, Z (section 4.1.2) |
| 60 | f32[3] | `accel` | acceleration in **g** (1 g = 9.80665 m/s²) along X, Y, Z, gravity included |
| 72 | touch  | `touch[0]` | 6 bytes, section 4.1.3 |
| 78 | touch  | `touch[1]` | 6 bytes |
| 84 | u8     | `battery` | 0..100 %, 255 = unknown |
| 85 | u8     | `power` | 0 unknown, 1 on battery, 2 charging, 3 fully charged (on cable) |
| 86 | u8     | `conn` | 0 no controller, 1 controller connected |
| 87 | u8     | `caps` | bit 0 = motion valid, bit 1 = touchpad valid |
| 88 | u32    | `crc` | |

Sticks are centred at 0 with the bridge's own small deadzone already applied (recommended: radial, 0.06 or less,
rescaled so the output still reaches ±1). Values outside the range are clamped by the receiver.

When `conn` = 0 every input field must be neutral (0, no buttons, no touch) and `caps` = 0.

#### 4.1.1 Buttons

| Bit | Button | Bit | Button |
|----:|--------|----:|--------|
| 0 | Cross    | 9  | Options |
| 1 | Circle   | 10 | L3 (left stick click) |
| 2 | Square   | 11 | R3 (right stick click) |
| 3 | Triangle | 12 | PS |
| 4 | L1       | 13 | Touchpad click |
| 5 | R1       | 14 | D-pad up |
| 6 | L2 (digital) | 15 | D-pad down |
| 7 | R2 (digital) | 16 | D-pad left |
| 8 | Share    | 17 | D-pad right |

Bits 18..31 are reserved (0). A diagonal on the D-pad sets two bits.

#### 4.1.2 Motion axes

The controller frame is the one SDL uses for game controllers held in front of you (so Vita3K's own gamepad-motion
code can use the values unchanged):

* **+X** points to the right of the controller.
* **+Y** points up, out of the face with the buttons (toward the ceiling when the controller lies flat, face up).
* **+Z** points toward the player: from the far edge (lightbar, shoulder buttons) toward the near edge.

`accel` measures the reaction to gravity plus movement: at rest, the axis pointing **up** reads **+1 g**.
Lying flat and face up, still: `accel` ≈ (0, +1, 0), `gyro` ≈ (0, 0, 0).

`gyro` follows the right-hand rule about each axis (counter-clockwise is positive when you look from the positive
end of the axis toward the origin). With the controller held normally:

| Movement | Axis | Sign |
|---|---|---|
| Pitch: tilt the far edge (lightbar) **up** | X | **+** |
| Yaw: turn the controller to the **left** (counter-clockwise seen from above) | Y | **+** |
| Roll: lift the **right** grip, lower the left | Z | **+** |

A bridge removes gyro bias (factory calibration on Linux, or a still-period average) before sending.

#### 4.1.3 Touch point (6 bytes)

| Offset | Type | Field | Meaning |
|-------:|------|-------|---------|
| 0 | u8  | `active` | 1 = finger down, 0 = no finger (then x, y, id are 0) |
| 1 | u8  | `id` | finger tracking id from the controller (0..127), stays the same while the finger stays down |
| 2 | u16 | `x` | 0 (left) .. 1919 (right), native DS4 touchpad units |
| 4 | u16 | `y` | 0 (top) .. 942 (bottom), native DS4 touchpad units |

### 4.2 `DISCOVER` (28 bytes)

Vitox -> UDP broadcast, port 47410. Send to `255.255.255.255` **and** the subnet's directed broadcast
(for example `192.168.1.255`), because some routers drop one of them.

| Offset | Type | Field | Meaning |
|-------:|------|-------|---------|
| 20 | u16 | `reply_port` | port the `ANNOUNCE` must go to (Vitox: 47411) |
| 22 | u16 | reserved | |
| 24 | u32 | `crc` | |

### 4.3 `ANNOUNCE` (64 bytes)

Bridge -> unicast to the `DISCOVER` sender's IP and `reply_port`. Sent once per `DISCOVER`.

| Offset | Type | Field | Meaning |
|-------:|------|-------|---------|
| 20 | u8[32] | `name` | UTF-8, NUL-padded, for example `"vitox-ds4-pi"`. Shown in the Vitox bridge list |
| 52 | u8  | `fw_major` | bridge software version |
| 53 | u8  | `fw_minor` | |
| 54 | u8  | `fw_patch` | |
| 55 | u8  | `conn` | as in `STATE` |
| 56 | u8  | `battery` | as in `STATE` |
| 57 | u8  | `subscribed` | 1 if the bridge currently has a subscriber (another console may be using it) |
| 58 | u16 | `control_port` | the bridge's control port (normally 47410) |
| 60 | u32 | `crc` | |

### 4.4 `SUBSCRIBE` (32 bytes)

Vitox -> bridge control port. Sent every **1 s** while Vitox wants the stream. The bridge keeps the subscriber for
**3 s** after the last `SUBSCRIBE`, then stops sending.

| Offset | Type | Field | Meaning |
|-------:|------|-------|---------|
| 20 | u16 | `data_port` | port the `STATE` / `PONG` packets go to (Vitox: 47411). The address is the packet's source address |
| 22 | u16 | `max_rate_hz` | highest `STATE` rate wanted; 0 = bridge default (500). A bridge never sends faster than 500 Hz |
| 24 | u8  | `lightbar_mode` | 0 = bridge shows its own status (section 6), 1 = show the colour below |
| 25 | u8  | `r` | lightbar colour when `lightbar_mode` = 1 |
| 26 | u8  | `g` | |
| 27 | u8  | `b` | |
| 28 | u32 | `crc` | |

Lightbar support is optional for a bridge. A bridge that cannot set it ignores these fields.

### 4.5 `UNSUBSCRIBE` (24 bytes)

Vitox -> bridge. Header + CRC only. The bridge stops streaming to that address at once (if it is the current
subscriber).

### 4.6 `PING` (32 bytes) and `PONG` (40 bytes)

`PING`, Vitox -> bridge control port:

| Offset | Type | Field | Meaning |
|-------:|------|-------|---------|
| 20 | u64 | `t0` | Vitox clock when sent (µs) |
| 28 | u32 | `crc` | |

`PONG`, bridge -> the `PING` sender's address, `data_port` of the current subscription (or the `PING`'s source
port if there is no subscription):

| Offset | Type | Field | Meaning |
|-------:|------|-------|---------|
| 20 | u64 | `t0` | copied from the `PING` |
| 28 | u64 | `t1` | bridge clock when the `PING` arrived (µs) |
| 36 | u32 | `crc` | |

The header `time_us` of a `PONG` is the bridge clock when it is sent (t2). With t3 = Vitox clock when the `PONG`
arrives:

* round trip = (t3 − t0) − (t2 − t1)
* clock offset (bridge − Vitox) ≈ ((t1 − t0) + (t2 − t3)) / 2
* end-to-end latency of a `STATE` ≈ Vitox receive time − (`STATE.time_us` − offset). This covers bridge processing and the network,
  not the Bluetooth hop (the controller's own timestamps are not trustworthy enough for that).

Vitox pings once per second and keeps the sample with the smallest round trip from the last 10 as the offset.

## 5. Timing

### 5.1 Bridge send rate

* Send a `STATE` for **every new controller report**, but never two within `1 / max_rate_hz` seconds
  (default 2 ms = 500 Hz). If reports arrive faster, send the newest one when the interval ends (latest state wins).
* **Keep-alive:** while a controller is connected, send at least every **100 ms**, even with no new report
  (repeat the last state, `flags` bit 0 set).
* **Heartbeat:** while no controller is connected, send a `STATE` with `conn` = 0 once per **second**.
* A wireless DS4 normally reports continuously (its motion sensors always change), so the keep-alive rarely fires.

### 5.2 Receiver failsafe

Vitox treats the DS4 as **neutral** (no buttons, centred sticks, no touch, motion at rest) when:

* no valid `STATE` has arrived for **200 ms**, or
* the newest `STATE` has `conn` = 0.

The 100 ms keep-alive in 5.1 keeps an idle but connected controller from tripping the 200 ms failsafe.

### 5.3 Sequence numbers

A receiver accepts a `STATE` only if `(int32)(seq − last_seq) > 0` (newer, with wrap-around). Older or duplicate
packets (reordering) are dropped. If the gap is larger than 2^16, or the bridge restarted (detected by `seq`
going backwards together with `time_us` going backwards), the receiver resynchronises to the new `seq`.

## 6. Lightbar status (bridges, optional)

When `lightbar_mode` = 0 a bridge may show its status on the DS4 lightbar:

| Colour | Meaning |
|---|---|
| dim blue | connected to the bridge, no subscriber (Vitox not listening) |
| green | streaming to Vitox, battery > 20 % |
| orange | streaming, battery 10..20 % |
| red, slow blink | battery < 10 % |

## 7. Compliance checks for bridges

`ds4bridge.py listen --check` runs the automatic checks (sizes, CRC, ranges, rate, keep-alive, sequence).
These manual checks pin down the axis and sign conventions; each must hold on a real controller
(`ds4bridge.py listen` shows the live values):

| # | Do this | Expect |
|--:|---|---|
| 1 | Lay the controller flat on a table, face up, still | accel ≈ (0.00, +1.00, 0.00) ± 0.05 g, each gyro axis within ± 1 °/s |
| 2 | Stand it on its far edge (lightbar down, near edge up) | accel Z ≈ **+1** |
| 3 | Stand it on its right grip edge (right side down) | accel X ≈ **−1** |
| 4 | Flat on the table, turn it to the left (counter-clockwise seen from above) | gyro Y **positive** while turning |
| 5 | Held normally, tilt the lightbar edge up | gyro X **positive** while tilting |
| 6 | Held normally, lift the right grip | gyro Z **positive** while rolling |
| 7 | Push the left stick fully up, then fully right | `ly` ≈ −1, then `lx` ≈ +1 |
| 8 | Touch the top-left corner of the touchpad, then the bottom-right corner | (≈0, ≈0), then (≈1919, ≈942) |
| 9 | Press each button once | exactly the bit in 4.1.1 is set |

## 8. Ports and network notes

* Bridge control port: **UDP 47410** (`DISCOVER`, `SUBSCRIBE`, `UNSUBSCRIBE`, `PING`).
* Vitox data port: **UDP 47411** (`ANNOUNCE`, `STATE`, `PONG`).
* The Xbox and the bridge must be on the same subnet. Discovery uses broadcast; routers with "client isolation"
  or "guest network" mode block it (and may also block the unicast stream). The manual IP setting skips discovery
  but still needs the two devices to reach each other.
* The Pico W only supports 2.4 GHz Wi-Fi (WPA2-Personal).

## 9. Versioning

`version` = 1 for everything in this document. A change that alters any size or meaning bumps the version.
Receivers drop packets with a version they do not know. New message types may be added within version 1;
receivers ignore unknown types.
