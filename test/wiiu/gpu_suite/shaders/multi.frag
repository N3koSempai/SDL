#version 450
layout(location = 0) in vec4 vColor;
layout(location = 0) out vec4 outColor;
layout(set = 3, binding = 0) uniform TintC { vec4 tint; };
layout(set = 3, binding = 1) uniform OffD { vec4 off; };
void main() {
    outColor = vColor * tint + off;
}
