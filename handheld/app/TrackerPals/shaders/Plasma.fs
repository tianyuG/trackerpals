/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Classic plasma: sine waves through a turning palette. Bass swells it.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "zoom", "TYPE": "float", "DEFAULT": 1.0, "MIN": 0.3, "MAX": 3.0 }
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
    float middle = loud(0.06);
    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    vec2 p = (isf_FragNormCoord - 0.5) * vec2(aspect, 1.0) * 6.0 * zoom * (1.15 - 0.3 * bass);
    float t = TIME * 0.7;

    float v = sin(p.x * 1.3 + t);
    v += sin(p.y * 1.7 - t * 1.2);
    v += sin((p.x + p.y) * 0.9 + t * 0.7);
    vec2 c = p + 2.0 * vec2(sin(t * 0.43), cos(t * 0.57));
    v += sin(sqrt(dot(c, c) + 1.0) * (1.8 + 0.8 * middle) - t * 1.6);
    v *= 0.25;                                              // -1 to 1

    float index = floor(fract(v * 0.75 + TIME * 0.06) * 64.0) / 64.0;   // a palette of 64
    vec3 color = rainbow(index);
    color *= 0.62 + 0.38 * sin(v * 9.0 + bass * 3.0);       // ridges
    color += 0.35 * bass * bass * pow(max(0.0, sin(v * 9.0 + bass * 3.0)), 6.0);
    gl_FragColor = vec4(amiga(color), 1.0);
}
