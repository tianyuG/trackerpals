/*{
  "ISFVSN": "2",
  "DESCRIPTION": "The sound wave bent into a mirrored ring, with trails that fly outwards.",
  "CREDIT": "TrackerPals",
  "CATEGORIES": ["Generator", "Audio Visualizer", "Feedback"],
  "INPUTS": [
    { "NAME": "wave", "TYPE": "audio" },
    { "NAME": "spectrum", "TYPE": "audioFFT" },
    { "NAME": "mirrors", "TYPE": "float", "DEFAULT": 6.0, "MIN": 1.0, "MAX": 16.0 },
    { "NAME": "trail", "TYPE": "float", "DEFAULT": 0.965, "MIN": 0.8, "MAX": 0.99 },
    { "NAME": "zoom", "TYPE": "float", "DEFAULT": 0.018, "MIN": 0.0, "MAX": 0.08 }
  ],
  "PASSES": [
    { "TARGET": "trails", "PERSISTENT": true },
    { }
  ]
}*/

const float TAU = 6.2831853;

vec3 neon(float t) {
    return 0.5 + 0.5 * cos(TAU * (t + vec3(0.0, 0.33, 0.67)));
}

// The wave, smoothed so that harsh chip sounds still draw a clean line.
float smoothWave(float x) {
    float sum = 0.0;
    for (int i = -2; i <= 2; i++) sum += IMG_NORM_PIXEL(wave, vec2(x + 0.006 * float(i), 0.5)).r;
    return sum / 5.0 - 0.5;
}

float loud(float x) {
    return IMG_NORM_PIXEL(spectrum, vec2(x, 0.5)).r;
}

void main() {
    vec2 uv = isf_FragNormCoord;
    if (PASSINDEX == 1) {
        vec3 c = IMG_NORM_PIXEL(trails, uv).rgb;
        gl_FragColor = vec4(c * (1.25 - 0.8 * dot(uv - 0.5, uv - 0.5)), 1.0);
        return;
    }

    float aspect = RENDERSIZE.x / RENDERSIZE.y;
    vec2 p = (uv - 0.5) * vec2(aspect, 1.0);
    float bass = loud(0.008);
    float treble = loud(0.30);
    float frames = clamp(TIMEDELTA * 60.0, 0.0, 4.0);  // the same speed at any frame rate

    // The previous picture, a little bigger and turned.
    float turn = 0.012 * sin(TIME * 0.23) * frames;
    float shrink = 1.0 - (zoom + 0.03 * bass * bass) * frames;
    vec2 q = mat2(cos(turn), sin(turn), -sin(turn), cos(turn)) * p * shrink;
    vec2 at = q / vec2(aspect, 1.0) + 0.5;
    vec2 px = 1.2 / RENDERSIZE;
    vec3 old = IMG_NORM_PIXEL(trails, at).rgb * 0.6
             + IMG_NORM_PIXEL(trails, at + px).rgb * 0.2
             + IMG_NORM_PIXEL(trails, at - px).rgb * 0.2;
    old = max(old * pow(trail, frames) - 0.004, 0.0);
    // Let the trails drift from colour to colour.
    old = mix(old, old.gbr, 0.012 * frames);

    // The ring: the wave, repeated and mirrored around the circle.
    float r = length(p);
    float a = atan(p.y, p.x) / TAU + 0.02 * TIME;
    float fold = abs(fract(a * floor(mirrors + 0.5)) - 0.5) * 2.0;
    float w = smoothWave(0.05 + 0.25 * fold);
    float ring = 0.15 + 0.12 * bass + 0.45 * w;
    // On steep parts of the wave the nearest bit of line is to the side.
    float slope = 0.45 * (smoothWave(0.06 + 0.25 * fold) - w) / 0.01 * 0.25 * 2.0 * mirrors / (TAU * max(r, 0.08));
    slope = min(abs(slope), 6.0);
    float d = abs(r - ring) / sqrt(1.0 + slope * slope);
    vec3 light = neon(0.07 * TIME + 0.35 * fold) * (0.0045 + 0.005 * bass) / (d + 0.0035);

    // Sparks on the mirror lines when there is treble.
    float spark = 0.0022 * treble * treble / (abs(r - 0.32 - 0.1 * w) + 0.004);
    light += neon(0.07 * TIME + 0.6) * spark * smoothstep(0.75, 1.0, fold);

    gl_FragColor = vec4(min(max(old, light * light + light * 0.3), 1.0), 1.0);
}
