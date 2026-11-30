// Vitox 0.3.0.11: the Konami-code easter egg (launcher: Up Up Down Down Left Right Left Right B A).
// When it is entered, every Vitox UI colour in the violet/purple/magenta band is moved to the orange band, keeping its
// saturation and lightness (so the UI looks the same, only orange). Other colours (white text, the green/red/blue/yellow
// face-button colours, status greens/ambers, game artwork) are untouched. The flag lives only in memory: it is never
// saved, so the next start of the app is violet again. Shaders get the same mapping (shaders/ui_theme.hlsli) through a
// 0/1 constant.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace vitox::theme {

inline std::atomic<bool> g_orange{ false };

inline bool orange() { return g_orange.load(std::memory_order_relaxed); }
inline void set_orange() { g_orange.store(true, std::memory_order_relaxed); }

namespace detail {
inline float hue_to_rgb(float p, float q, float t) {
    if (t < 0)
        t += 1;
    if (t > 1)
        t -= 1;
    if (t < 1.0f / 6)
        return p + (q - p) * 6 * t;
    if (t < 0.5f)
        return q;
    if (t < 2.0f / 3)
        return p + (q - p) * (2.0f / 3 - t) * 6;
    return p;
}
inline float smooth(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
} // namespace detail

// violet 225..345 deg -> orange 45..5 deg (270 violet -> 30 orange; bluer violets -> amber, magentas -> red-orange),
// faded in over 205..225 and out over 345..355 so nothing jumps at the band edges
inline void map(float &r, float &g, float &b) {
    const float mx = std::max({ r, g, b }), mn = std::min({ r, g, b }), d = mx - mn;
    if (d < 1e-4f)
        return;
    const float l = (mx + mn) * 0.5f;
    const float s = l > 0.5f ? d / (2 - mx - mn) : d / (mx + mn);
    float h = mx == r ? (g - b) / d + (g < b ? 6.0f : 0.0f) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
    h *= 60;
    const float w = detail::smooth(205, 225, h) * (1 - detail::smooth(345, 355, h));
    if (w <= 0)
        return;
    const float nh = (45 - (std::clamp(h, 225.0f, 345.0f) - 225) * (40.0f / 120.0f)) / 360.0f;
    const float q = l < 0.5f ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    const float nr = detail::hue_to_rgb(p, q, nh + 1.0f / 3), ng = detail::hue_to_rgb(p, q, nh), nb = detail::hue_to_rgb(p, q, nh - 1.0f / 3);
    r += (nr - r) * w;
    g += (ng - g) * w;
    b += (nb - b) * w;
}

// 0xRRGGBB, mapped only while the easter egg is on
inline uint32_t rgb(uint32_t c) {
    if (!orange())
        return c;
    float r = ((c >> 16) & 0xFF) / 255.0f, g = ((c >> 8) & 0xFF) / 255.0f, b = (c & 0xFF) / 255.0f;
    map(r, g, b);
    const auto q = [](float v) { return static_cast<uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    return (q(r) << 16) | (q(g) << 8) | q(b);
}

// shader constant: 1 = orange
inline float shader_flag() { return orange() ? 1.0f : 0.0f; }

} // namespace vitox::theme
