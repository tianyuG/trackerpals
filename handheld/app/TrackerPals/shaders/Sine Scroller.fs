/*{
  "ISFVSN": "2",
  "DESCRIPTION": "The title, the artist, the notes and the instrument names on a sine wave, over water.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "message", "TYPE": "image" },
    { "NAME": "height", "TYPE": "float", "DEFAULT": 0.22, "MIN": 0.05, "MAX": 0.4 },
    { "NAME": "speed_letters", "TYPE": "float", "DEFAULT": 5.0, "MIN": 1.0, "MAX": 15.0 }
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

// The scroll text: p.x counts letters from the start, p.y goes down from 0 to 1.
// `message` has 64 letters in each row of 48 pixels, and starts again at the end.
float letter(vec2 p) {
    if (p.y < 0.0 || p.y > 1.0) return 0.0;
    vec2 size = IMG_SIZE(message);
    float n = mod(p.x, 64.0 * size.y / 48.0);
    float row = floor(n / 64.0);
    return IMG_PIXEL(message, vec2((n - row * 64.0) * 24.0, (row + clamp(p.y, 0.02, 0.98)) * 48.0)).r;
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
    float speed = 0.05 + 0.07 * floor(hash(line) * 3.0);
    float sx = fract(x + TIME * speed + hash(line + 7.0));
    float star = step(abs(sx - 0.5), 0.0022) * step(abs(fract(y * 110.0) - 0.5), 0.3) * step(0.4, hash(line + 3.0));
    vec3 color = mix(vec3(0.02, 0.0, 0.12), vec3(0.30, 0.02, 0.28), smoothstep(0.75, 0.30, y));
    color += star * speed * 5.0;

    // Copper bars that swing behind the letters.
    for (int i = 0; i < 5; i++) {
        float n = float(i);
        float level = loud(0.006 + 0.03 * n);
        float d = abs(y - 0.66 - 0.20 * sin(TIME * 1.1 + n * 0.45)) / (0.014 + 0.014 * level);
        if (d < 1.0) color = rainbow(n * 0.09 + TIME * 0.04) * (1.0 - d * d) * (0.35 + 0.5 * level);
    }

    // The letters: each column of the picture slides up and down on its own.
    float middle = 0.66 + (0.12 + 0.05 * bass) * sin(x * 5.5 + TIME * 2.3) + 0.03 * sin(x * 11.0 - TIME * 1.7);
    float at = (middle - y) / height + 0.5;                  // 0 at the top of the letters, 1 at the bottom
    float across = x * aspect / (height * 0.5) + TIME * speed_letters - aspect / (height * 0.5);
    float shadow = letter(vec2(across - 0.09, at - 0.05));
    float ink = letter(vec2(across, at));
    color *= 1.0 - 0.8 * shadow;
    // Metal: sky above, ground below, a bright line between.
    vec3 metal = at < 0.52 ? mix(vec3(0.15, 0.25, 0.95), vec3(0.95, 1.0, 1.0), smoothstep(0.12, 0.52, at))
                           : mix(vec3(0.45, 0.10, 0.02), vec3(1.0, 0.92, 0.25), smoothstep(0.50, 0.88, at));
    metal = mix(metal, rainbow(at * 0.6 - TIME * 0.35), 0.10 + 0.20 * bass);
    color = mix(color, metal, smoothstep(0.35, 0.65, ink));

    if (water > 0.5) color = color * vec3(0.35, 0.45, 0.70) + vec3(0.0, 0.02, 0.10);
    color += vec3(0.5, 0.6, 1.0) * (0.25 + bass) * smoothstep(0.006, 0.0, abs(uv.y - horizon));
    gl_FragColor = vec4(amiga(color), 1.0);
}
