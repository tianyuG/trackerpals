/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Three twisting columns of polished metal in front of copper bars. The bass wrings them.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "twist", "TYPE": "float", "DEFAULT": 3.0, "MIN": 0.0, "MAX": 8.0 }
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

void main() {
    vec2 uv = isf_FragNormCoord;
    float bass = loud(0.008);
    float x = (uv.x - 0.5) * RENDERSIZE.x / RENDERSIZE.y;
    float y = uv.y;

    // Copper bars that swing behind.
    vec3 color = vec3(0.02, 0.0, 0.10) + vec3(0.10, 0.0, 0.16) * y;
    for (int i = 0; i < 7; i++) {
        float n = float(i);
        float d = abs(y - 0.5 - 0.44 * sin(TIME * 0.9 + n * 0.5)) / (0.030 + 0.03 * loud(0.006 + 0.03 * n));
        if (d < 1.0) color = rainbow(n * 0.10 + TIME * 0.04) * (1.0 - d * d) * 0.55;
    }

    // How far each height has turned: waves of twist run along the columns.
    float wring = twist * (sin(TIME * 0.6) * (y - 0.5) * 2.0 + 0.55 * sin(y * 4.0 - TIME * 1.7)) + bass * 1.2 * sin(y * 9.0 + TIME * 3.0);

    // Two thin ones further back, then the big one with its shadow.
    float sway = 0.07 * sin(TIME * 0.8 + y * 3.0);
    vec3 back = color;
    column(x + 0.47 + sway, y, -TIME * 1.6 - wring, 0.095, bass, back);
    column(x - 0.47 + sway, y, TIME * 1.6 + wring + 0.8, 0.095, bass, back);
    color = mix(color, back, 0.75);
    float middle = x - 0.10 * sin(TIME * 0.7 + y * 2.2);
    float width = 0.25 + 0.06 * bass + 0.03 * sin(y * 5.0 + TIME * 1.3);
    color *= 0.35 + 0.65 * smoothstep(width * 0.7, width * 1.5, abs(middle - 0.05));
    column(middle, y, TIME * 1.2 + wring, width, bass, color);
    gl_FragColor = vec4(amiga(color), 1.0);
}
