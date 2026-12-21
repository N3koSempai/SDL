#version 450
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 2, binding = 0) uniform samplerCube tex0;
layout(set = 3, binding = 0) uniform Dir { vec4 p; };
void main() {
    outColor = texture(tex0, p.xyz);
}
