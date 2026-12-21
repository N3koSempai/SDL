#version 450
// Non-contiguous locations (0 and 2): checks the mapping of SDL locations to GX2 inputs.
layout(location = 0) in vec3 inPos;
layout(location = 2) in vec4 inColor;
layout(location = 0) out vec4 vColor;
layout(set = 1, binding = 0) uniform Xform { mat4 mvp; };
void main() {
    vColor = inColor;
    gl_Position = mvp * vec4(inPos, 1.0);
}
