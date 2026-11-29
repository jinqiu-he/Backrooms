#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in float aType;
layout (location = 4) in float aDir;

out vec3 FragPos;
out vec3 Normal;
out vec2 UV;
out float Type;
out float Dir;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

void main()
{
    FragPos = vec3(model * vec4(aPos, 1.0));
    Normal = mat3(transpose(inverse(model))) * aNormal;
    UV = aUV;
    Type = aType;
    Dir = aDir;
    gl_Position = projection * view * vec4(FragPos, 1.0);
}
