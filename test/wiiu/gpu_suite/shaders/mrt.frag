#version 450
layout(location = 0) in vec4 vColor;
layout(location = 0) out vec4 outColor0;
layout(location = 1) out vec4 outColor1;
layout(set = 3, binding = 0) uniform Tint { vec4 tint; };
void main() {
    outColor0 = vColor * tint;
    outColor1 = vec4(1.0 - vColor.rgb, 1.0);
}
