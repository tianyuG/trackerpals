/*{
  "ISFVSN": "2",
  "DESCRIPTION": "The title, the artist, the notes and the instrument names on a sine wave, over water.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "message", "TYPE": "image" },
    { "NAME": "message_colored", "TYPE": "bool" },
    { "NAME": "height", "TYPE": "float", "DEFAULT": 0.22, "MIN": 0.05, "MAX": 0.4 },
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

float hash(float n) {
    return fract(sin(n * 91.345) * 47453.5453);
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

void main() {
    vec2 uv = isf_FragNormCoord;
    float bass = loud(0.008);
    float aspect = RENDERSIZE.x / RENDERSIZE.y;

    // Below the horizon everything is seen again in rippling water.
    const float horizon = 0.30;
    float water = step(uv.y, horizon);
    float y = uv.y, x = uv.x;
    if (water > 0.5) {
        float down = horizon - uv.y;
        y = horizon + down * 1.6;
        x += 0.012 * sin(down * 90.0 - TIME * 5.0) * (0.3 + down * 4.0);
    }

    // Stars.
    float line = floor(y * 110.0);
    float drift = 0.05 + 0.07 * floor(hash(line) * 3.0);
    float sx = fract(x + TIME * drift + hash(line + 7.0));
    float star = step(abs(sx - 0.5), 0.0022) * step(abs(fract(y * 110.0) - 0.5), 0.3) * step(0.4, hash(line + 3.0));
    vec3 color = mix(vec3(0.02, 0.0, 0.12), vec3(0.30, 0.02, 0.28), smoothstep(0.75, 0.30, y));
    color += star * drift * 5.0;

    // Copper bars that swing behind the letters.
    for (int i = 0; i < 5; i++) {
        float n = float(i);
        float level = loud(0.006 + 0.03 * n);
        float d = abs(y - 0.66 - 0.20 * sin(TIME * 1.1 + n * 0.45)) / (0.014 + 0.014 * level);
        if (d < 1.0) color = rainbow(n * 0.09 + TIME * 0.04) * (1.0 - d * d) * (0.35 + 0.5 * level);
    }

    // The letters ride along a wave that stays where it is.
    float middle = 0.66 + 0.15 * sin(x * 6.8);
    float at = (middle - y) / height + 0.5;                  // 0 at the top of the letters, 1 at the bottom
    float across = x * aspect / height + TIME * speed - aspect / height;
    float shadow = letter(vec2(across - 0.045, at - 0.05)).a;
    vec4 ink = letter(vec2(across, at));
    color *= 1.0 - 0.8 * shadow;
    // Metal: sky above, ground below, a bright line between.
    vec3 metal = at < 0.52 ? mix(vec3(0.15, 0.25, 0.95), vec3(0.95, 1.0, 1.0), smoothstep(0.12, 0.52, at))
                           : mix(vec3(0.45, 0.10, 0.02), vec3(1.0, 0.92, 0.25), smoothstep(0.50, 0.88, at));
    metal = mix(metal, rainbow(at * 0.6 - TIME * 0.35), 0.10 + 0.20 * bass);
    color = message_colored ? amiga(color) * (1.0 - ink.a) + ink.rgb
                            : mix(amiga(color), amiga(metal), smoothstep(0.12, 0.88, ink.a));   // soft edges move smoothly

    if (water > 0.5) color = color * vec3(0.35, 0.45, 0.70) + vec3(0.0, 0.02, 0.10);
    color += vec3(0.5, 0.6, 1.0) * (0.25 + bass) * smoothstep(0.006, 0.0, abs(uv.y - horizon));
    gl_FragColor = vec4(color, 1.0);
}
