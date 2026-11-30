// Vitox 0.3.0.11: the Konami-code orange theme, the same mapping as src/ui_theme.h (keep the two in step).
// violet 225..345 deg -> orange 45..5 deg with saturation and lightness kept; faded in over 205..225 and out over 345..355.
float vitox_hue2rgb(float p, float q, float t) {
    t = frac(t);
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 0.5) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

float3 vitox_theme(float3 c, float on) {
    if (on < 0.5)
        return c;
    const float mx = max(c.r, max(c.g, c.b)), mn = min(c.r, min(c.g, c.b)), d = mx - mn;
    if (d < 1e-4)
        return c;
    const float l = (mx + mn) * 0.5;
    const float s = l > 0.5 ? d / max(2.0 - mx - mn, 1e-4) : d / (mx + mn);
    float h = mx == c.r ? (c.g - c.b) / d + (c.g < c.b ? 6.0 : 0.0) : mx == c.g ? (c.b - c.r) / d + 2.0 : (c.r - c.g) / d + 4.0;
    h *= 60.0;
    const float w = smoothstep(205.0, 225.0, h) * (1.0 - smoothstep(345.0, 355.0, h));
    const float nh = (45.0 - (clamp(h, 225.0, 345.0) - 225.0) * (40.0 / 120.0)) / 360.0;
    const float q = l < 0.5 ? l * (1.0 + s) : l + s - l * s, p = 2.0 * l - q;
    const float3 o = float3(vitox_hue2rgb(p, q, nh + 1.0 / 3.0), vitox_hue2rgb(p, q, nh), vitox_hue2rgb(p, q, nh - 1.0 / 3.0));
    return lerp(c, o, w);
}
