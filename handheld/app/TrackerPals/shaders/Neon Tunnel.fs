/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Fly down a tunnel whose walls are the last two seconds of the music.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "lanes", "TYPE": "float", "DEFAULT": 24.0, "MIN": 4.0, "MAX": 64.0 }
  ],
  "PASSES": [
    { "TARGET": "history", "PERSISTENT": true, "WIDTH": "128", "HEIGHT": "128" },
    { }
  ]
}*/

// The first pass keeps the last 128 spectrums in a small picture, one per row
// and 60 a second, like a tape loop. The second pass wraps it round a tunnel.

const float TAU = 6.2831853;

vec3 neon(float t) {
    return 0.5 + 0.5 * cos(TAU * (t + vec3(0.0, 0.33, 0.67)));
}

void main() {
    vec2 uv = isf_FragNormCoord;
    float now = floor(mod(TIME * 60.0, 128.0));

    if (PASSINDEX == 0) {
        float age = mod(now - floor(uv.y * 128.0), 128.0);
        float level = IMG_NORM_PIXEL(spectrum, vec2(uv.x * uv.x * 0.5 + 0.003, 0.5)).r;
        vec4 old = IMG_NORM_PIXEL(history, uv);
        gl_FragColor = age <= TIMEDELTA * 60.0 + 1.0 ? vec4(level) : old;
        return;
    }

    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    vec2 p = (uv - 0.5) * vec2(aspect, 1.0);
    p += 0.07 * vec2(sin(TIME * 0.41), cos(TIME * 0.33));
    float r = length(p) + 0.0001;
    float depth = 0.16 / r;
    float a = atan(p.y, p.x) / TAU + 0.5 + 0.03 * TIME + 0.05 * sin(depth * 0.6 + TIME * 0.3);

    float lane = fract(a) * floor(lanes + 0.5);
    float across = abs(fract(lane) - 0.5) * 2.0;
    float pitch = abs(fract(a) - 0.5) * 2.0;             // bass and treble meet, so there is no seam
    float snapped = floor(pitch * 32.0) / 32.0 + 0.016;
    float rows = min(depth * 36.0, 126.0);
    float row = (mod(now - floor(rows), 128.0) + 0.5) / 128.0;
    float level = IMG_NORM_PIXEL(history, vec2(snapped, row)).r;

    float bar = smoothstep(0.95, 0.35, across);
    float line = 0.10 / (1.05 - across + 0.10);
    vec3 color = neon(snapped * 0.6 + depth * 0.05 - TIME * 0.04) * level * level * bar * 1.8;
    color += neon(TIME * 0.05 + 0.5) * line * 0.10;
    color *= smoothstep(0.02, 0.22, r) * exp(-depth * 0.18) * 1.5;

    // The light at the far end follows the bass.
    float bass = IMG_NORM_PIXEL(spectrum, vec2(0.008, 0.5)).r;
    color += neon(TIME * 0.07) * bass * bass * 0.012 / (r * r + 0.012);
    gl_FragColor = vec4(1.0 - exp(-color * 1.5), 1.0);
}
