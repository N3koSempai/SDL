/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

/* Compute of the SDL_gpu -> GX2 driver. Compiled inside gx2_driver.c (single translation unit, after gx2_render.c).
 *
 * Shaders are .gsh files with a compute shader (GFD blocks 14 and 15), built with CompileComputeShader of the "wiiu" branch of
 * lousyphreak/CafeGLSL. Bindings are numbered in one sequence, in SDL_gpu's order: samplers, read-only storage textures,
 * read-only storage buffers, read-write storage textures, read-write storage buffers. Uniform blocks are numbered apart (block 15 belongs to the compiler, and 14 to the constant arrays).
 *
 * The GPU has a single export region for everything a kernel writes, and it writes there in little-endian order, while buffers
 * hold the CPU's big-endian order. So for each dispatch every writable buffer is copied into its range of the export region and
 * back afterwards, swapping bytes with the command processor's DMA. A buffer bound with `cycle` skips the first copy.
 *
 * Storage textures can be written, not read in the same kernel. The export region range is laid out as a linear surface (both are
 * little-endian, so no byte swap) and copied to the texture by the GPU. Formats whose texels are whole 32-bit words.
 *
 * Indirect dispatches are in gx2_device.c, with the indirect draws.
 *
 * Not implemented: simultaneous read-write of storage textures. */

#define GX2D_LAYOUT_BLOCK      15     /* uniform block with the compiler's resource layout table */
#define GX2D_LAYOUT_SIZE       512    /* 16 bindings x 8 words */
#define GX2D_MAX_RESOURCES     16
#define GX2D_EXPORT_ALIGN      256u
#define GX2D_DMA_CHUNK         (1u << 20)
#define GX2D_DMA_SWAP_8IN32    (2u << 24)   /* destination swap of PM4 CP_DMA */

struct GX2DComputePipeline
{
    ComputePipelineCommonHeader common;   /* MUST be the first field */
    void *header;                         /* relocated GFD header block: a GX2ComputeShader */
    void *program;
    GX2DConstants constants;
};

/* ---------- pipelines ---------- */

static void FreeComputePipeline(GX2DRenderer *r, void *x)
{
    struct GX2DComputePipeline *p = (struct GX2DComputePipeline *)x;
    (void)r;
    GX2D_Free(p->header);
    GX2D_Free(p->program);
    GX2D_Free(p->constants.data);
    SDL_free(p);
}

static SDL_GPUComputePipeline *GX2D_CreateComputePipeline(SDL_GPURenderer *driverData, const SDL_GPUComputePipelineCreateInfo *ci)
{
    GX2DRenderer *r = (GX2DRenderer *)driverData;
    if (ci->format != SDL_GPU_SHADERFORMAT_PRIVATE) {
        SDL_SetError("SDL_gpu/GX2: the shader format must be SDL_GPU_SHADERFORMAT_PRIVATE (.gsh from CafeGLSL)");
        return NULL;
    }
    if (ci->num_samplers + ci->num_readonly_storage_textures + ci->num_readonly_storage_buffers +
            ci->num_readwrite_storage_textures + ci->num_readwrite_storage_buffers > GX2D_MAX_RESOURCES ||
        ci->num_uniform_buffers > GX2D_MAX_STAGE_UBO) {
        GX2D_UNSUPPORTED("more than 16 resources in a compute pipeline");
        return NULL;
    }
    const void *file = ci->code;
    if (GFDGetComputeShaderCount(file) < 1) {
        SDL_SetError("SDL_gpu/GX2: not a .gsh with a compute shader");
        return NULL;
    }
    const uint32_t header_size = GFDGetComputeShaderHeaderSize(0, file), program_size = GFDGetComputeShaderProgramSize(0, file);
    struct GX2DComputePipeline *p = (struct GX2DComputePipeline *)SDL_calloc(1, sizeof(*p));
    if (p) {
        p->header = GX2D_Alloc(header_size, 0x40);
        p->program = GX2D_Alloc(program_size, GX2_SHADER_PROGRAM_ALIGNMENT);
    }
    if (!p || !p->header || !p->program) {
        if (p) {
            FreeComputePipeline(r, p);
        }
        SDL_SetError("SDL_gpu/GX2: out of memory for a compute shader");
        return NULL;
    }
    GX2ComputeShader *cs = (GX2ComputeShader *)p->header;
    if (!GFDGetComputeShader(cs, p->program, 0, file)) {
        SDL_SetError("SDL_gpu/GX2: could not read the compute shader from the .gsh (%s)", GFDGetLastErrorString());
        FreeComputePipeline(r, p);
        return NULL;
    }
    DCFlushRange(p->program, program_size);
    GX2D_Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, p->program, program_size);
    if (!BuildConstantBlock(&p->constants, cs->uniformBlocks, cs->uniformBlockCount, cs->initialValues, cs->initialValueCount)) {
        FreeComputePipeline(r, p);
        SDL_SetError("SDL_gpu/GX2: out of memory for the constants of the compute shader");
        return NULL;
    }
    if (!GX2D_EnsureNullResources(r)) {
        FreeComputePipeline(r, p);
        SDL_SetError("SDL_gpu/GX2: out of memory for the null storage resources");
        return NULL;
    }
    p->common.numSamplers = ci->num_samplers;
    p->common.numReadonlyStorageTextures = ci->num_readonly_storage_textures;
    p->common.numReadonlyStorageBuffers = ci->num_readonly_storage_buffers;
    p->common.numReadWriteStorageTextures = ci->num_readwrite_storage_textures;
    p->common.numReadWriteStorageBuffers = ci->num_readwrite_storage_buffers;
    p->common.numUniformBuffers = ci->num_uniform_buffers;
    return (SDL_GPUComputePipeline *)p;
}

static void GX2D_ReleaseComputePipeline(SDL_GPURenderer *driverData, SDL_GPUComputePipeline *pipeline)
{
    GX2D_Defer((GX2DRenderer *)driverData, FreeComputePipeline, pipeline);
}

/* ---------- compute pass ---------- */

static void GX2D_BeginComputePass(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUStorageTextureReadWriteBinding *textures,
                                  Uint32 num_textures, const SDL_GPUStorageBufferReadWriteBinding *buffers, Uint32 num_buffers)
{
    GX2DCommandBuffer *cb = (GX2DCommandBuffer *)commandBuffer;
    cb->cpipeline = NULL;
    SDL_zero(cb->csamp);
    SDL_zero(cb->cstex);
    SDL_zero(cb->csbuf);
    SDL_zero(cb->crw);
    SDL_zero(cb->crw_discard);
    SDL_zero(cb->crwtex);
    for (Uint32 i = 0; i < num_textures && i < GX2D_MAX_STORAGE; i++) {
        cb->crwtex[i].tex = (GX2DTexture *)textures[i].texture;
        cb->crwtex[i].mip = textures[i].mip_level;
        cb->crwtex[i].layer = textures[i].layer;
        cb->crwtex[i].discard = textures[i].cycle;
    }
    for (Uint32 i = 0; i < num_buffers && i < GX2D_MAX_STORAGE; i++) {
        cb->crw[i] = (GX2DBuffer *)buffers[i].buffer;
        cb->crw_discard[i] = buffers[i].cycle;
    }
}

static void GX2D_BindComputePipeline(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUComputePipeline *pipeline)
{
    ((GX2DCommandBuffer *)commandBuffer)->cpipeline = (struct GX2DComputePipeline *)pipeline;
}

static void GX2D_BindComputeSamplers(SDL_GPUCommandBuffer *commandBuffer, Uint32 first, const SDL_GPUTextureSamplerBinding *b, Uint32 n)
{
    GX2DCommandBuffer *cb = (GX2DCommandBuffer *)commandBuffer;
    for (Uint32 i = 0; i < n && first + i < GX2D_MAX_SAMPLERS; i++) {
        cb->csamp[first + i] = b[i];
    }
}

static void GX2D_BindComputeStorageTextures(SDL_GPUCommandBuffer *commandBuffer, Uint32 first, SDL_GPUTexture *const *t, Uint32 n)
{
    GX2DCommandBuffer *cb = (GX2DCommandBuffer *)commandBuffer;
    for (Uint32 i = 0; i < n && first + i < GX2D_MAX_STORAGE; i++) {
        cb->cstex[first + i] = (GX2DTexture *)t[i];
    }
}

static void GX2D_BindComputeStorageBuffers(SDL_GPUCommandBuffer *commandBuffer, Uint32 first, SDL_GPUBuffer *const *b, Uint32 n)
{
    GX2DCommandBuffer *cb = (GX2DCommandBuffer *)commandBuffer;
    for (Uint32 i = 0; i < n && first + i < GX2D_MAX_STORAGE; i++) {
        cb->csbuf[first + i] = (GX2DBuffer *)b[i];
        if (cb->csbuf[first + i]) {
            TouchBuffer(cb, cb->csbuf[first + i]);
        }
    }
}

static void GX2D_PushComputeUniformData(SDL_GPUCommandBuffer *commandBuffer, Uint32 slot, const void *data, Uint32 len)
{
    GX2DCommandBuffer *cb = (GX2DCommandBuffer *)commandBuffer;
    const GX2ComputeShader *cs = cb->cpipeline ? (const GX2ComputeShader *)cb->cpipeline->header : NULL;
    PushUniformBlock(cb, cb->cubo, cs ? cs->uniformBlocks : NULL, cs ? cs->uniformBlockCount : 0, slot, data, len);
}

/* ---------- dispatch ---------- */

/* PM4 CP_DMA: memory to memory copy done by the command processor, which waits for it before going on (CP_SYNC). */
static void DmaCopy(void *dst, const void *src, Uint32 bytes)
{
    static __attribute__((aligned(64))) Uint32 packet[16];
    for (Uint32 done = 0; done < bytes; done += GX2D_DMA_CHUNK) {
        const Uint32 n = SDL_min(bytes - done, GX2D_DMA_CHUNK);
        packet[0] = 0xC0044100u;
        packet[1] = OSEffectiveToPhysical((uint32_t)(uintptr_t)((const Uint8 *)src + done));
        packet[2] = 0x80000000u;   /* CP_SYNC */
        packet[3] = OSEffectiveToPhysical((uint32_t)(uintptr_t)((Uint8 *)dst + done));
        packet[4] = 0;
        packet[5] = GX2D_DMA_SWAP_8IN32 | n;
        DCFlushRange(packet, 24);
        GX2CopyDisplayList(packet, 24);
    }
}

/* No CPU waits and no explicit GPU waits between the steps of a dispatch (checked on the console with
 * kernels of tens of milliseconds): the surface sync of the export buffer invalidate waits for the dispatch, CP_DMA is issued with
 * CP_SYNC and the surface syncs of the color buffer invalidates wait for the copies that draw. */

static bool EnsureExportRegion(GX2DRenderer *r, Uint32 size)
{
    if (size <= r->export_size) {
        return true;
    }
    size = (size + 0xFFFFu) & ~0xFFFFu;
    void *p = GX2D_Alloc(size, GX2D_EXPORT_ALIGN);
    if (!p) {
        return false;
    }
    if (r->export_region) {
        GX2D_Defer(r, FreeBufferData, r->export_region);
    }
    r->export_region = p;
    r->export_size = size;
    return true;
}

static void SetComputeTextureSlot(const GX2DRenderer *r, const GX2DTexture *t, const GX2Sampler *sampler, Uint32 unit,
                                  Uint32 *layout)
{
    const GX2Texture *tex = t && t->surface.image ? &t->tex : &r->null_texture;
    GX2D_Invalidate((GX2InvalidateMode)(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), tex->surface.image,
                    tex->surface.imageSize);
    GX2SetComputeTexture(tex, unit);
    GX2SetComputeSampler(sampler ? sampler : &r->storage_sampler, unit);
    /* dimensions, for the bounds checks of imageLoad */
    layout[unit * 8 + 4] = __builtin_bswap32(tex->surface.width);
    layout[unit * 8 + 5] = __builtin_bswap32(tex->surface.height);
    layout[unit * 8 + 6] = __builtin_bswap32(tex->surface.depth);
}

/* The linear surface that stands for a written texture inside the export region. Returns its size in bytes, or 0. */
static Uint32 StagingSurface(const GX2DTexture *t, Uint32 mip, GX2Surface *s)
{
    if (!t || !t->surface.image) {
        return 0;
    }
    SDL_zerop(s);
    s->dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s->width = SDL_max(1u, t->surface.width >> mip);
    s->height = SDL_max(1u, t->surface.height >> mip);
    s->depth = 1;
    s->mipLevels = 1;
    s->format = t->surface.format;
    s->aa = GX2_AA_MODE1X;
    s->use = (GX2SurfaceUse)(GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER);
    s->tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    GX2CalcSurfaceSizeAndAlignment(s);
    return s->alignment <= GX2D_EXPORT_ALIGN ? s->imageSize : 0;
}

static void GX2D_DispatchCompute(SDL_GPUCommandBuffer *commandBuffer, Uint32 x, Uint32 y, Uint32 z)
{
    GX2DCommandBuffer *cb = (GX2DCommandBuffer *)commandBuffer;
    GX2DRenderer *r = cb->r;
    struct GX2DComputePipeline *p = cb->cpipeline;
    if (!p || !x || !y || !z || !GX2D_GpuUsable()) {
        return;
    }
    const GX2ComputeShader *cs = (const GX2ComputeShader *)p->header;

    /* writable textures and buffers: a range of the export region each */
    const Uint32 nrwt = p->common.numReadWriteStorageTextures;
    GX2Surface staging[GX2D_MAX_STORAGE];
    Uint32 tbase[GX2D_MAX_STORAGE], tbytes[GX2D_MAX_STORAGE], tdwords[GX2D_MAX_STORAGE];
    Uint32 tslices[GX2D_MAX_STORAGE], tpitch[GX2D_MAX_STORAGE];   /* slices written and bytes from one to the next */
    const Uint32 nrw = p->common.numReadWriteStorageBuffers;
    Uint32 base[GX2D_MAX_STORAGE], bytes[GX2D_MAX_STORAGE], total = 0;
    for (Uint32 i = 0; i < nrwt; i++) {
        const GX2DTexture *t = cb->crwtex[i].tex;
        tbase[i] = total;
        tbytes[i] = StagingSurface(t, cb->crwtex[i].mip, &staging[i]);
        tdwords[i] = 0;
        tslices[i] = 1;
        tpitch[i] = (tbytes[i] + GX2D_EXPORT_ALIGN - 1u) & ~(GX2D_EXPORT_ALIGN - 1u);
        if (tbytes[i]) {
            /* a 3D texture is written as a whole volume, as in the other backends: its only layer is 0 */
            if (t->common.info.type == SDL_GPU_TEXTURETYPE_3D) {
                tslices[i] = SDL_max(1u, t->common.info.layer_count_or_depth >> cb->crwtex[i].mip);
                tbytes[i] = tpitch[i] * tslices[i];
            }
            GX2SurfaceFormat gf;
            bool depth, comp, srgb;
            Uint32 bpp = 0;
            int swp;
            uint32_t cm;
            GX2D_FormatInfo(t->common.info.format, &gf, &depth, &bpp, &comp, &swp, &cm, &srgb);
            tdwords[i] = bpp / 4u;
        }
        total += (tbytes[i] + GX2D_EXPORT_ALIGN - 1u) & ~(GX2D_EXPORT_ALIGN - 1u);
    }
    for (Uint32 i = 0; i < nrw; i++) {
        base[i] = total;
        bytes[i] = cb->crw[i] ? cb->crw[i]->size & ~3u : 0;
        total += (bytes[i] + GX2D_EXPORT_ALIGN - 1u) & ~(GX2D_EXPORT_ALIGN - 1u);
    }
    if (total && !EnsureExportRegion(r, total)) {
        SDL_LogError(SDL_LOG_CATEGORY_GPU, "SDL_gpu/GX2: out of memory for %u bytes of compute output", (unsigned)total);
        return;
    }
    Uint32 *layout = (Uint32 *)GX2D_RingAlloc(r, GX2D_LAYOUT_SIZE);
    GX2DispatchParams *params = (GX2DispatchParams *)GX2D_RingAlloc(r, sizeof(*params));
    if (!layout || !params) {
        return;
    }
    SDL_memset(layout, 0, GX2D_LAYOUT_SIZE);

    /* Required, not tidiness: a dispatch entered with another context state active after drawing loses most of its output,
     * and waiting for the GPU instead does not help. */
    GX2SetContextState(r->ctx);
    Uint8 *region = (Uint8 *)r->export_region;
    for (Uint32 i = 0; i < nrw; i++) {
        if (bytes[i] && !cb->crw_discard[i]) {
            DmaCopy(region + base[i], cb->crw[i]->data, bytes[i]);
        }
        cb->crw_discard[i] = false;   /* `cycle` applies to the first dispatch of the pass */
    }
    bool surfaces = false;
    for (Uint32 i = 0; i < nrwt; i++) {
        if (!tbytes[i]) {
            continue;
        }
        if (!cb->crwtex[i].discard) {
            for (Uint32 s = 0; s < tslices[i]; s++) {
                staging[i].image = region + tbase[i] + s * tpitch[i];
                GX2CopySurface(&cb->crwtex[i].tex->surface, cb->crwtex[i].mip, tslices[i] > 1 ? s : cb->crwtex[i].layer, &staging[i], 0, 0);
            }
            GX2D_Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER, region + tbase[i], tbytes[i]);
            surfaces = true;
        }
        cb->crwtex[i].discard = false;
    }
    if (surfaces) {
        GX2SetContextState(r->ctx);   /* GX2CopySurface draws */
    }
    GX2SetShaderMode(GX2_SHADER_MODE_COMPUTE_SHADER);
    GX2SetShaderExportBuffer(total ? region : NULL, total);
    GX2SetComputeShader(cs);

    Uint32 unit = 0;
    for (Uint32 k = 0; k < p->common.numSamplers; k++, unit++) {
        const GX2DSampler *s = (const GX2DSampler *)cb->csamp[k].sampler;
        SetComputeTextureSlot(r, (const GX2DTexture *)cb->csamp[k].texture, s ? &s->s : NULL, unit, layout);
    }
    for (Uint32 k = 0; k < p->common.numReadonlyStorageTextures; k++, unit++) {
        SetComputeTextureSlot(r, cb->cstex[k], NULL, unit, layout);
    }
    for (Uint32 k = 0; k < p->common.numReadonlyStorageBuffers; k++, unit++) {
        GX2DBuffer *b = cb->csbuf[k];
        if (b) {
            TouchBuffer(cb, b);
            b->compute_read_epoch = r->submit_epoch + 1;
        }
        const void *data = r->null_buffer;
        Uint32 size = GX2D_NULL_BUFFER_SIZE - GX2D_FETCH_SLACK;
        if (b && (b->size & ~3u)) {
            data = b->data;
            size = b->size & ~3u;
            layout[unit * 8 + 1] = __builtin_bswap32(size / 4);
        } else {
            WarnUnboundStorage(r);
        }
        GX2D_Invalidate(GX2_INVALIDATE_MODE_TEXTURE, (void *)data, size);
        /* CafeGLSL wants the fetch format of the widest vector the kernel loads, which the .gsh does not record: four words
         * serve every width. The range is extended so that such a fetch of the last words is not out of bounds. */
        EmitStorageBuffer(data, size + GX2D_FETCH_SLACK - 4u, GX2D_FETCH_32_32_32_32, unit, true);
    }
    for (Uint32 i = 0; i < nrwt; i++, unit++) {
        if (!tbytes[i]) {
            continue;   /* size 0: the writes are dropped */
        }
        const Uint32 row = staging[i].pitch * tdwords[i];
        layout[unit * 8 + 0] = __builtin_bswap32(tbase[i] / 4);
        layout[unit * 8 + 1] = __builtin_bswap32(tbytes[i] / 4);
        layout[unit * 8 + 2] = __builtin_bswap32(row);
        layout[unit * 8 + 3] = __builtin_bswap32(tslices[i] > 1 ? tpitch[i] / 4 : row * staging[i].height);
        layout[unit * 8 + 4] = __builtin_bswap32(staging[i].width);
        layout[unit * 8 + 5] = __builtin_bswap32(staging[i].height);
        layout[unit * 8 + 6] = __builtin_bswap32(tslices[i]);
    }
    for (Uint32 i = 0; i < nrw; i++, unit++) {
        layout[unit * 8 + 0] = __builtin_bswap32(base[i] / 4);
        layout[unit * 8 + 1] = __builtin_bswap32(bytes[i] / 4);
    }

    GX2D_Invalidate((GX2InvalidateMode)(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_UNIFORM_BLOCK), layout, GX2D_LAYOUT_SIZE);
    GX2SetComputeUniformBlock(GX2D_LAYOUT_BLOCK, GX2D_LAYOUT_SIZE, layout);
    for (uint32_t i = 0; i < cs->uniformBlockCount; i++) {
        const uint32_t slot = cs->uniformBlocks[i].offset;
        if (slot < GX2D_MAX_STAGE_UBO && cb->cubo[slot].ptr) {
            GX2SetComputeUniformBlock(slot, cb->cubo[slot].size, cb->cubo[slot].ptr);
        }
    }
    if (p->constants.data) {   /* after the application's: an unpatched compiler puts this block in slot 0 */
        GX2SetComputeUniformBlock(p->constants.slot, p->constants.size, p->constants.data);
    }

    /* the hardware launches waves of 64 lanes: larger work groups take several */
    const Uint32 lanes = cs->workGroupSizeX * cs->workGroupSizeY * cs->workGroupSizeZ;
    params->groupCountX = x * ((lanes + 63u) / 64u);
    params->groupCountY = y;
    params->groupCountZ = z;
    params->padding = 0;
    /* the shader reads the dispatch parameters through the texture cache */
    GX2D_Invalidate((GX2InvalidateMode)(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_TEXTURE), params, sizeof(*params));
    GX2DispatchCompute(params);

    if (total) {
        GX2D_Invalidate(GX2_INVALIDATE_MODE_EXPORT_BUFFER, region, total);   /* also the barrier for the copies below */
    }
    GX2SetShaderExportBuffer(NULL, 0);
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_BLOCK);
    GX2SetContextState(r->ctx);   /* not enough for drawing: the next render pass sets everything again */

    surfaces = false;
    for (Uint32 i = 0; i < nrwt; i++) {
        if (!tbytes[i]) {
            continue;
        }
        GX2DTexture *t = cb->crwtex[i].tex;
        GX2D_Invalidate(GX2_INVALIDATE_MODE_TEXTURE, region + tbase[i], tbytes[i]);
        for (Uint32 s = 0; s < tslices[i]; s++) {
            staging[i].image = region + tbase[i] + s * tpitch[i];
            GX2CopySurface(&staging[i], 0, 0, &t->surface, cb->crwtex[i].mip, tslices[i] > 1 ? s : cb->crwtex[i].layer);
        }
        GX2D_Invalidate((GX2InvalidateMode)(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), t->surface.image,
                        t->surface.imageSize);
        if (t->surface.mipmaps) {   /* MarkTexDirty skips a texture it already has */
            GX2D_Invalidate((GX2InvalidateMode)(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), t->surface.mipmaps,
                            t->surface.mipmapSize);
        }
        MarkTexDirty(cb, t);
        surfaces = true;
    }
    if (surfaces) {
        GX2SetContextState(r->ctx);
    }

    for (Uint32 i = 0; i < nrw; i++) {
        GX2DBuffer *b = cb->crw[i];
        if (!bytes[i]) {
            continue;
        }
        DCFlushRange(b->data, bytes[i]);   /* no dirty line of the CPU may land on top of the copy */
        DmaCopy(b->data, region + base[i], bytes[i]);
        TouchBuffer(cb, b);
        b->gpu_written = true;   /* the CPU waits only if it touches the buffer */
    }
    for (Uint32 i = 0; i < nrw; i++) {
        GX2DBuffer *b = cb->crw[i];
        if (!bytes[i]) {
            continue;
        }
        GX2D_Invalidate((GX2InvalidateMode)(GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), b->data, bytes[i]);
    }
}

static void GX2D_EndComputePass(SDL_GPUCommandBuffer *commandBuffer)
{
    ((GX2DCommandBuffer *)commandBuffer)->cpipeline = NULL;
}
