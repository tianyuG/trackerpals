/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Petals for each pitch range. Bass opens the heart, treble frills the edge.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Feedback"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "petals", "TYPE": "float", "DEFAULT": 8.0, "MIN": 3.0, "MAX": 24.0 },
    { "NAME": "trail", "TYPE": "float", "DEFAULT": 0.95, "MIN": 0.8, "MAX": 0.99 },
    { "NAME": "spin", "TYPE": "float", "DEFAULT": 0.15, "MIN": -1.0, "MAX": 1.0 }
  ],
  "PASSES": [
    { "TARGET": "trails", "PERSISTENT": true },
    { }
  ]
}*/

const float TAU = 6.2831853;

vec3 neon(float t) {
    return 0.5 + 0.5 * cos(TAU * (t + vec3(0.0, 0.33, 0.67)));
}

void main() {
    vec2 uv = isf_FragNormCoord;
    if (PASSINDEX == 1) {
        gl_FragColor = vec4(IMG_NORM_PIXEL(trails, uv).rgb, 1.0);
        return;
    }

    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    vec2 p = (uv - 0.5) * vec2(aspect, 1.0);
    float r = length(p);
    float a = atan(p.y, p.x) / TAU;
    float frames = clamp(TIMEDELTA * 60.0, 0.0, 4.0);

    vec2 at = (p * (1.0 - 0.012 * frames)) / vec2(aspect, 1.0) + 0.5;
    vec3 old = max(IMG_NORM_PIXEL(trails, at).rgb * pow(trail, frames) - 0.004, 0.0);

    // Four rings of petals, from bass in the middle to treble outside.
    vec3 light = vec3(0.0);
    for (int i = 0; i < 4; i++) {
        float n = float(i);
        float way = mod(n, 2.0) * 2.0 - 1.0;
        float turned = fract((a + way * spin * TIME * 0.12) * floor(petals + 0.5) + n * 0.5);
        float fold = abs(turned - 0.5) * 2.0;                 // 0 at a petal's tip, 1 between petals
        float pitch = 0.004 + 0.045 * n * n + 0.03 * fold * (n + 0.3);
        float level = IMG_NORM_PIXEL(spectrum, vec2(pitch, 0.5)).r;
        float tip = 0.05 + 0.075 * n + 0.22 * level * level;
        float edge = tip * (1.0 - 0.55 * fold * fold);
        float d = abs(r - edge);
        light += neon(0.05 * TIME + 0.21 * n + 0.15 * fold) * level * 0.011 / (d + 0.004);
    }
    gl_FragColor = vec4(min(max(old, light), 1.0), 1.0);
}
