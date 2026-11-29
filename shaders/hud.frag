#version 330 core
in vec2 UV;
uniform sampler2D uText;
uniform vec4 uColor;
out vec4 FragColor;
void main()
{
    float a = texture(uText, UV).r;      // coverage from the CPU-built glyph atlas
    if (a < 0.02) discard;
    vec3 col = uColor.rgb;
    FragColor = vec4(col, a * uColor.a); // translucent so the scene stays visible
}
