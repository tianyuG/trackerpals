/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Balls that shift the colors under them wherever they go, one for each channel.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "channels", "TYPE": "image" }
  ],
  "PASSES": [
    { "TARGET": "shades", "PERSISTENT": true },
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

// In `shades` red is a place in the palette, not a color: every bob adds to it,
// and past the end it starts again. Green is how fresh the spot is.
void main() {
    vec2 uv = isf_FragNormCoord;
    if (PASSINDEX == 1) {
        vec4 spot = IMG_NORM_PIXEL(shades, uv);
        float shade = spot.r;
        float bass = loud(0.008);
        vec3 color = rainbow(shade + TIME * 0.04) * spot.g;
        color *= 0.80 + 0.20 * cos(shade * TAU * 2.0) + 0.3 * bass;
        color += vec3(0.0, 0.0, 0.10) * uv.y;
        gl_FragColor = vec4(amiga(color), 1.0);
        return;
    }

    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    vec2 p = (uv - 0.5) * vec2(aspect, 1.0);
    float frames = clamp(TIMEDELTA * 60.0, 0.0, 4.0);
    vec4 spot = IMG_NORM_PIXEL(shades, uv);

    // Fade one step of the 8 bits every other frame, so old trails go. TIMEDELTA
    // is 0 while there is no music.
    float fresh = spot.g;
    if (TIMEDELTA > 0.0 && mod(float(FRAMEINDEX), 2.0) < 0.5) fresh = max(0.0, fresh - 1.0 / 255.0);

    float count = max(1.0, IMG_SIZE(channels).x);
    float shown = clamp(count, 4.0, 10.0);
    float add = 0.0;
    for (int i = 0; i < 10; i++) {
        float n = float(i);
        if (n >= shown) break;
        float source = shown > count ? mod(n, count) : floor(n * count / shown);
        float level = IMG_NORM_PIXEL(channels, vec2((source + 0.5) / count, 0.5)).r;
        float t = TIME * 0.8 + n * 0.45;
        vec2 bob = vec2(0.56 * sin(t * 1.10) * cos(t * 0.31), 0.40 * sin(t * 1.47 + 0.8));
        vec2 d = (p - bob) / (0.085 + 0.065 * level);
        add += max(0.0, 1.0 - dot(d, d)) * (0.008 + 0.022 * level);
    }
    fresh = max(fresh, min(1.0, add * 60.0));
    gl_FragColor = vec4(fract(spot.r + add * frames), fresh, 0.0, 1.0);
}
