/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Plasma, rotozoomer, tunnel and twister take turns above a scroller.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "channels", "TYPE": "image" },
    { "NAME": "message", "TYPE": "image" },
    { "NAME": "seconds", "TYPE": "float", "DEFAULT": 14.0, "MIN": 4.0, "MAX": 60.0 },
    { "NAME": "speed_letters", "TYPE": "float", "DEFAULT": 6.0, "MIN": 1.0, "MAX": 15.0 }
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

// The scroll text: p.x counts letters from the start, p.y goes down from 0 to 1.
// `message` has 64 letters in each row of 48 pixels, and starts again at the end.
float letter(vec2 p) {
    if (p.y < 0.0 || p.y > 1.0) return 0.0;
    vec2 size = IMG_SIZE(message);
    float n = mod(p.x, 64.0 * size.y / 48.0);
    float row = floor(n / 64.0);
    return IMG_PIXEL(message, vec2((n - row * 64.0) * 24.0, (row + clamp(p.y, 0.02, 0.98)) * 48.0)).r;
}

vec3 plasma(vec2 p, float bass) {
    p *= 6.0 - 1.5 * bass;
    float t = TIME * 0.8;
    float v = sin(p.x * 1.3 + t) + sin(p.y * 1.7 - t * 1.2) + sin((p.x + p.y) * 0.9 + t * 0.7)
            + sin(length(p + 2.0 * vec2(sin(t * 0.43), cos(t * 0.57))) * 2.0 - t * 1.6);
    return rainbow(floor(fract(v * 0.19 + TIME * 0.06) * 48.0) / 48.0) * (0.65 + 0.35 * sin(v * 2.3 + bass * 3.0));
}

vec3 rotozoomer(vec2 p, float bass) {
    float turn = TIME * 0.45 + sin(TIME * 0.3);
    vec2 q = mat2(cos(turn), sin(turn), -sin(turn), cos(turn)) * p * (6.0 + 4.0 * sin(TIME * 0.5)) * (1.0 - 0.25 * bass);
    q += 5.0 * vec2(sin(TIME * 0.31), cos(TIME * 0.27));
    vec2 cell = floor(q);
    // Classic XOR squares: a small checkerboard inside the big one.
    float odd = mod(cell.x + cell.y + floor(q.x * 0.25) + floor(q.y * 0.25), 2.0);
    return mix(rainbow(TIME * 0.05 + 0.5) * 0.2, rainbow(TIME * 0.05 + 0.02 * (cell.x - cell.y)), odd);
}

vec3 tunnel(vec2 p, float bass) {
    p += 0.12 * vec2(sin(TIME * 0.61), cos(TIME * 0.47));
    float r = length(p) + 0.001;
    float along = 0.6 / r + TIME * 2.5;
    float across = (atan(p.y, p.x) / TAU + 0.05 * TIME) * 12.0;
    float odd = mod(floor(along) + floor(across), 2.0);
    vec3 color = rainbow(floor(along) * 0.06) * (odd > 0.5 ? 0.5 + 0.7 * loud(0.004 + 0.012 * mod(floor(along), 12.0)) : 0.15);
    return color * smoothstep(0.03, 0.30, r) + bass * bass * 0.006 / (r * r + 0.008);
}

vec3 twister(vec2 p, float bass) {
    float roll = p.y * 6.0 - TIME * 0.4;
    float bar = 1.0 - abs(fract(roll) - 0.5) * 2.0;
    vec3 color = rainbow(floor(roll) * 0.13) * bar * bar * 0.35;
    float turn = TIME * 1.1 + 2.4 * sin(TIME * 0.45) * p.y * 2.0 + 0.7 * sin(p.y * 3.0 + TIME);
    float width = 0.24 + 0.06 * bass;
    for (int i = 0; i < 4; i++) {
        float left = sin(turn + float(i) * TAU / 4.0) * width;
        float right = sin(turn + float(i + 1) * TAU / 4.0) * width;
        if (p.x < left || p.x >= right) continue;
        float u = (p.x - left) / (right - left);
        float odd = mod(floor(u * 4.0) + floor(p.y * 14.0), 2.0);
        color = rainbow(float(i) * 0.25 + TIME * 0.03) * (0.45 + 0.55 * odd) * (0.2 + 0.9 * (right - left) / (width * 1.4142));
    }
    return color;
}

void main() {
    vec2 uv = isf_FragNormCoord;
    float bass = loud(0.008);
    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    const float edge = 0.27;                                 // the picture above, the scroller below
    vec3 color;

    if (uv.y > edge) {
        // A raster bar wipes from one part to the next.
        float part = floor(TIME / seconds), into = fract(TIME / seconds) * seconds;
        float wipe = mix(edge - 0.06, 1.06, smoothstep(0.0, 1.2, into));
        if (part > 0.5 && uv.y > wipe) part -= 1.0;
        float which = mod(part, 4.0);
        vec2 p = (uv - vec2(0.5, 0.5 + edge * 0.5)) * vec2(aspect, 1.0);
        if (which < 0.5) color = plasma(p, bass);
        else if (which < 1.5) color = rotozoomer(p, bass);
        else if (which < 2.5) color = tunnel(p, bass);
        else color = twister(p, bass);
        float d = abs(uv.y - wipe) / 0.04;
        if (part + 1.0 > 1.0 && d < 1.0 && TIME > seconds) color = mix(vec3(0.6, 0.6, 0.7), vec3(1.0), pow(1.0 - d * d, 4.0)) * (1.0 - d * d);
    } else {
        // Letters filled with a copper gradient that rolls down them.
        float middle = 0.165 + 0.030 * sin(uv.x * 6.0 + TIME * 2.6) * (0.6 + bass);
        const float height = 0.13;
        float at = (middle - uv.y) / height + 0.5;
        float across = (uv.x - 1.0) * aspect / (height * 0.5) + TIME * speed_letters;
        color = vec3(0.0, 0.0, 0.16) * (uv.y / edge);
        color *= 1.0 - 0.9 * letter(vec2(across - 0.10, at - 0.06));
        float ink = smoothstep(0.35, 0.65, letter(vec2(across, at)));
        float stripe = floor((uv.y - TIME * 0.08) * 96.0) / 96.0;
        color = mix(color, rainbow(stripe * 5.0) * 0.6 + 0.4, ink);
    }

    // Two bars frame the scroller; their glint follows the channels.
    float count = max(1.0, IMG_SIZE(channels).x);
    float level = IMG_NORM_PIXEL(channels, vec2((floor(uv.x * count) + 0.5) / count, 0.5)).r;
    float d = min(abs(uv.y - edge), abs(uv.y - 0.075)) / 0.010;
    if (d < 1.0) color = mix(vec3(0.15, 0.25, 0.9), vec3(1.0, 0.75, 0.3), level) * (1.0 - d * d) * (0.6 + 0.8 * level);
    gl_FragColor = vec4(amiga(color), 1.0);
}
