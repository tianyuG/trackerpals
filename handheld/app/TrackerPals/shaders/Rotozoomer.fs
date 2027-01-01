/*{
  "ISFVSN": "2",
  "DESCRIPTION": "A checkerboard that turns and zooms, with shade bobs over it.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "channels", "TYPE": "image" },
    { "NAME": "squares", "TYPE": "float", "DEFAULT": 5.0, "MIN": 2.0, "MAX": 12.0 }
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

void main() {
    float bass = loud(0.008);
    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    vec2 p = (isf_FragNormCoord - 0.5) * vec2(aspect, 1.0);

    float turn = TIME * 0.35 + 1.2 * sin(TIME * 0.23);
    float zoom = (1.3 + 0.9 * sin(TIME * 0.41)) * (1.0 - 0.25 * bass);
    vec2 q = mat2(cos(turn), sin(turn), -sin(turn), cos(turn)) * p * zoom;
    q += vec2(sin(TIME * 0.31), cos(TIME * 0.27)) * 1.5;
    q *= squares;

    vec2 cell = floor(q), at = fract(q) - 0.5;
    float soft = squares * zoom / RENDERSIZE.y * 1.5;       // about a pixel, for smooth edges
    vec2 edge = smoothstep(0.0, soft, 0.5 - abs(at));
    float odd = mod(cell.x + cell.y, 2.0);
    float mixed = mix(0.5, odd, min(edge.x, edge.y));
    float ring = 0.75 + 0.25 * cos(length(at) * 14.0 - TIME * 4.0);   // a pattern inside each square

    vec3 light = rainbow(TIME * 0.05 + 0.03 * (cell.x + cell.y)) * ring;
    vec3 dark = rainbow(TIME * 0.05 + 0.5) * 0.18;
    vec3 color = mix(dark, light, mixed);

    // Bobs that brighten what is under them, one for each of six channels.
    float count = max(1.0, IMG_SIZE(channels).x);
    float glow = 0.0;
    for (int i = 0; i < 6; i++) {
        float n = float(i);
        float level = IMG_NORM_PIXEL(channels, vec2((mod(n, count) + 0.5) / count, 0.5)).r;
        vec2 bob = vec2(0.52 * sin(TIME * 0.9 + n * 0.55), 0.36 * sin(TIME * 1.3 + n * 0.7));
        vec2 d = (p - bob) * 7.0;
        glow += max(0.0, 1.0 - dot(d, d)) * (0.25 + 0.9 * level);
    }
    color = color * (0.7 + glow) + 0.25 * glow * glow * rainbow(TIME * 0.05 + 0.2);
    gl_FragColor = vec4(amiga(color), 1.0);
}
