# Wii U shader tools

The GX2 backend of SDL_gpu only accepts `SDL_GPU_SHADERFORMAT_PRIVATE`: `.gsh` files compiled on your PC.
These tools make them. They are not needed to build SDL.

## wiiu-shaderc

```sh
build-scripts/wiiu/wiiu-shaderc -vs my.vert -fs my.frag -o my.gsh              # GLSL 450
build-scripts/wiiu/wiiu-shaderc -vs my.vert.hlsl -fs my.frag.hlsl -o my.gsh    # HLSL
build-scripts/wiiu/wiiu-shaderc -vs a.vert.spv -fs b.frag.spv -o ab.gsh        # SPIR-V
```

One `.gsh` holds both stages: create the two SDL_gpu shaders from the same bytes. Shaders follow SDL_gpu's own
conventions (resource sets as for SPIR-V, clip space +Y up). OpenGL-style GLSL is translated by `gl2sdlgpu.py`.
See `wiiu-shaderc -h` for all the options.

Requirements (not included): `glslangValidator`, `spirv-val` and `spirv-dis` on the `PATH`; SPIRV-Cross
(`spirv-cross` on the `PATH`, or `SPIRVCROSS=`); CafeGLSL's `glslcompiler`
(<https://github.com/Exzap/CafeGLSL>, on the `PATH` or `GLSLCOMPILER=`).

## Read-only storage buffers

The CafeGLSL release does not accept storage buffers. They need the `wiiu` branch of
<https://github.com/lousyphreak/CafeGLSL>:

```sh
build-scripts/wiiu/build-cafeglsl-wiiu.sh
export GLSLCOMPILER=$PWD/workspace/cafeglsl-wiiu/repo/build-host/cafecompiler/glslcompiler
build-scripts/wiiu/wiiu-shaderc --storage -vs my.vert -fs my.frag -o my.gsh
```
