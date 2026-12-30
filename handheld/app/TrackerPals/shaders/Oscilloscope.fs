/*{
  "ISFVSN": "2",
  "DESCRIPTION": "Two glowing sound waves, left and right. A good one to copy and change.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer"],
  "INPUTS": [
    { "NAME": "wave", "TYPE": "audio" },
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "leftColor", "TYPE": "color", "DEFAULT": [0.1, 0.9, 1.0, 1.0] },
    { "NAME": "rightColor", "TYPE": "color", "DEFAULT": [1.0, 0.2, 0.8, 1.0] },
    { "NAME": "glow", "TYPE": "float", "DEFAULT": 0.006, "MIN": 0.001, "MAX": 0.03 }
  ]
}*/

// How it works: this runs once for every pixel. isf_FragNormCoord is where the
// pixel is, from (0,0) at the bottom left to (1,1) at the top right. The
// result goes into gl_FragColor as red, green, blue and alpha, each 0 to 1.
//
// `wave` is the sound right now. Read it at (x, 0.25) for the left speaker and
// (x, 0.75) for the right one; 0.5 means silence.
// `spectrum` is how loud each pitch is, 0 to 1, with bass at x = 0.

vec3 trace(float centre, float channel, vec3 color) {
    float x = isf_FragNormCoord.x;
    float level = IMG_NORM_PIXEL(wave, vec2(x, channel)).r - 0.5;
    float line = centre + level * 0.8;
    // Where the wave is steep, the nearest part of the line is to the side.
    float next = IMG_NORM_PIXEL(wave, vec2(x + 0.002, channel)).r - 0.5;
    float slope = min(abs(next - level) * 0.8 / 0.002, 8.0);
    float distance = abs(isf_FragNormCoord.y - line) / sqrt(1.0 + slope * slope);
    return color * glow / (distance + 0.002);
}

void main() {
    float bass = IMG_NORM_PIXEL(spectrum, vec2(0.01, 0.5)).r;
    vec3 color = trace(0.68, 0.25, leftColor.rgb) + trace(0.32, 0.75, rightColor.rgb);

    // A dim background that breathes with the bass.
    float edge = length(isf_FragNormCoord - 0.5);
    color += vec3(0.10, 0.03, 0.22) * bass * (1.0 - edge);

    gl_FragColor = vec4(1.0 - exp(-color), 1.0);
}
