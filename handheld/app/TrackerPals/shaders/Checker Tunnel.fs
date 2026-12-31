/*{
  "ISFVSN": "2",
  "DESCRIPTION": "A ride through a winding tunnel of polished tiles. Each ring lights up with the music, and hoops of light fly past.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "sides", "TYPE": "float", "DEFAULT": 16.0, "MIN": 4.0, "MAX": 32.0 }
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

void main() {
    vec2 p = (isf_FragNormCoord - 0.5) * vec2(RENDERSIZE.x / RENDERSIZE.y, 1.0);
    float lean = 0.25 * sin(TIME * 0.4);
    p = mat2(cos(lean), sin(lean), -sin(lean), cos(lean)) * p;
    // An even number of tiles, so that the pattern closes.
    gl_FragColor = vec4(amiga(tunnel(p, floor(sides * 0.5 + 0.5) * 2.0, loud(0.008))), 1.0);
}
