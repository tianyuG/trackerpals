/*{
  "ISFVSN": "2",
  "DESCRIPTION": "A twisting column with the spectrum on its sides, in front of copper bars.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Demoscene"],
  "INPUTS": [
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "twist", "TYPE": "float", "DEFAULT": 2.6, "MIN": 0.0, "MAX": 8.0 }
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
    vec2 uv = isf_FragNormCoord;
    float bass = loud(0.008);
    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    float x = (uv.x - 0.5) * aspect;
    float y = uv.y;

    // Bars behind, darker than the column.
    float roll = y * 5.0 + 0.6 * sin(TIME * 0.5) - TIME * 0.25;
    float bar = 1.0 - abs(fract(roll) - 0.5) * 2.0;
    vec3 color = rainbow(floor(roll) * 0.13 + 0.55) * bar * bar * (0.22 + 0.25 * bass);

    x -= 0.16 * sin(TIME * 0.7 + y * 2.2);                  // the column sways
    float turn = TIME * 0.9 + twist * sin(TIME * 0.45) * (y - 0.5) * 2.0 + 0.7 * sin(y * 3.0 + TIME * 1.1);
    float width = 0.23 + 0.07 * bass;

    // Shadow on the bars.
    color *= 0.45 + 0.55 * smoothstep(width * 0.9, width * 1.7, abs(x - 0.05));

    for (int i = 0; i < 4; i++) {
        float side = float(i);
        float left = sin(turn + side * TAU / 4.0) * width;
        float right = sin(turn + (side + 1.0) * TAU / 4.0) * width;
        if (x < left || x >= right) continue;               // also skips the sides that face away
        float u = (x - left) / (right - left);
        float facing = (right - left) / (width * 1.4142);
        vec3 paint = rainbow(side * 0.25 + TIME * 0.03);

        // A meter on each side: rows go from bass to treble.
        float row = floor(y * 28.0);
        float level = loud(0.003 + 0.45 * pow((row + 0.5) / 28.0, 2.0));
        vec2 led = vec2(abs(u - 0.5) * 2.0, abs(fract(y * 28.0) - 0.5) * 2.0);
        float lit = step(led.x, level * 0.85) * step(led.y, 0.7);
        float frame = step(0.93, led.x);
        vec3 face = paint * 0.30 + paint * lit * 0.9 + lit * 0.25 * level + frame * 0.5;
        color = face * (0.25 + 0.85 * facing);
    }
    gl_FragColor = vec4(amiga(color), 1.0);
}
