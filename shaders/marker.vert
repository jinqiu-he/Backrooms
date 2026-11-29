#version 330 core
layout(location = 0) in vec3 p;
uniform mat4 mvp;
void main()
{
    gl_Position = mvp * vec4(p, 1.0);
}
