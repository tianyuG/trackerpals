/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Plasma, rotozoomer, tunnel and twister take turns above a scroller.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "channels", "TYPE": "image" },
    { "NAME": "message", "TYPE": "image" },
    { "NAME": "message_colored", "TYPE": "bool" },
    { "NAME": "seconds", "TYPE": "float", "DEFAULT": 14.0, "MIN": 4.0, "MAX": 60.0 },
    { "NAME": "speed", "TYPE": "float", "DEFAULT": 3.2, "MIN": 0.5, "MAX": 8.0 }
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

// Where the middle of the tunnel is at a distance along it.
vec2 path(float z) {
    return vec2(sin(z * 0.23) + 0.5 * sin(z * 0.41), cos(z * 0.19) + 0.4 * sin(z * 0.37)) * 0.55;
}

// A tunnel that winds. `p` is the place on the screen, `tiles` how many go round.
vec3 tunnel(vec2 p, float tiles, float bass) {
    float flight = TIME * 5.0;
    vec2 here = path(flight), q = p;
    float z = 0.0;
    // The further away, the more the bends push the walls aside: home in on it.
    for (int i = 0; i < 4; i++) {
        z = 0.42 / (length(q) + 0.012);
        q = mix(q, p + (path(flight + z) - here) / (1.2 + z + 0.3 * z * z), 0.8);
    }
    float r = length(q);
    float angle = atan(q.y, q.x);
    float along = z * 0.9 + flight * 0.9;
    float across = (angle / TAU + 0.5 + 0.05 * z * sin(TIME * 0.33) + 0.03 * TIME) * tiles;   // the walls twist

    vec2 cell = floor(vec2(across, along)), at = fract(vec2(across, along));
    float ring = mod(cell.y, 16.0);
    float odd = mod(cell.x + cell.y, 2.0);
    float level = loud(0.004 + 0.010 * ring);

    // Tiles stand out: light on two sides, shade on the others.
    float bevel = smoothstep(0.16, 0.0, at.x) + smoothstep(0.16, 0.0, at.y)
                - smoothstep(0.84, 1.0, at.x) - smoothstep(0.84, 1.0, at.y);
    vec3 hue = rainbow(cell.y * 0.035 + TIME * 0.05);
    vec3 color = odd > 0.5 ? hue * (0.55 + 0.9 * level * level) : vec3(0.05, 0.05, 0.14) + hue * 0.10;
    color *= 1.0 + 0.45 * bevel;

    // A lamp that circles the wall, and its glint on the polished tiles.
    float lamp = max(0.0, cos(angle - TIME * 1.1));
    color *= 0.50 + 0.75 * lamp;
    color += pow(lamp, 14.0) * (0.25 + 0.35 * odd) * vec3(1.0, 0.95, 0.85);

    // Hoops of light fly past, brighter with the bass.
    float hoop = abs(fract(along / 8.0 - TIME * 0.35) - 0.5) * 8.0;
    color += rainbow(TIME * 0.11 + 0.4) * (0.35 + 1.2 * bass) * smoothstep(0.55, 0.0, hoop);

    // Fog, and daylight at the far end.
    float fog = exp(-z * 0.07) * smoothstep(30.0, 12.0, z);   // no tiles where they are too small to draw
    vec3 sky = rainbow(TIME * 0.05 + 0.55) * (0.35 + 0.65 * bass);
    return mix(sky, color, fog) + sky * 0.004 / (r * r + 0.004);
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

vec3 twister(vec2 p, float bass) {
    float roll = p.y * 6.0 - TIME * 0.6;
    float bar = 1.0 - abs(fract(roll) - 0.5) * 2.0;
    vec3 color = rainbow(floor(roll) * 0.13) * bar * bar * 0.5;
    float x = p.x - 0.18 * sin(TIME * 0.7 + p.y * 2.5);
    float width = 0.26 + 0.06 * bass;
    color *= 0.35 + 0.65 * smoothstep(width * 0.7, width * 1.5, abs(x - 0.05));
    column(x, p.y + 1.0, TIME * 1.2 + 3.5 * sin(TIME * 0.6) * p.y * 2.0 + 1.6 * sin(p.y * 4.0 - TIME * 1.7), width, bass, color);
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
        else if (which < 2.5) color = tunnel(p, 16.0, bass);
        else color = twister(p, bass);
        float d = abs(uv.y - wipe) / 0.04;
        if (part + 1.0 > 1.0 && d < 1.0 && TIME > seconds) color = mix(vec3(0.6, 0.6, 0.7), vec3(1.0), pow(1.0 - d * d, 4.0)) * (1.0 - d * d);
    } else {
        // Letters filled with a copper gradient that rolls down them.
        float middle = 0.165 + 0.030 * sin(uv.x * 6.8);
        const float height = 0.13;
        float at = (middle - uv.y) / height + 0.5;
        float across = (uv.x - 1.0) * aspect / height + TIME * speed;
        color = vec3(0.0, 0.0, 0.16) * (uv.y / edge);
        color *= 1.0 - 0.9 * letter(vec2(across - 0.05, at - 0.06)).a;
        vec4 glyph = letter(vec2(across, at));
        float ink = smoothstep(0.08, 0.92, glyph.a);
        float stripe = floor((uv.y - TIME * 0.08) * 96.0) / 96.0;
        color = message_colored ? color * (1.0 - glyph.a) + glyph.rgb : mix(color, rainbow(stripe * 5.0) * 0.6 + 0.4, ink);
    }

    // Two bars frame the scroller; their glint follows the channels.
    float count = max(1.0, IMG_SIZE(channels).x);
    float level = IMG_NORM_PIXEL(channels, vec2((floor(uv.x * count) + 0.5) / count, 0.5)).r;
    float d = min(abs(uv.y - edge), abs(uv.y - 0.075)) / 0.010;
    if (d < 1.0) color = mix(vec3(0.15, 0.25, 0.9), vec3(1.0, 0.75, 0.3), level) * (1.0 - d * d) * (0.6 + 0.8 * level);
    gl_FragColor = vec4(amiga(color), 1.0);
}
