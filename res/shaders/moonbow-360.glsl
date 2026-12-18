// Moonbow: a 360° (equirectangular) video seen from inside, at mpv's MAIN hook. The direction comes from
// dragging the picture (app/player/LiveState, zoom mode "360"); angles in radians, `fov` is the vertical one.

//!PARAM moonbow_yaw
//!TYPE DYNAMIC float
//!MINIMUM -6.3
//!MAXIMUM 6.3
0.0

//!PARAM moonbow_pitch
//!TYPE DYNAMIC float
//!MINIMUM -1.571
//!MAXIMUM 1.571
0.0

//!PARAM moonbow_fov
//!TYPE DYNAMIC float
//!MINIMUM 0.3
//!MAXIMUM 2.2
1.3

//!HOOK MAIN
//!BIND HOOKED
//!WIDTH OUTPUT.w
//!HEIGHT OUTPUT.h
//!DESC Moonbow 360 degree view

vec4 hook() {
    vec2 p = (HOOKED_pos * 2.0 - 1.0) * tan(moonbow_fov * 0.5);
    p.x *= target_size.x / target_size.y;
    // The ray through this pixel (x right, y down, z ahead), tilted by the pitch, turned by the yaw.
    vec3 d = normalize(vec3(p, 1.0));
    float cp = cos(moonbow_pitch), sp = sin(moonbow_pitch);
    d = vec3(d.x, d.y * cp - d.z * sp, d.y * sp + d.z * cp);
    float lon = atan(d.x, d.z) + moonbow_yaw;
    float lat = asin(clamp(d.y, -1.0, 1.0));
    // textureLod: the seam behind the viewer would otherwise pick a tiny mip level and show as a line.
    return HOOKED_mul * textureLod(HOOKED_raw, vec2(fract(lon / 6.28318531 + 0.5), lat / 3.14159265 + 0.5), 0.0);
}
