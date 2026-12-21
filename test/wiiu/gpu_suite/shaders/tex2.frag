#version 450
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 2, binding = 0) uniform sampler2D tex0;
layout(set = 2, binding = 1) uniform sampler2D tex1;
void main() {
    outColor = texture(tex0, vUV) * 0.75 + texture(tex1, vUV) * 0.25;
}
