#version 450
#extension GL_EXT_samplerless_texture_functions : require
// Read-only storage texture: one texel per 16-pixel bar, read without a sampler.
layout(set = 2, binding = 0) uniform texture2D st;
layout(location = 0) out vec4 outColor;
void main() { outColor = texelFetch(st, ivec2(int(gl_FragCoord.x) / 16, 0), 0); }
