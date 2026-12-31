/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Raster bars, one for each channel, bent by the sound wave. Stars behind.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "wave", "TYPE": "audio" },
    { "NAME": "channels", "TYPE": "image" },
    { "NAME": "bend", "TYPE": "float", "DEFAULT": 0.06, "MIN": 0.0, "MAX": 0.4 }
  ],
  "PASSES": [
    { "TARGET": "lines", "WIDTH": "1" },
    { }
  ]
}*/

const float TAU = 6.2831853;

vec3 rainbow(float t) {
    return 0.5 + 0.5 * cos(TAU * (t + vec3(0.0, 0.33, 0.67)));
}

// 16 steps of red, green and blue: all an Amiga had.
vec3 amiga(vec3 c) {
    return floor(clamp(c, 0.0, 1.0) * 15.0 + 0.5) / 15.0;
}

float loud(float x) {
    return IMG_NORM_PIXEL(spectrum, vec2(x, 0.5)).r;
}

float hash(float n) {
    return fract(sin(n * 91.345) * 47453.5453);
}

// The bars are the same all along a line, as the copper chip drew them, so the
// first pass works them out once per line, in a picture one pixel wide.
vec4 bars(float y) {
    float count = clamp(IMG_SIZE(channels).x, 1.0, 256.0);
    float shown = clamp(count, 8.0, 12.0);   // at least 8, at most 12
    vec4 best = vec4(0.0);
    float nearest = -2.0;
    for (int i = 0; i < 12; i++) {
        float n = float(i);
        if (n >= shown) break;
        float source = shown > count ? mod(n, count) : floor(n * count / shown);
        float level = IMG_NORM_PIXEL(channels, vec2((source + 0.5) / count, 0.5)).r;
        float phase = TIME * 1.3 + n * 0.42;
        float middle = 0.5 + 0.36 * sin(phase) + 0.05 * sin(TIME * 0.7 + n);
        float depth = cos(phase);
        float half_height = 0.034 + 0.030 * level + 0.008 * depth;
        float d = abs(y - middle) / half_height;
        if (d < 1.0 && depth > nearest) {
            nearest = depth;
            float shine = 1.0 - d * d;
            vec3 color = rainbow(n / shown + TIME * 0.03);
            color = color * shine * (0.55 + 0.45 * level) + pow(shine, 8.0) * (0.25 + 0.5 * level);
            best = vec4(color * (0.75 + 0.25 * depth), 1.0);
        }
    }
    return best;
}

void main() {
    vec2 uv = isf_FragNormCoord;
    if (PASSINDEX == 0) {
        gl_FragColor = bars(uv.y);
        return;
    }
    float bass = loud(0.008);

    // Stars in three layers.
    vec3 color = amiga(vec3(0.0, 0.0, 0.25) * (1.0 - uv.y));
    float line = floor(uv.y * 128.0);
    float speed = 0.04 + 0.05 * floor(hash(line) * 3.0);
    float x = fract(uv.x + TIME * speed + hash(line + 7.0));
    float star = step(abs(x - 0.5), 0.0022) * step(abs(fract(uv.y * 128.0) - 0.5), 0.3) * step(0.45, hash(line + 3.0));
    color += star * speed * 7.0;

    float push = 0.0;                         // the wave, smoothed
    for (int i = -3; i <= 3; i++) push += IMG_NORM_PIXEL(wave, vec2(0.1 + 0.25 * uv.x + 0.006 * float(i), 0.5)).r;
    push = push / 7.0 - 0.5;
    float y = uv.y + bend * push + 0.02 * bass * sin(uv.x * 5.0 + TIME * 2.0);
    vec4 bar = IMG_NORM_PIXEL(lines, vec2(0.5, clamp(y, 0.0, 1.0)));
    color = mix(color, bar.rgb, bar.a);
    gl_FragColor = vec4(amiga(color), 1.0);
}
