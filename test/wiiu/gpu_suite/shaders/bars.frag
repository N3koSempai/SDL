#version 450
// The colour of each 16-pixel bar comes from a read-only storage buffer (fragment stage, set 2, binding 0).
layout(std430, set = 2, binding = 0) readonly buffer Table { float c[]; };
layout(location = 0) out vec4 outColor;
void main()
{
    int b = int(gl_FragCoord.x) / 16;
    outColor = vec4(c[3 * b], c[3 * b + 1], c[3 * b + 2], 1.0);
}
