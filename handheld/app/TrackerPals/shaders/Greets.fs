/*{
  "ISFVSN": "2",
  "DESCRIPTION": "A sine wave, raster splits, plasma bars and a twister side by side, with the greetings on another sine wave over all of them.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "message", "TYPE": "image" },
    { "NAME": "message_colored", "TYPE": "bool" },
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
// the end. Alpha is the ink; the colors are multiplied by it already.
vec4 letter(vec2 p) {
    if (p.y < 0.0 || p.y > 1.0) return vec4(0.0);
    vec2 size = IMG_SIZE(message);
    float x = mod(p.x * 48.0, size.x * size.y / 48.0);
    float row = floor(x / size.x);
    return IMG_PIXEL(message, vec2(x - row * size.x, (row + clamp(p.y, 0.02, 0.98)) * 48.0));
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

// Colors that go from dark to light and back, with a white line at the top, and
// change between two hues every time.
vec3 ramp(float t, float hue, float other) {
    float light = 1.0 - abs(fract(t) * 2.0 - 1.0);
    vec3 paint = rainbow(mix(hue, other, mod(floor(t), 2.0)) + 0.03 * sin(TIME * 0.2));
    vec3 color = mix(paint * 0.32, paint * 0.55 + 0.38, light);
    return mix(color, vec3(0.93), smoothstep(0.86, 0.92, light));
}

// Every other line of the old screen is a little darker.
float scanline(float y) {
    return 0.90 + 0.10 * step(0.5, fract(y * 48.0));
}

// Top left: one dark sine wave on red that turns around, and stretches and
// squeezes both ways. The bass swells it.
vec3 sine_wave(vec2 uv, float aspect, float bass) {
    vec2 p = (uv - 0.5) * vec2(aspect, 1.0);
    float a = TIME * 0.35 + 0.5 * sin(TIME * 0.6);
    p = mat2(cos(a), sin(a), -sin(a), cos(a)) * p;
    float tight = 8.5 + 4.5 * sin(TIME * 0.83);
    float wide = 0.29 + 0.12 * sin(TIME * 0.61 + 1.0);
    float turn = p.y * tight + TIME * 1.8;
    float x = p.x - wide * sin(turn);
    float steep = wide * tight * cos(turn);
    float away = abs(x) / sqrt(1.0 + steep * steep);          // to the nearest point of the wave, about
    vec3 red = vec3(0.80, 0.05, 0.07) * (0.85 + 0.35 * bass);
    float half_ = 0.050 + 0.045 * bass;
    return mix(vec3(0.07, 0.01, 0.03), red, smoothstep(half_ - 0.006, half_ + 0.006, away));
}

// Top right: the color changes four times along every line. Every column has its
// own speed; two go up and two go down.
vec3 raster_splits(vec2 uv, float bass) {
    float split = min(3.0, floor(uv.x * 4.0));
    float y = floor(uv.y * 96.0) / 96.0;
    float speed_ = split < 0.5 ? 0.50 : split < 1.5 ? -0.32 : split < 2.5 ? 0.22 : -0.68;
    float roll = y * 1.45 + 60.0 + TIME * speed_ + split * 0.62;
    return ramp(roll, 0.77, 0.91) * scanline(uv.y) * (0.82 + 0.35 * bass);
}

// Bottom left: a plasma that only knows up and down.
vec3 plasma_bars(vec2 uv, float bass) {
    float y = floor(uv.y * 96.0) / 96.0;
    float v = 1.1 * sin(y * 5.0 + TIME * 0.9) + 0.8 * sin(y * 9.0 - TIME * 1.3) + 0.45 * sin(y * 17.0 + TIME * 0.7);
    return ramp(v + 8.0 + TIME * 0.15, 0.37, 0.17) * scanline(uv.y) * (0.82 + 0.35 * bass);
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
    if (uv.y >= 0.5) color = uv.x < 0.5 ? sine_wave(quarter, aspect, bass) : raster_splits(quarter, bass);
    else color = uv.x < 0.5 ? plasma_bars(quarter, bass) : twister(quarter, aspect, bass);

    // Metal bars between the four.
    float d = min(abs(uv.x - 0.5) * aspect, abs(uv.y - 0.5)) / 0.008;
    if (d < 1.0) color = mix(vec3(0.3, 0.35, 0.6), vec3(1.0), 1.0 - d) * (0.6 + 0.6 * bass);

    // The greetings ride along a wave that stays where it is.
    float middle = 0.52 + 0.20 * sin(uv.x * 6.2832);
    float at = (middle - uv.y) / height + 0.5;               // 0 at the top of the letters, 1 at the bottom
    float across = (uv.x - 1.0) * aspect / height + TIME * speed;
    float shadow = max(letter(vec2(across - 0.05, at - 0.06)).a, letter(vec2(across - 0.025, at - 0.03)).a);
    vec4 ink = letter(vec2(across, at));
    color *= 1.0 - 0.85 * smoothstep(0.2, 0.7, shadow);
    color *= 0.85;
    vec3 metal = at < 0.50 ? mix(vec3(0.20, 0.35, 1.0), vec3(1.0), smoothstep(0.15, 0.50, at))
                           : mix(vec3(0.85, 0.25, 0.05), vec3(1.0, 0.95, 0.35), smoothstep(0.50, 0.85, at));
    metal += 0.6 * pow(max(0.0, 1.0 - abs(fract(uv.x * 0.8 + uv.y * 0.3 - TIME * 0.35) - 0.5) * 10.0), 2.0);   // a glint runs over them
    color = message_colored ? amiga(color) * (1.0 - ink.a) + ink.rgb
                            : mix(amiga(color), amiga(metal), smoothstep(0.12, 0.88, ink.a));   // soft edges move smoothly
    gl_FragColor = vec4(color, 1.0);
}
