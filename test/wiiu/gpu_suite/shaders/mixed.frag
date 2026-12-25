#version 450
// A sampler (binding 0) and a read-only storage buffer (binding 1) in the same stage: checks the resource numbering.
layout(set = 2, binding = 0) uniform sampler2D tex0;
layout(std430, set = 2, binding = 1) readonly buffer Tint { float t[]; };
layout(location = 0) out vec4 outColor;
void main() { outColor = texture(tex0, vec2(0.5)) * vec4(t[0], t[1], t[2], 1.0); }
