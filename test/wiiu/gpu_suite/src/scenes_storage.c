/* Read-only storage buffers and textures in graphics shaders (included by scenes.c).
 *
 * HARDWARE ONLY: Cemu does not execute a buffer fetch from a pixel or vertex shader, so there the tests that read a
 * storage buffer are reported as skipped. The shaders need the "wiiu" branch of lousyphreak/CafeGLSL (build_shaders.sh).
 */
#include "pull_gsh.h"
#include "bars_gsh.h"
#include "fetch_gsh.h"
#include "mixed_gsh.h"

#define HW_ONLY "hardware only: Cemu does not fetch from storage buffers"

static const float kBars[8][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 0}, {0, 1, 1}, {1, 0, 1}, {1, 1, 1}, {0.5f, 0.5f, 0.5f}};

static SDL_GPUShader *st_shader(const unsigned char *code, size_t len, SDL_GPUShaderStage stage, Uint32 nsamp, Uint32 nstex, Uint32 nsbuf)
{
    SDL_GPUShaderCreateInfo si;
    SDL_zero(si);
    si.code = code;
    si.code_size = len;
    si.entrypoint = "main";
    si.format = SDL_GPU_SHADERFORMAT_PRIVATE;
    si.stage = stage;
    si.num_samplers = nsamp;
    si.num_storage_textures = nstex;
    si.num_storage_buffers = nsbuf;
    SDL_GPUShader *s = SDL_CreateGPUShader(S.dev, &si);
    if (!s) {
        fail("CreateShader: %s", SDL_GetError());
    }
    return s;
}

/* Full-screen or vertex-pulling pipeline: no vertex buffers. Releases the shaders. */
static SDL_GPUGraphicsPipeline *st_pipe(SDL_GPUShader *vs, SDL_GPUShader *fs)
{
    SDL_GPUGraphicsPipeline *p = NULL;
    if (vs && fs) {
        SDL_GPUColorTargetDescription cd;
        SDL_zero(cd);
        cd.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        SDL_GPUGraphicsPipelineCreateInfo pi;
        SDL_zero(pi);
        pi.vertex_shader = vs;
        pi.fragment_shader = fs;
        pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pi.rasterizer_state.enable_depth_clip = true;
        pi.target_info.color_target_descriptions = &cd;
        pi.target_info.num_color_targets = 1;
        p = SDL_CreateGPUGraphicsPipeline(S.dev, &pi);
        if (!p) {
            fail("CreatePipeline: %s", SDL_GetError());
        }
    }
    if (vs) {
        SDL_ReleaseGPUShader(S.dev, vs);
    }
    if (fs) {
        SDL_ReleaseGPUShader(S.dev, fs);
    }
    return p;
}

static void st_upload(SDL_GPUBuffer *b, const void *data, Uint32 size)
{
    SDL_GPUTransferBufferCreateInfo ti;
    SDL_zero(ti);
    ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    ti.size = size;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(S.dev, &ti);
    SDL_memcpy(SDL_MapGPUTransferBuffer(S.dev, tb, false), data, size);
    SDL_UnmapGPUTransferBuffer(S.dev, tb);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTransferBufferLocation src = {tb, 0};
    SDL_GPUBufferRegion dst = {b, 0, size};
    SDL_UploadToGPUBuffer(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    submit_wait(cb);
    SDL_ReleaseGPUTransferBuffer(S.dev, tb);
}

/* The 8 bars of 16 pixels, in order or reversed. */
static void st_check_bars(SDL_GPUTexture *rt, bool reversed)
{
    Uint8 *img = download_rt(rt, RT_W, RT_H);
    CK(img != NULL, "no download");
    if (!img) {
        return;
    }
    for (int bar = 0; bar < 8; bar++) {
        const float *c = kBars[reversed ? 7 - bar : bar];
        const int r = (int)(c[0] * 255 + 0.5f), g = (int)(c[1] * 255 + 0.5f), b = (int)(c[2] * 255 + 0.5f);
        if (!near_px(img, RT_W, bar * 16 + 8, 64, r, g, b, 3)) {
            int gr, gg, gb, ga;
            px_get(img, RT_W, bar * 16 + 8, 64, &gr, &gg, &gb, &ga);
            fail("bar %d: got (%d,%d,%d), expected (%d,%d,%d)", bar, gr, gg, gb, r, g, b);
        }
    }
    SDL_free(img);
}

/* One full-screen draw with a fragment storage buffer. */
static SDL_GPUTexture *st_draw_table(SDL_GPUGraphicsPipeline *p, SDL_GPUBuffer *table)
{
    SDL_GPUTexture *rt = mk_rt(RT_W, RT_H, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPURenderPass *rp = begin_pass(cb, rt, CLEAR_R, CLEAR_G, CLEAR_B, 1);
    SDL_BindGPUGraphicsPipeline(rp, p);
    SDL_BindGPUFragmentStorageBuffers(rp, 0, &table, 1);
    SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
    SDL_EndGPURenderPass(rp);
    submit_wait(cb);
    return rt;
}

static void sc_storage(void)
{
    /* vertex positions from a storage buffer: a triangle that covers the whole target */
    begin_test("S50 STORAGE BUFFER VERTEX PULL");
    {
        static const float tri[6] = {-1, -1, 3, -1, -1, 3};
        SDL_GPUBuffer *pos = mk_buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, tri, sizeof(tri));
        SDL_GPUGraphicsPipeline *p = st_pipe(st_shader(pull_gsh, pull_gsh_len, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 1),
                                             st_shader(pull_gsh, pull_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, 0));
        if (pos && p) {
            SDL_GPUTexture *rt = mk_rt(RT_W, RT_H, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
            SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
            SDL_GPURenderPass *rp = begin_pass(cb, rt, CLEAR_R, CLEAR_G, CLEAR_B, 1);
            SDL_BindGPUGraphicsPipeline(rp, p);
            SDL_BindGPUVertexStorageBuffers(rp, 0, &pos, 1);
            SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
            SDL_EndGPURenderPass(rp);
            submit_wait(cb);
            if (g_no_readback) {
                skip(HW_ONLY);
            } else {
                Uint8 *img = download_rt(rt, RT_W, RT_H);
                CK(img != NULL, "no download");
                if (img) {
                    CK(near_px(img, RT_W, 64, 64, 255, 0, 0, 3) && near_px(img, RT_W, 3, 3, 255, 0, 0, 3) &&
                       near_px(img, RT_W, 124, 124, 255, 0, 0, 3), "the triangle from the storage buffer does not cover the target");
                    SDL_free(img);
                }
            }
            S.cur->thumb = rt;
        }
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(S.dev, p);
        }
        if (pos) {
            SDL_ReleaseGPUBuffer(S.dev, pos);
        }
    }

    /* a table read by the fragment shader, then uploaded again */
    SDL_GPUBuffer *table = mk_buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, kBars, sizeof(kBars));
    for (int pass = 0; pass < 2; pass++) {
        begin_test(pass == 0 ? "S51 STORAGE BUFFER FRAGMENT" : "S52 STORAGE BUFFER UPDATED");
        SDL_GPUGraphicsPipeline *p = st_pipe(st_shader(bars_gsh, bars_gsh_len, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0),
                                             st_shader(bars_gsh, bars_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, 1));
        if (!table || !p) {
            continue;
        }
        if (pass == 1) {
            float rev[8][3];
            for (int i = 0; i < 8; i++) {
                SDL_memcpy(rev[i], kBars[7 - i], sizeof(rev[i]));
            }
            st_upload(table, rev, sizeof(rev));
        }
        SDL_GPUTexture *rt = st_draw_table(p, table);
        if (g_no_readback) {
            skip(HW_ONLY);
        } else {
            st_check_bars(rt, pass == 1);
        }
        S.cur->thumb = rt;
        SDL_ReleaseGPUGraphicsPipeline(S.dev, p);
    }
    if (table) {
        SDL_ReleaseGPUBuffer(S.dev, table);
    }

    /* storage texture, alone and after a pipeline that left samplers bound in the same pass */
    Uint8 texels[8][4];
    for (int i = 0; i < 8; i++) {
        texels[i][0] = (Uint8)(kBars[i][0] * 255 + 0.5f);
        texels[i][1] = (Uint8)(kBars[i][1] * 255 + 0.5f);
        texels[i][2] = (Uint8)(kBars[i][2] * 255 + 0.5f);
        texels[i][3] = 255;
    }
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ti.usage = SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ;
    ti.width = 8;
    ti.height = 1;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    SDL_GPUTexture *st = SDL_CreateGPUTexture(S.dev, &ti);
    if (st) {
        SDL_GPUTransferBufferCreateInfo tbi = {SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, sizeof(texels), 0};
        SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(S.dev, &tbi);
        SDL_memcpy(SDL_MapGPUTransferBuffer(S.dev, tb, false), texels, sizeof(texels));
        SDL_UnmapGPUTransferBuffer(S.dev, tb);
        SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
        SDL_GPUTextureTransferInfo src = {tb, 0, 0, 0};
        SDL_GPUTextureRegion dst = {st, 0, 0, 0, 0, 0, 8, 1, 1};
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
        SDL_EndGPUCopyPass(cp);
        submit_wait(cb);
        SDL_ReleaseGPUTransferBuffer(S.dev, tb);
    }

    static const Uint8 orange[4] = {255, 128, 64, 255};
    static const float tint[3] = {1.0f, 0.5f, 1.0f};
    SDL_GPUTexture *tex = mk_tex(1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, orange, sizeof(orange));
    SDL_GPUBuffer *tintbuf = mk_buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, tint, sizeof(tint));
    SDL_GPUTextureSamplerBinding sb = {tex, g_samp_nearest};

    for (int after_sampler = 0; after_sampler < 2; after_sampler++) {
        begin_test(after_sampler ? "S54 STORAGE TEXTURE AFTER A SAMPLER" : "S53 STORAGE TEXTURE");
        SDL_GPUGraphicsPipeline *p = st_pipe(st_shader(fetch_gsh, fetch_gsh_len, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0),
                                             st_shader(fetch_gsh, fetch_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 1, 0));
        SDL_GPUGraphicsPipeline *pm = !after_sampler ? NULL :
            st_pipe(st_shader(mixed_gsh, mixed_gsh_len, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0),
                    st_shader(mixed_gsh, mixed_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1));
        if (p && st && (!after_sampler || (pm && tex && tintbuf))) {
            SDL_GPUTexture *rt = mk_rt(RT_W, RT_H, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
            SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
            SDL_GPURenderPass *rp = begin_pass(cb, rt, CLEAR_R, CLEAR_G, CLEAR_B, 1);
            if (after_sampler) {   /* leaves a sampler bound in slot 0, the slot of the next shader's storage texture */
                SDL_BindGPUGraphicsPipeline(rp, pm);
                SDL_BindGPUFragmentSamplers(rp, 0, &sb, 1);
                SDL_BindGPUFragmentStorageBuffers(rp, 0, &tintbuf, 1);
                SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
            }
            SDL_BindGPUGraphicsPipeline(rp, p);
            SDL_BindGPUFragmentStorageTextures(rp, 0, &st, 1);
            SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
            SDL_EndGPURenderPass(rp);
            submit_wait(cb);
            if (g_no_readback) {
                skip("no render target readback");
            } else {
                st_check_bars(rt, false);
            }
            S.cur->thumb = rt;
        }
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(S.dev, p);
        }
        if (pm) {
            SDL_ReleaseGPUGraphicsPipeline(S.dev, pm);
        }
    }

    /* upload, download, compare: a plain copy, it works on Cemu too */
    begin_test("S55 STORAGE BUFFER READBACK");
    {
        Uint32 pat[256];
        for (Uint32 i = 0; i < 256; i++) {
            pat[i] = 0x9E3779B1u * (i + 1);
        }
        SDL_GPUBuffer *b = mk_buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, pat, sizeof(pat));
        SDL_GPUTransferBufferCreateInfo tbi = {SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(pat), 0};
        SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(S.dev, &tbi);
        if (b && tb) {
            SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
            SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
            SDL_GPUBufferRegion src = {b, 0, sizeof(pat)};
            SDL_GPUTransferBufferLocation dst = {tb, 0};
            SDL_DownloadFromGPUBuffer(cp, &src, &dst);
            SDL_EndGPUCopyPass(cp);
            submit_wait(cb);
            const void *p = SDL_MapGPUTransferBuffer(S.dev, tb, false);
            CK(p && SDL_memcmp(p, pat, sizeof(pat)) == 0, "the downloaded bytes differ");
            SDL_UnmapGPUTransferBuffer(S.dev, tb);
        }
        SDL_ReleaseGPUTransferBuffer(S.dev, tb);
        SDL_ReleaseGPUBuffer(S.dev, b);
    }

    /* a sampler (binding 0) and a storage buffer (binding 1) in the same stage */
    begin_test("S56 SAMPLER AND STORAGE BUFFER");
    {
        SDL_GPUGraphicsPipeline *p = st_pipe(st_shader(mixed_gsh, mixed_gsh_len, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0),
                                             st_shader(mixed_gsh, mixed_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1));
        if (p && tex && tintbuf) {
            SDL_GPUTexture *rt = mk_rt(RT_W, RT_H, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
            SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
            SDL_GPURenderPass *rp = begin_pass(cb, rt, CLEAR_R, CLEAR_G, CLEAR_B, 1);
            SDL_BindGPUGraphicsPipeline(rp, p);
            SDL_BindGPUFragmentSamplers(rp, 0, &sb, 1);
            SDL_BindGPUFragmentStorageBuffers(rp, 0, &tintbuf, 1);   /* storage slot 0 = GLSL binding 1 */
            SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
            SDL_EndGPURenderPass(rp);
            submit_wait(cb);
            if (g_no_readback) {
                skip(HW_ONLY);
            } else {
                Uint8 *img = download_rt(rt, RT_W, RT_H);
                CK(img != NULL, "no download");
                if (img) {
                    CK(near_px(img, RT_W, 64, 64, 255, 64, 64, 3), "sampler and storage buffer do not resolve to different units");
                    SDL_free(img);
                }
            }
            S.cur->thumb = rt;
        }
        if (p) {
            SDL_ReleaseGPUGraphicsPipeline(S.dev, p);
        }
    }

    if (st) {
        SDL_ReleaseGPUTexture(S.dev, st);
    }
    if (tex) {
        SDL_ReleaseGPUTexture(S.dev, tex);
    }
    if (tintbuf) {
        SDL_ReleaseGPUBuffer(S.dev, tintbuf);
    }
}
