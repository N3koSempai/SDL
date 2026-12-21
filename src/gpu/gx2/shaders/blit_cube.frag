#version 450
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 2, binding = 0) uniform samplerCube tex0;
layout(set = 3, binding = 0) uniform Coord { vec4 p; };
void main() {
    float u = vUV.x * 2.0 - 1.0;
    float v = vUV.y * 2.0 - 1.0;
    int f = int(p.x + 0.5);
    vec3 d;
    if (f == 0) d = vec3(1.0, -v, -u);
    else if (f == 1) d = vec3(-1.0, -v, u);
    else if (f == 2) d = vec3(u, 1.0, v);
    else if (f == 3) d = vec3(u, -1.0, -v);
    else if (f == 4) d = vec3(u, -v, 1.0);
    else d = vec3(-u, -v, -1.0);
    outColor = texture(tex0, d);
}
