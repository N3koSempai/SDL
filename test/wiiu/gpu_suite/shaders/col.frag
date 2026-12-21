#version 450
layout(location = 0) in vec4 vColor;
layout(location = 0) out vec4 outColor;
layout(set = 3, binding = 0) uniform Tint { vec4 tint; };
void main() {
    outColor = vColor * tint;
}
