#version 450
// Vertex pulling: the positions come from a read-only storage buffer (vertex stage, set 0, binding 0).
layout(std430, set = 0, binding = 0) readonly buffer Verts { float v[]; };
void main()
{
    int i = gl_VertexIndex;
    gl_Position = vec4(v[2 * i], v[2 * i + 1], 0.5, 1.0);
}
