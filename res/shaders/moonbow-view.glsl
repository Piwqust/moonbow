// Moonbow: the colorist's views over the picture (app/player/Colorist.h): false colour, zebras,
// clipping and single channels. Runs on the GPU inside mpv's renderer at MAIN, where the picture is
// R'G'B' in the video's own transfer with the picture settings applied: the signal a scope reads.
// Moonbow writes one copy per view into <data>\cache\shaders, with MOONBOW_VIEW set; the
// thresholds come from --glsl-shader-opts (Settings > Colorist).

//!PARAM moonbow_zebra_hi
//!TYPE DYNAMIC float
//!MINIMUM 0.0
//!MAXIMUM 1.1
0.95

//!PARAM moonbow_zebra_lo
//!TYPE DYNAMIC float
//!MINIMUM 0.0
//!MAXIMUM 1.1
0.0

//!PARAM moonbow_clip_hi
//!TYPE DYNAMIC float
//!MINIMUM 0.0
//!MAXIMUM 1.1
0.99

//!PARAM moonbow_clip_lo
//!TYPE DYNAMIC float
//!MINIMUM 0.0
//!MAXIMUM 1.1
0.01

//!PARAM moonbow_fc_scheme
//!TYPE DYNAMIC int
//!MINIMUM 0
//!MAXIMUM 1
0

//!PARAM moonbow_kr
//!TYPE DYNAMIC float
//!MINIMUM 0.0
//!MAXIMUM 1.0
0.2126

//!PARAM moonbow_kb
//!TYPE DYNAMIC float
//!MINIMUM 0.0
//!MAXIMUM 1.0
0.0722

//!PARAM moonbow_out
//!TYPE DYNAMIC float
//!MINIMUM 0.0
//!MAXIMUM 1.0
1.0

//!HOOK MAIN
//!BIND HOOKED
//!DESC Moonbow colorist view

// 1 false colour, 2 zebras, 3 clipping, 4 luma, 5 red, 6 green, 7 blue
#define MOONBOW_VIEW 0

float moonbow_luma(vec3 c) {
    return dot(c, vec3(moonbow_kr, 1.0 - moonbow_kr - moonbow_kb, moonbow_kb));
}

// Exposure bands as on cinema cameras: purple and blue at the black end, green on middle grey
// (18 % grey reads 38-42 %), pink one stop above it (light skin), yellow and red at the top.
// Everything else is the picture's own luma in grey.
vec3 moonbow_exposure(float y) {
    if (y < 0.025) return vec3(0.55, 0.0, 0.80);
    if (y < 0.040) return vec3(0.00, 0.30, 1.00);
    if (y >= 0.38 && y < 0.42) return vec3(0.10, 0.80, 0.25);
    if (y >= 0.52 && y < 0.56) return vec3(1.00, 0.50, 0.72);
    if (y >= 0.99) return vec3(1.00, 0.00, 0.00);
    if (y >= 0.97) return vec3(1.00, 0.92, 0.00);
    return vec3(y * 0.8);
}

// Every 10 % a colour of its own, from violet in the blacks through grey at the middle to red at
// the top and white where the signal clips.
vec3 moonbow_spectrum(float y) {
    if (y >= 0.995) return vec3(1.00, 1.00, 1.00);
    if (y >= 0.95) return vec3(1.00, 0.08, 0.00);
    if (y >= 0.85) return vec3(1.00, 0.42, 0.00);
    if (y >= 0.75) return vec3(1.00, 0.72, 0.00);
    if (y >= 0.65) return vec3(0.86, 0.86, 0.20);
    if (y >= 0.55) return vec3(0.95, 0.60, 0.72);
    if (y >= 0.45) return vec3(0.55, 0.55, 0.55);
    if (y >= 0.35) return vec3(0.05, 0.62, 0.30);
    if (y >= 0.25) return vec3(0.00, 0.62, 0.90);
    if (y >= 0.15) return vec3(0.00, 0.30, 1.00);
    if (y >= 0.05) return vec3(0.30, 0.10, 0.80);
    return vec3(0.38, 0.00, 0.50);
}

vec4 hook() {
    vec4 color = HOOKED_tex(HOOKED_pos);
    vec3 c = color.rgb;
    float y = moonbow_luma(c);
    vec3 o = c;
#if MOONBOW_VIEW == 1
    o = (moonbow_fc_scheme == 1 ? moonbow_spectrum(y) : moonbow_exposure(y)) * moonbow_out;
#elif MOONBOW_VIEW == 2
    // Diagonal stripes in screen pixels that crawl along, so they never pass for the picture.
    vec2 p = HOOKED_pos * target_size;
    float crawl = float(frame) * 0.5;
    if (y >= moonbow_zebra_hi) {
        if (mod(p.x + p.y + crawl, 12.0) < 6.0) o = vec3(0.04);
    } else if (moonbow_zebra_lo > 0.0 && abs(y - moonbow_zebra_lo) <= 0.05) {
        if (mod(p.x - p.y + crawl, 12.0) < 5.0) o = vec3(0.85) * moonbow_out;
    }
#elif MOONBOW_VIEW == 3
    // Channels at full scale in their own colour (white: all three), shadows crushed to black in
    // blue, the rest a dim grey picture to find them in.
    vec3 over = step(vec3(moonbow_clip_hi), c);
    vec3 under = step(c, vec3(moonbow_clip_lo));
    if (over.r + over.g + over.b > 0.0) o = over * moonbow_out;
    else if (under.r + under.g + under.b > 2.5) o = vec3(0.10, 0.40, 1.00) * moonbow_out;
    else if (under.r + under.g + under.b > 0.5) o = vec3(0.02, 0.14, 0.45) * moonbow_out;
    else o = vec3(0.12 + y * 0.45) * moonbow_out;
#elif MOONBOW_VIEW == 4
    o = vec3(y);
#elif MOONBOW_VIEW == 5
    o = vec3(c.r);
#elif MOONBOW_VIEW == 6
    o = vec3(c.g);
#elif MOONBOW_VIEW == 7
    o = vec3(c.b);
#endif
    return vec4(o, color.a);
}
