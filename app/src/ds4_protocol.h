// Vitox 0.3.1.0: DS4 bridge protocol v1 (docs/ds4-bridge-protocol.md in the Vitox repository). Wire format only:
// constants, CRC-32, little-endian field access, encode/decode. No sockets, no Vitox state.
#pragma once

#include <cstdint>
#include <cstring>

namespace vitox::ds4proto {

constexpr uint8_t kMagic[4] = { 'D', 'S', '4', 'B' };
constexpr uint8_t kVersion = 1;
constexpr uint16_t kControlPort = 47410; // bridges listen here
constexpr uint16_t kDataPort = 47411;    // Vitox listens here

enum Type : uint8_t { State = 1, Discover = 2, Announce = 3, Subscribe = 4, Unsubscribe = 5, Ping = 6, Pong = 7 };
enum Source : uint8_t { SrcOther = 0, SrcPi3b = 1, SrcPicoW = 2, SrcVitox = 3, SrcPcFake = 4 };
constexpr uint8_t kFlagHeartbeat = 1;

constexpr int kHeader = 20;
constexpr int size_of(uint8_t type) {
    switch (type) {
    case State: return 92;
    case Discover: return 28;
    case Announce: return 64;
    case Subscribe: return 32;
    case Unsubscribe: return 24;
    case Ping: return 32;
    case Pong: return 40;
    default: return 0;
    }
}

// buttons (protocol bit order, section 4.1.1)
enum Button : uint32_t {
    BtnCross = 1u << 0, BtnCircle = 1u << 1, BtnSquare = 1u << 2, BtnTriangle = 1u << 3, BtnL1 = 1u << 4, BtnR1 = 1u << 5,
    BtnL2 = 1u << 6, BtnR2 = 1u << 7, BtnShare = 1u << 8, BtnOptions = 1u << 9, BtnL3 = 1u << 10, BtnR3 = 1u << 11,
    BtnPS = 1u << 12, BtnTouch = 1u << 13, BtnUp = 1u << 14, BtnDown = 1u << 15, BtnLeft = 1u << 16, BtnRight = 1u << 17,
};

inline const char *source_name(uint8_t s) {
    switch (s) {
    case SrcPi3b: return "pi3b";
    case SrcPicoW: return "picow";
    case SrcVitox: return "vitox";
    case SrcPcFake: return "pc-fake";
    default: return "other";
    }
}

// CRC-32 (IEEE 802.3, reflected 0xEDB88320, init/xorout 0xFFFFFFFF) = zlib.crc32
inline uint32_t crc32(const uint8_t *p, size_t n) {
    static const auto table = [] {
        struct T {
            uint32_t v[256];
        } t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t.v[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i)
        c = table.v[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

// little-endian access (the Xbox is little-endian too, memcpy keeps it alignment-safe)
template <typename T> inline T rd(const uint8_t *p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}
template <typename T> inline void wr(uint8_t *p, T v) { std::memcpy(p, &v, sizeof(T)); }

struct Header {
    uint8_t type, source, flags;
    uint32_t seq;
    uint64_t time_us;
};

// a valid packet (magic, version, exact size for a known type, CRC) -> true + header
inline bool check(const uint8_t *p, int n, Header &h) {
    if (n < 24 || std::memcmp(p, kMagic, 4) != 0 || p[4] != kVersion)
        return false;
    const int want = size_of(p[5]);
    if (want == 0 || n != want)
        return false; // unknown types are ignored too
    if (crc32(p, n - 4) != rd<uint32_t>(p + n - 4))
        return false;
    h.type = p[5];
    h.source = p[6];
    h.flags = p[7];
    h.seq = rd<uint32_t>(p + 8);
    h.time_us = rd<uint64_t>(p + 12);
    return true;
}

// fills the header + CRC around a body already written at p + 20; returns the packet size
inline int finish(uint8_t *p, uint8_t type, uint32_t seq, uint64_t time_us) {
    const int n = size_of(type);
    std::memcpy(p, kMagic, 4);
    p[4] = kVersion;
    p[5] = type;
    p[6] = SrcVitox;
    p[7] = 0;
    wr<uint32_t>(p + 8, seq);
    wr<uint64_t>(p + 12, time_us);
    wr<uint32_t>(p + n - 4, crc32(p, n - 4));
    return n;
}

struct TouchPoint {
    uint8_t active, id;
    uint16_t x, y; // 0..1919, 0..942
};
struct StateBody {
    uint32_t buttons;
    float lx, ly, rx, ry, l2, r2;
    float gyro[3];  // deg/s
    float accel[3]; // g
    TouchPoint touch[2];
    uint8_t battery, power, conn, caps;
};
inline StateBody parse_state(const uint8_t *p) {
    StateBody s{};
    const uint8_t *b = p + kHeader;
    s.buttons = rd<uint32_t>(b + 0);
    s.lx = rd<float>(b + 4);
    s.ly = rd<float>(b + 8);
    s.rx = rd<float>(b + 12);
    s.ry = rd<float>(b + 16);
    s.l2 = rd<float>(b + 20);
    s.r2 = rd<float>(b + 24);
    for (int i = 0; i < 3; ++i) {
        s.gyro[i] = rd<float>(b + 28 + 4 * i);
        s.accel[i] = rd<float>(b + 40 + 4 * i);
    }
    for (int i = 0; i < 2; ++i) {
        const uint8_t *t = b + 52 + 6 * i;
        s.touch[i] = { t[0], t[1], rd<uint16_t>(t + 2), rd<uint16_t>(t + 4) };
    }
    s.battery = b[64];
    s.power = b[65];
    s.conn = b[66];
    s.caps = b[67];
    return s;
}

} // namespace vitox::ds4proto
