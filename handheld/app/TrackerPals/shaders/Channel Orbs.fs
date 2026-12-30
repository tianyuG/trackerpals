/*{
  "ISFVSN": "2",
  "DESCRIPTION": "One light for each channel of the tune. Higher notes sit further out.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Feedback"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "channels", "TYPE": "image" },
    { "NAME": "trail", "TYPE": "float", "DEFAULT": 0.968, "MIN": 0.8, "MAX": 0.99 }
  ],
  "PASSES": [
    { "TARGET": "trails", "PERSISTENT": true },
    { }
  ]
}*/

// `channels` is TrackerPals' own addition to ISF: a picture with one pixel for
// each channel of the tune. Red is how loud it is, and green is its last note,
// from 0 for the lowest to 1 for the highest.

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
    float frames = clamp(TIMEDELTA * 60.0, 0.0, 4.0);
    float bass = IMG_NORM_PIXEL(spectrum, vec2(0.008, 0.5)).r;

    float turn = 0.010 * frames;
    vec2 q = mat2(cos(turn), sin(turn), -sin(turn), cos(turn)) * p * (1.0 - 0.010 * frames);
    vec3 old = IMG_NORM_PIXEL(trails, q / vec2(aspect, 1.0) + 0.5).rgb;
    old = max(old * pow(trail, frames) - 0.004, 0.0);

    // Up to 16 lights; a tune with more channels shares them out.
    float count = IMG_SIZE(channels).x;
    float shown = min(count, 16.0);
    vec3 light = vec3(0.0);
    for (int i = 0; i < 16; i++) {
        float n = float(i);
        if (n >= shown) break;
        vec4 ch = IMG_NORM_PIXEL(channels, vec2((floor(n * count / shown) + 0.5) / count, 0.5));
        float angle = TAU * n / shown + TIME * 0.25;
        float reach = 0.08 + 0.42 * ch.g + 0.03 * bass;
        vec2 d = p - reach * vec2(cos(angle), sin(angle));
        vec3 color = neon(n / shown + TIME * 0.02);
        float away = length(d);
        light += color * ch.r * 0.0022 / (away * away + 0.0016);          // the light
        float halo = 0.03 + 0.10 * ch.r;                                   // a ring that grows with it
        light += color * ch.r * 0.0030 / (abs(away - halo) + 0.004);
        d = p + 0.55 * reach * vec2(cos(angle), sin(angle));               // a small echo opposite
        light += color.gbr * ch.r * 0.0005 / (dot(d, d) + 0.0008);
    }
    gl_FragColor = vec4(min(max(old, light), 1.0), 1.0);
}
