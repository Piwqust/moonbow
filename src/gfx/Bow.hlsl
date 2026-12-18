// The moonbow over the first-run window (app/dialogs/Onboarding.cpp): the site's shader (site/index.src.html) with
// the three bands of the logo, each with a light of its own. Compiled by hand into BowShader.inc (Windows SDK):
//   fxc /nologo /O3 /Qstrip_reflect /T vs_4_0 /E vs /Vn kBowVs /Fh vs.inc Bow.hlsl
//   fxc /nologo /O3 /Qstrip_reflect /T ps_4_0 /E ps /Vn kBowPs /Fh ps.inc Bow.hlsl
// and the two files put together: tools/dev/bow-shader.py does it.

cbuffer Frame : register(b0) {
    float2 Size;   // the whole window in pixels; only its upper half is drawn
    float Time;    // seconds
    float Paper;   // 1: a light background, where the bands are tinted into the paper
    float4 Light;  // 0..1 for the inner, middle and outer band
    float4 Base;   // the window's background
};

float4 vs(uint id : SV_VertexID) : SV_Position {
    return float4(id == 1 ? 3 : -1, id == 2 ? -3 : 1, 0, 1);
}

float Hash(float2 p) {
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float Noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(Hash(i), Hash(i + float2(1, 0)), f.x), lerp(Hash(i + float2(0, 1)), Hash(i + float2(1, 1)), f.x), f.y);
}

float Fbm(float2 p) {
    float v = 0, a = 0.5;
    [unroll] for (int i = 0; i < 4; i++) {
        v += a * Noise(p);
        p *= 2.03;
        a *= 0.5;
    }
    return v;
}

// Moonlight's pale spectrum: blue, green, gold, rose.
float3 Spectrum(float x) {
    float3 c = lerp(float3(0.55, 0.72, 1), float3(0.62, 0.95, 0.82), smoothstep(0, 0.45, x));
    c = lerp(c, float3(1, 0.9, 0.62), smoothstep(0.4, 0.75, x));
    c = lerp(c, float3(1, 0.66, 0.62), smoothstep(0.72, 1, x));
    return lerp(dot(c, 0.33).xxx, c, 0.6);
}

float3 Band(float2 d, float radius, float light, float k) {
    const float width = 0.027;
    float off = length(d) - radius, a = atan2(d.y, d.x);
    float fade = smoothstep(0.66, 0.97, sin(a));
    float3 c = 0;
    float q = abs(off) / width;
    [branch] if (q < 2.2 && fade > 0) {
        float x = saturate(off / width * 0.5 + 0.5);
        float streaks = Fbm(float2(a * 26 + k * 9 + Time * 0.05, off * 14 - Time * 0.1));
        float drift = 0.82 + 0.18 * sin(a * 7 - Time * 0.35 + k * 2);
        float gleam = frac(a * 0.34 - Time * 0.035 + k * 0.31) - 0.5;  // runs slowly along the band
        c = Spectrum(x * 0.5 + k * 0.25) * exp(-q * q * q * 1.5) * fade * drift *
            (0.5 + 0.62 * streaks + 0.22 * exp(-gleam * gleam / 0.0081)) * (0.07 + 0.92 * light);
    }
    float haze = off / 0.15;
    return c + float3(0.68, 0.8, 1) * exp(-haze * haze) * fade * 0.13 * light;
}

float4 ps(float4 pos : SV_Position) : SV_Target {
    float2 uv = float2(pos.x / Size.x, 1 - pos.y / Size.y);
    float2 p = float2((uv.x - 0.5) * Size.x / Size.y, uv.y);
    float2 d = p - float2(0, -0.17);
    float3 c = Band(d, 0.975, Light.x, 0) + Band(d, 1.052, Light.y, 1) + Band(d, 1.129, Light.z, 2);

    float star = frac(sin(dot(floor(pos.xy / 2), float2(12.9898, 78.233))) * 43758.5453);
    c += float3(0.85, 0.9, 1) * step(0.99955, star) * (0.45 + 0.55 * sin(Time * 1.1 + star * 9e4)) *
         smoothstep(0.5, 1, uv.y) * 0.6 * (1 - Paper);

    float grain = Hash(pos.xy + floor(Time * 14));
    float level = dot(c, 0.333);
    c = lerp(c, c * step(grain, level * 2.4) * 1.2, 0.3);
    c += (Hash(pos.xy * 0.7 + Time) - 0.5) * 0.016;
    c = (1 - exp(-c * 1.25)) * smoothstep(0.5, 0.8, uv.y) * 0.95;
    if (Paper > 0.5) {
        // Light cannot be added to paper: the band takes away what its colour lacks.
        float amount = saturate(dot(c, 0.333) * 1.5);
        float3 tint = c / max(max(c.r, max(c.g, c.b)), 0.001);
        return float4(Base.rgb * lerp(1, 0.35 + 0.6 * tint * tint, amount), 1);
    }
    return float4(Base.rgb + c, 1);
}
