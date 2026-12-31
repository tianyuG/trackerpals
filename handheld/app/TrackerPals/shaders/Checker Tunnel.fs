/*{
  "ISFVSN": "2",
  "DESCRIPTION": "A flight through a checkered tunnel. Each ring lights up with the music as it passes.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "sides", "TYPE": "float", "DEFAULT": 12.0, "MIN": 4.0, "MAX": 32.0 }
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
    p += 0.16 * vec2(sin(TIME * 0.61), cos(TIME * 0.47));
    float r = length(p) + 0.001;
    float depth = 0.30 / r;

    float flight = TIME * 2.2;
    float bow = 0.25 * sin(depth * 0.45 - TIME * 0.8);      // the tunnel winds
    float a = atan(p.y, p.x) / TAU + 0.04 * TIME + bow * 0.4;

    float across = a * floor(sides * 0.5 + 0.5) * 2.0;
    float along = depth * 2.0 + flight;
    float soft_a = sides / (TAU * r * RENDERSIZE.y) * 1.5;
    float soft_z = 0.60 / (r * r * RENDERSIZE.y) * 1.5;
    vec2 at = abs(fract(vec2(across, along)) - 0.5);
    vec2 edge = smoothstep(vec2(0.0), vec2(soft_a, soft_z), 0.5 - at);
    float odd = mod(floor(across) + floor(along), 2.0);
    float mixed = mix(0.5, odd, min(edge.x, edge.y));

    float ring = floor(along);
    float level = loud(0.004 + 0.012 * mod(ring, 12.0));
    vec3 light = rainbow(ring * 0.06) * (0.45 + 0.9 * level * level);
    vec3 dark = rainbow(ring * 0.06 + 0.45) * 0.16;
    vec3 color = mix(dark, light, mixed);
    color *= smoothstep(0.02, 0.30, r) * 1.25;              // darkness at the far end
    color += rainbow(TIME * 0.1) * bass * bass * 0.010 / (r * r + 0.010);
    gl_FragColor = vec4(amiga(color), 1.0);
}
