#version 450
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;
layout(location = 0) out vec4 vColor;
layout(set = 1, binding = 0) uniform XformA { mat4 mvp; };
layout(set = 1, binding = 1) uniform ColorB { vec4 add; };
void main() {
    vColor = inColor + add;
    gl_Position = mvp * vec4(inPos, 1.0);
}
