#version 450
// Full-screen triangle from the vertex index (no vertex buffer).
void main()
{
    float x = (gl_VertexIndex == 1) ? 3.0 : -1.0;
    float y = (gl_VertexIndex == 2) ? 3.0 : -1.0;
    gl_Position = vec4(x, y, 0.5, 1.0);
}
