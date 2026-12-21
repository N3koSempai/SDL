#version 450
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec2 inOffset;   // per instance (slot 1)
layout(location = 0) out vec4 vColor;
layout(set = 1, binding = 0) uniform Xform { mat4 mvp; };
void main() {
    vColor = inColor;
    gl_Position = mvp * vec4(inPos + vec3(inOffset, 0.0), 1.0);
}
