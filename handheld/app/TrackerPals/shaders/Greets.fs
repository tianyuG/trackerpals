/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Sine waves, raster splits, plasma bars and a twister side by side, with the greetings on a sine wave over all of them.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "wave", "TYPE": "audio" },
    { "NAME": "channels", "TYPE": "image" },
    { "NAME": "message", "TYPE": "image" },
    { "NAME": "height", "TYPE": "float", "DEFAULT": 0.21, "MIN": 0.05, "MAX": 0.4 },
    { "NAME": "speed", "TYPE": "float", "DEFAULT": 2.6, "MIN": 0.5, "MAX": 8.0 }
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

// The scroll text: p.x goes along it in letter heights, p.y goes down from 0 to 1.
// `message` is one long line, cut into rows 48 pixels high, that starts again at
// the end.
float letter(vec2 p) {
    if (p.y < 0.0 || p.y > 1.0) return 0.0;
    vec2 size = IMG_SIZE(message);
    float x = mod(p.x * 48.0, size.x * size.y / 48.0);
    float row = floor(x / size.x);
    return IMG_PIXEL(message, vec2(x - row * size.x, (row + clamp(p.y, 0.02, 0.98)) * 48.0)).r;
}

// One side of a twisted column, from edge `a` to edge `b`: u runs across it.
// Paints over `color` where the side faces us.
void side(float x, float y, float a, float b, float width, float which, float bass, inout vec3 color) {
    if (x < a || x >= b) return;
    float u = (x - a) / (b - a);
    float facing = (b - a) / (width * 1.4142);              // 1: straight at us
    float across = (x / width);                             // -1 to 1 over the whole column

    // Every side has its own pattern.
    float odd;
    if (which < 0.5) odd = mod(floor(u * 4.0) + floor(y * 16.0), 2.0);             // a checkerboard
    else if (which < 1.5) odd = step(0.5, fract(y * 10.0 + u));                    // slanted stripes
    else if (which < 2.5) odd = step(abs(u - 0.5) * 2.0, loud(0.003 + 0.02 * mod(floor(y * 24.0), 16.0))) * step(0.3, fract(y * 24.0));   // meters
    else odd = step(length(vec2(u - 0.5, (fract(y * 8.0) - 0.5) * 0.7)), 0.27);    // dots
    vec3 paint = rainbow(which * 0.25 + 0.12 * y + TIME * 0.06);
    vec3 face = mix(paint * 0.28, paint * 0.85 + 0.25, odd);

    // Polished metal: light from the left, a glint, and bright edges.
    float lit = 0.22 + 0.85 * facing * (0.75 - 0.35 * across);
    float glint = pow(max(0.0, 1.0 - abs(across + 0.35 - 0.25 * (u - 0.5))), 10.0) * facing;
    float edge = smoothstep(0.06, 0.0, min(u, 1.0 - u) * facing);
    color = face * lit + (0.55 + 0.5 * bass) * glint + edge * 0.35 * paint;
}

void column(float x, float y, float turn, float width, float bass, inout vec3 color) {
    float s = sin(turn) * width, c = cos(turn) * width;     // the four corners: s, c, -s, -c
    side(x, y, s, c, width, 0.0, bass, color);
    side(x, y, c, -s, width, 1.0, bass, color);
    side(x, y, -s, -c, width, 2.0, bass, color);
    side(x, y, -c, s, width, 3.0, bass, color);
}

// In each quarter, uv goes from 0 to 1 with y up.

// Top left: glowing sine waves, one for each part of the spectrum.
vec3 sine_waves(vec2 uv, float bass) {
    vec3 color = vec3(0.0, 0.01, 0.09) + vec3(0.05, 0.0, 0.10) * uv.y;
    for (int i = 0; i < 6; i++) {
        float n = float(i);
        float level = loud(0.005 + 0.02 * n * n * 0.4);
        float y = 0.5 + (0.10 + 0.26 * level) * sin(uv.x * (5.0 + n * 0.9) + TIME * (1.5 + 0.35 * n) + n) * cos(uv.x * 2.0 - TIME * 0.6 + n * 0.4);
        float d = abs(uv.y - y);
        color += rainbow(n * 0.13 + TIME * 0.05) * (0.007 + 0.010 * level) / (d + 0.008);
    }
    return color * 0.8;
}

// Top right: the background color changes many times along every line.
vec3 raster_splits(vec2 uv, float bass) {
    float lines = floor(uv.y * 64.0) / 64.0;                 // each color lasts a few lines
    float x = uv.x + 0.05 * sin(lines * 7.0 + TIME * 1.8);
    float split = floor(x * 9.0);
    float at = fract(x * 9.0);
    float count = max(1.0, IMG_SIZE(channels).x);
    float level = IMG_NORM_PIXEL(channels, vec2((mod(split + count, count) + 0.5) / count, 0.5)).r;
    float roll = lines * 1.4 + (mod(split, 2.0) * 2.0 - 1.0) * TIME * 0.35 + split * 0.11;
    float shine = 0.5 - 0.5 * cos(roll * TAU * 3.0);
    vec3 color = rainbow(floor(roll * 3.0) * 0.17 + split * 0.05) * shine * (0.55 + 0.7 * level);
    color += pow(shine, 8.0) * (0.15 + 0.5 * level);
    return color * (0.75 + 0.25 * smoothstep(0.0, 0.12, at) * smoothstep(1.0, 0.88, at));
}

// Bottom left: upright round bars with a plasma running through them.
vec3 plasma_bars(vec2 uv, float bass) {
    float x = uv.x + 0.03 * sin(uv.y * 6.0 + TIME * 1.4);
    float bar = floor(x * 14.0), at = fract(x * 14.0) * 2.0 - 1.0;
    float v = sin(bar * 0.55 + TIME * 1.3) + sin(uv.y * 7.0 - TIME * 1.9 + bar * 0.3)
            + sin((uv.y * 5.0 + bar * 0.35) * (1.0 + 0.3 * bass) + TIME * 0.8);
    float round_ = sqrt(max(0.0, 1.0 - at * at));
    vec3 color = rainbow(v * 0.18 + TIME * 0.07) * (0.15 + 0.85 * round_);
    return color + pow(max(0.0, 1.0 - abs(at + 0.35)), 6.0) * (0.35 + 0.5 * bass);
}

// Bottom right.
vec3 twister(vec2 uv, float aspect, float bass) {
    float roll = uv.y * 5.0 - TIME * 0.6;
    float bar = 1.0 - abs(fract(roll) - 0.5) * 2.0;
    vec3 color = rainbow(floor(roll) * 0.13 + 0.3) * bar * bar * 0.4;
    float x = (uv.x - 0.5) * aspect - 0.14 * sin(TIME * 0.8 + uv.y * 2.5);
    float width = 0.32 + 0.08 * bass;
    color *= 0.35 + 0.65 * smoothstep(width * 0.7, width * 1.5, abs(x - 0.05));
    column(x, uv.y, TIME * 1.2 + 3.0 * sin(TIME * 0.6) * (uv.y - 0.5) * 2.0 + 1.4 * sin(uv.y * 4.0 - TIME * 1.7), width, bass, color);
    return color;
}

void main() {
    vec2 uv = isf_FragNormCoord;
    float bass = loud(0.008);
    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    vec2 quarter = fract(uv * 2.0);
    vec3 color;
    if (uv.y >= 0.5) color = uv.x < 0.5 ? sine_waves(quarter, bass) : raster_splits(quarter, bass);
    else color = uv.x < 0.5 ? plasma_bars(quarter, bass) : twister(quarter, aspect, bass);

    // Metal bars between the four.
    float d = min(abs(uv.x - 0.5) * aspect, abs(uv.y - 0.5)) / 0.008;
    if (d < 1.0) color = mix(vec3(0.3, 0.35, 0.6), vec3(1.0), 1.0 - d) * (0.6 + 0.6 * bass);

    // The greetings.
    float middle = 0.52 + (0.20 + 0.06 * bass) * sin(uv.x * 4.6 + TIME * 1.9) + 0.03 * sin(uv.x * 10.0 - TIME * 1.6);
    float at = (middle - uv.y) / height + 0.5;               // 0 at the top of the letters, 1 at the bottom
    float across = (uv.x - 1.0) * aspect / height + TIME * speed;
    float shadow = max(letter(vec2(across - 0.05, at - 0.06)), letter(vec2(across - 0.025, at - 0.03)));
    float ink = letter(vec2(across, at));
    color *= 1.0 - 0.85 * smoothstep(0.2, 0.7, shadow);
    color *= 0.85;
    vec3 metal = at < 0.50 ? mix(vec3(0.20, 0.35, 1.0), vec3(1.0), smoothstep(0.15, 0.50, at))
                           : mix(vec3(0.85, 0.25, 0.05), vec3(1.0, 0.95, 0.35), smoothstep(0.50, 0.85, at));
    metal += 0.6 * pow(max(0.0, 1.0 - abs(fract(uv.x * 0.8 + uv.y * 0.3 - TIME * 0.35) - 0.5) * 10.0), 2.0);   // a glint runs over them
    color = mix(color, metal, smoothstep(0.35, 0.65, ink));
    gl_FragColor = vec4(amiga(color), 1.0);
}
