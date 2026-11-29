#version 330 core
out vec4 FragColor;

in vec3 FragPos;
in vec3 Normal;
in vec2 UV;
in float Type;
in float Dir;

uniform vec3 camPos;
uniform vec3 lightPos[16];
uniform vec3 lightColor[16];
uniform int lightCount;
uniform float time;
uniform float fearLevel;
uniform float fogDensity;
uniform float minimapMode;

// ---------- procedural helpers ----------
float hash21(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float valueNoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i), b = hash21(i + vec2(1, 0));
    float c = hash21(i + vec2(0, 1)), d = hash21(i + vec2(1, 1));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm(vec2 p)
{
    return valueNoise(p) * 0.55 + valueNoise(p * 2.03) * 0.28 + valueNoise(p * 4.11) * 0.17;
}

float sdSegment(vec2 p, vec2 a, vec2 b)
{
    vec2 pa = p - a, ba = b - a;
    float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0);
    return length(pa - ba * h);
}

float sdCircle(vec2 p, float r) { return abs(length(p) - r); }
float sdBox(vec2 p, vec2 b)
{
    vec2 d = abs(p) - b;
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}

// A muted, dirty yellow wallpaper with damp stains and faint blood smears.
vec3 wallColor()
{
    float along = (abs(Normal.z) > 0.5) ? FragPos.x : FragPos.z;
    vec2 wuv = vec2(along * 0.45, FragPos.y * 0.5);
    float pick = fbm(FragPos.xz / 9.0 + 31.7);
    vec3 wallTone = mix(vec3(0.52, 0.47, 0.27), vec3(0.62, 0.55, 0.32), pick);
    float stain = fbm(FragPos.xz * 0.35) * 0.35 + fbm(FragPos.xz * 1.3) * 0.14;
    float stripe = 0.5 + 0.5 * sin(wuv.x * 6.0);
    vec3 albedo = wallTone * (0.74 + stripe * 0.06 + stain * 0.26);
    float grime = smoothstep(0.5, 0.0, wuv.y) * fbm(wuv * 3.0 + 13.0);
    albedo = mix(albedo, vec3(0.19, 0.17, 0.09), grime * 0.6);
    // Occasional dried blood drip running down the wall.
    vec2 dripUV = vec2(along * 1.7, FragPos.y * 0.7);
    float dripSeed = hash21(floor(dripUV * vec2(0.5, 0.18)) + 3.3);
    float drip = step(0.93, dripSeed)
               * (1.0 - smoothstep(0.02, 0.07, abs(fract(dripUV.x) - 0.5)))
               * (0.35 + 0.65 * fbm(dripUV * vec2(0.6, 0.25)));
    albedo = mix(albedo, vec3(0.24, 0.045, 0.035), drip * 0.55);
    return albedo;
}

// Ten hand-painted horror glyphs. Returns coverage and ink color.
void horrorGlyph(int variant, vec2 p, out float m, out vec3 ink)
{
    m = 0.0;
    ink = vec3(0.42, 0.24, 0.12);
    float e;
    if (variant == 0) { // circle
        m = 1.0 - smoothstep(0.05, 0.12, sdCircle(p, 0.62));
    } else if (variant == 1) { // triangle
        e = min(min(sdSegment(p, vec2(0.0,0.7), vec2(-0.65,-0.6)),
                    sdSegment(p, vec2(-0.65,-0.6), vec2(0.65,-0.6))),
                sdSegment(p, vec2(0.65,-0.6), vec2(0.0,0.7)));
        m = 1.0 - smoothstep(0.05, 0.12, e);
    } else if (variant == 2) { // cross
        e = min(sdSegment(p, vec2(-0.6,-0.6), vec2(0.6,0.6)),
                sdSegment(p, vec2(-0.6,0.6), vec2(0.6,-0.6)));
        m = 1.0 - smoothstep(0.05, 0.12, e);
    } else if (variant == 3) { // wave
        float w = sin(p.x * 6.28318) * 0.28;
        m = 1.0 - smoothstep(0.05, 0.13, abs(p.y - w));
    } else if (variant == 4) { // square with slash
        m = 1.0 - smoothstep(0.05, 0.12, abs(sdBox(p, vec2(0.6))));
        m = max(m, 1.0 - smoothstep(0.05, 0.12, sdSegment(p, vec2(-0.5,-0.5), vec2(0.5,0.5))));
    } else if (variant == 5) { // bloody hand print: palm + fingers
        float palm = 1.0 - smoothstep(0.16, 0.22, length((p - vec2(0.0,-0.18)) * vec2(1.0, 1.3)));
        m = palm;
        for (int f = 0; f < 4; ++f) {
            float fx = -0.24 + f * 0.16;
            float fh = 0.42 + (f == 1 || f == 2 ? 0.10 : 0.0);
            m = max(m, 1.0 - smoothstep(0.055, 0.09,
                    sdSegment(p, vec2(fx, 0.0), vec2(fx * 1.15, fh))));
        }
        ink = vec3(0.42, 0.055, 0.04);
        m *= 0.55 + 0.45 * fbm(p * 7.0 + 4.0);
    } else if (variant == 6) { // staring eye
        float outer = 1.0 - smoothstep(0.05, 0.11, abs((p.x*p.x)/0.42 + (p.y*p.y)/0.12 - 1.0));
        float iris = 1.0 - smoothstep(0.02, 0.06, sdCircle(p, 0.14));
        m = max(outer, iris);
        ink = vec3(0.72, 0.68, 0.45);
    } else if (variant == 7) { // claw marks
        m = 0.0;
        for (int c = 0; c < 3; ++c) {
            float off = (c - 1) * 0.22;
            m = max(m, 1.0 - smoothstep(0.035, 0.09,
                    sdSegment(p, vec2(off - 0.10, -0.68), vec2(off + 0.10, 0.68))));
        }
        ink = vec3(0.36, 0.30, 0.24);
    } else if (variant == 8) { // inverted cross
        float v = 1.0 - smoothstep(0.04, 0.10, sdSegment(p, vec2(0.0,-0.7), vec2(0.0,0.55)));
        float h = 1.0 - smoothstep(0.04, 0.10, sdSegment(p, vec2(-0.42,0.08), vec2(0.42,0.08)));
        m = max(v, h);
        ink = vec3(0.40, 0.06, 0.05);
    } else { // scrawled scribble
        m = 0.0;
        for (int s = 0; s < 5; ++s) {
            float y = -0.5 + s * 0.25;
            float jag = sin(float(s) * 2.3) * 0.18;
            m = max(m, 1.0 - smoothstep(0.03, 0.08,
                    sdSegment(p, vec2(-0.55, y), vec2(0.55, y + jag))));
        }
        ink = vec3(0.50, 0.46, 0.30);
    }
}

void main()
{
    int t = int(Type + 0.5);
    vec3 albedo;
    vec3 emissive = vec3(0.0);
    float glowBoost = 0.0;

    if (t == 0) {
        vec2 p = UV * 4.0;
        float weave = fbm(p);
        float band = 0.5 + 0.5 * sin(FragPos.y * 5.0);
        float stripe = 0.5 + 0.5 * sin(UV.x * 12.0);
        albedo = mix(vec3(0.24, 0.21, 0.09), vec3(0.36, 0.31, 0.14), weave + stripe * 0.15);
        albedo *= 0.90 + 0.10 * band;
        float stain = fbm(UV * 0.5 + 7.0);
        albedo *= 0.82 + 0.32 * stain;
        // Damp dark patches that read like old spills.
        float spill = smoothstep(0.62, 0.78, fbm(FragPos.xz * 0.7 + 21.0));
        albedo = mix(albedo, vec3(0.10, 0.09, 0.05), spill * 0.55);
    } else if (t == 1) {
        albedo = wallColor();
        float glitch = step(0.98, valueNoise(floor(UV * 1.5) + floor(time * 0.4)));
        albedo *= 1.0 - glitch * fearLevel * 0.4;
    } else if (t == 2) {
        vec2 g = fract(UV);
        float edge = min(min(g.x, 1.0 - g.x), min(g.y, 1.0 - g.y));
        float rail = 1.0 - smoothstep(0.015, 0.045, edge);
        float n = valueNoise(UV * 6.0);
        vec3 tile = mix(vec3(0.33, 0.32, 0.27), vec3(0.47, 0.45, 0.38), n * 0.35);
        albedo = mix(tile, vec3(0.13, 0.12, 0.10), rail);
        float dead = step(0.90, hash21(floor(UV * 1.02) + floor(time * 0.7) * 0.13));
        albedo *= 1.0 - dead * 0.55 * fearLevel;
    } else if (t == 3) {
        // Fluorescent tube with nervous, unreliable flicker.
        float flicker = 0.80 + 0.20 * sin(time * 2.3) * sin(time * 8.1 + 1.7);
        float buzz = step(0.94, hash21(vec2(floor(time * 11.0), 3.0))) * 0.45;
        albedo = vec3(0.0);
        emissive = vec3(1.0, 0.90, 0.68) * (1.0 - buzz) * flicker;
    } else if (t == 5) {
        // Horror glyph painted on the wall; variant decoded from Dir.
        albedo = wallColor();
        vec2 p = UV * 2.0 - 1.0;
        int variant = int(clamp((-Dir - 1000.0) / 10.0, 0.0, 9.0));
        float m;
        vec3 ink;
        horrorGlyph(variant, p, m, ink);
        m *= 0.88 + 0.12 * fbm(p * 9.0 + 6.0);
        albedo = mix(albedo, ink, m * 0.9);
        glowBoost = m * 0.15;
        if (variant == 6 || variant == 8) emissive = ink * m * 0.12;
    } else if (t == 6) {
        // Faint exit stain (arrows removed): a dull discolored patch, not a beacon.
        float n = fbm(FragPos.xz * 1.6);
        albedo = mix(vec3(0.20, 0.17, 0.10), vec3(0.28, 0.24, 0.13), n);
    } else if (t == 7) {
        // Scattered props. Dir carries the kind (0..4).
        int kind = int(clamp(Dir, 0.0, 4.0));
        vec3 c;
        if (kind == 0) c = vec3(0.34, 0.13, 0.14);        // folded clothes
        else if (kind == 1) c = vec3(0.09, 0.09, 0.10);   // shoes
        else if (kind == 2) c = vec3(0.15, 0.14, 0.13);   // hat
        else if (kind == 3) c = vec3(0.26, 0.20, 0.13);   // dirt mound
        else c = vec3(0.68, 0.66, 0.58);                  // bones
        float grain = fbm(FragPos.xz * 9.0 + FragPos.y * 3.0);
        albedo = c * (0.78 + 0.35 * grain);
        if (kind == 3) albedo *= 0.9 + 0.2 * fbm(FragPos.xz * 4.0);
    } else {
        albedo = vec3(0.05, 0.055, 0.04) * (0.5 + 0.5 * fearLevel);
    }

    // Lighting: several point lights with distance attenuation.
    vec3 N = normalize(Normal);
    vec3 ambient = albedo * 0.34;
    vec3 lighting = ambient;
    for (int i = 0; i < 16; ++i) {
        if (i >= lightCount) break;
        vec3 toLight = lightPos[i] - FragPos;
        float dist = length(toLight);
        vec3 L = toLight / max(dist, 0.001);
        float diff = max(dot(N, L), 0.0);
        float atten = 1.0 / (1.0 + 0.16 * dist + 0.028 * dist * dist);
        lighting += albedo * lightColor[i] * diff * atten * 0.78;
    }
    lighting += emissive;
    lighting += albedo * glowBoost * 0.3;

    if (minimapMode > 0.5) {
        vec3 miniColor;
        if (t == 1 || t == 5) miniColor = vec3(0.72, 0.66, 0.36);
        else if (t == 0) miniColor = vec3(0.16, 0.15, 0.10);
        else if (t == 3) miniColor = vec3(1.0, 0.95, 0.6);
        else if (t == 7) miniColor = vec3(0.45, 0.32, 0.24);
        else miniColor = vec3(0.09, 0.08, 0.06);
        FragColor = vec4(miniColor, 1.0);
        return;
    }

    float distCam = length(FragPos - camPos);
    float fogFactor = 1.0 - exp(-pow(distCam * fogDensity, 2.0));
    vec3 fogColor = vec3(0.038, 0.035, 0.026);
    vec3 color = mix(lighting, fogColor, clamp(fogFactor, 0.0, 1.0));
    // Subtle vignette-like darkening in the distance for dread.
    FragColor = vec4(color, 1.0);
}
