/* Extra scenes: Blit, generated mipmaps, partial regions and array/3D/cube textures.
 * Included at the end of scenes.c (it shares its static helpers). */
#include "arr_gsh.h"
#include "vol_gsh.h"
#include "cube_gsh.h"
#include "cubedir_gsh.h"

static SDL_GPUShader *g_arr_fs, *g_vol_fs, *g_cube_fs, *g_cubedir_fs;

static void ext_init(void)
{
    g_arr_fs = mk_shader(arr_gsh, arr_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    g_vol_fs = mk_shader(vol_gsh, vol_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    g_cube_fs = mk_shader(cube_gsh, cube_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    g_cubedir_fs = mk_shader(cubedir_gsh, cubedir_gsh_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
}

#define CKPX(img, w, x, y, r, g, b, tol, what)                                                        \
    do {                                                                                              \
        if (!near_px(img, w, x, y, r, g, b, tol)) {                                                   \
            int _r, _g, _b, _a;                                                                       \
            px_get(img, w, x, y, &_r, &_g, &_b, &_a);                                                 \
            fail("%s at (%d,%d): got (%d,%d,%d), expected (%d,%d,%d)", what, x, y, _r, _g, _b, r, g, b); \
        }                                                                                             \
    } while (0)

/* Downloads an RGBA8 rectangle from one level of a texture. is_rt: skipped on emulators without render target readback. */
static Uint8 *dl_tex(SDL_GPUTexture *t, Uint32 mip, Uint32 x, Uint32 y, Uint32 w, Uint32 h, bool is_rt)
{
    SDL_GPUTransferBufferCreateInfo tbi;
    SDL_zero(tbi);
    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    tbi.size = w * h * 4;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(S.dev, &tbi);
    if (!tb) {
        fail("CreateTransferBuffer(download): %s", SDL_GetError());
        return NULL;
    }
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTextureRegion src;
    SDL_zero(src);
    src.texture = t;
    src.mip_level = mip;
    src.x = x;
    src.y = y;
    src.w = w;
    src.h = h;
    src.d = 1;
    SDL_GPUTextureTransferInfo dst = {tb, 0, w, h};
    SDL_DownloadFromGPUTexture(cp, &src, &dst);
    SDL_EndGPUCopyPass(cp);
    submit_wait(cb);
    Uint8 *out = (Uint8 *)SDL_malloc(w * h * 4);
    void *p = SDL_MapGPUTransferBuffer(S.dev, tb, false);
    if (out && p) {
        SDL_memcpy(out, p, w * h * 4);
    }
    SDL_UnmapGPUTransferBuffer(S.dev, tb);
    SDL_ReleaseGPUTransferBuffer(S.dev, tb);
    if (out && is_rt && g_no_readback) {
        skip("no render target readback on this emulator (checked with the thumbnail)");
        SDL_free(out);
        return NULL;
    }
    return out;
}

/* Uploads data to a region of a texture (any mip/layer/z). ppr/rpl: pitch of the source in texels/rows (0 = tightly packed). */
static void up_region(SDL_GPUTexture *t, Uint32 mip, Uint32 layer, Uint32 z, Uint32 x, Uint32 y, Uint32 w, Uint32 h, Uint32 d,
                      const void *data, Uint32 bytes, Uint32 ppr, Uint32 rpl)
{
    SDL_GPUTransferBufferCreateInfo tbi;
    SDL_zero(tbi);
    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbi.size = bytes;
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(S.dev, &tbi);
    void *p = tb ? SDL_MapGPUTransferBuffer(S.dev, tb, false) : NULL;
    if (!p) {
        fail("upload transfer buffer: %s", SDL_GetError());
        return;
    }
    SDL_memcpy(p, data, bytes);
    SDL_UnmapGPUTransferBuffer(S.dev, tb);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTextureTransferInfo src = {tb, 0, ppr, rpl};
    SDL_GPUTextureRegion dst;
    SDL_zero(dst);
    dst.texture = t;
    dst.mip_level = mip;
    dst.layer = layer;
    dst.z = z;
    dst.x = x;
    dst.y = y;
    dst.w = w;
    dst.h = h;
    dst.d = d;
    SDL_UploadToGPUTexture(cp, &src, &dst, false);
    SDL_EndGPUCopyPass(cp);
    submit_wait(cb);
    SDL_ReleaseGPUTransferBuffer(S.dev, tb);
}

static SDL_GPUTexture *mk_tex_ex(SDL_GPUTextureType type, Uint32 w, Uint32 h, Uint32 layers_or_depth, Uint32 levels,
                                 SDL_GPUTextureUsageFlags usage)
{
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = type;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ti.usage = usage;
    ti.width = w;
    ti.height = h;
    ti.layer_count_or_depth = layers_or_depth;
    ti.num_levels = levels;
    ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(S.dev, &ti);
    if (!t) {
        fail("CreateTexture(type %d): %s", (int)type, SDL_GetError());
    }
    return t;
}

static void fill_rgba(Uint8 *d, Uint32 n, int r, int g, int b)
{
    for (Uint32 i = 0; i < n; i++) {
        d[i * 4] = (Uint8)r;
        d[i * 4 + 1] = (Uint8)g;
        d[i * 4 + 2] = (Uint8)b;
        d[i * 4 + 3] = 255;
    }
}

/* 4-quadrant pattern: top-left red, top-right green, bottom-left blue, bottom-right yellow */
static void quad_pattern(Uint8 *d, Uint32 n)
{
    for (Uint32 y = 0; y < n; y++) {
        for (Uint32 x = 0; x < n; x++) {
            Uint8 *p = d + (y * n + x) * 4;
            bool right = x >= n / 2, bottom = y >= n / 2;
            p[0] = (Uint8)((!right && !bottom) || (right && bottom) ? 255 : 0);
            p[1] = (Uint8)((right && !bottom) || (right && bottom) ? 255 : 0);
            p[2] = (Uint8)(!right && bottom ? 255 : 0);
            p[3] = 255;
        }
    }
}

/* Draws a texture (any sampler already bound through `bind`) as a thumbnail into a new render target. */
static SDL_GPUTexture *thumb_of_tex(SDL_GPUTexture *tex, Uint32 w, Uint32 h)
{
    SDL_GPUGraphicsPipeline *p = tex_pipe(g_tex_fs, false);
    VtxTex v[6];
    tex_quad_verts(v, -1, -1, 1, 1, 0, 0, 1, 1);
    SDL_GPUBuffer *vb = mk_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, v, sizeof(v));
    SDL_GPUTexture *rt = mk_rt(w, h, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
    if (!p || !vb || !rt) {
        return rt;
    }
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPURenderPass *rp = begin_pass(cb, rt, 0, 0, 0, 1);
    SDL_BindGPUGraphicsPipeline(rp, p);
    SDL_GPUBufferBinding b = {vb, 0};
    SDL_BindGPUVertexBuffers(rp, 0, &b, 1);
    SDL_GPUTextureSamplerBinding tb = {tex, g_samp_nearest};
    SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
    push_mvp(cb, 0, 0, 1, 1);
    push_tint(cb, 1, 1, 1, 1);
    SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
    SDL_EndGPURenderPass(rp);
    submit_wait(cb);
    SDL_ReleaseGPUBuffer(S.dev, vb);
    SDL_ReleaseGPUGraphicsPipeline(S.dev, p);
    return rt;
}

/* ---------- Blit ---------- */

typedef struct BlitCase
{
    const char *name;
    SDL_FlipMode flip;
    SDL_GPUFilter filter;
    Uint32 dst_size;
    int src_x, src_y, src_w, src_h;   /* source rectangle in the 32x32 texture */
    int dst_x, dst_y, dst_w, dst_h;
    SDL_GPULoadOp load_op;
    bool pre_blue;                    /* before the blit the destination is filled with blue (for load_op LOAD) */
} BlitCase;

static void blit_case(const BlitCase *c, SDL_GPUTexture *src)
{
    begin_test("%s", c->name);
    SDL_GPUTexture *dst = mk_rt(c->dst_size, c->dst_size, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
    if (!dst) {
        return;
    }
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    if (c->pre_blue) {
        SDL_GPURenderPass *rp = begin_pass(cb, dst, 0, 0, 1, 1);
        SDL_EndGPURenderPass(rp);
    }
    SDL_GPUBlitInfo bi;
    SDL_zero(bi);
    bi.source.texture = src;
    bi.source.x = (Uint32)c->src_x;
    bi.source.y = (Uint32)c->src_y;
    bi.source.w = (Uint32)c->src_w;
    bi.source.h = (Uint32)c->src_h;
    bi.destination.texture = dst;
    bi.destination.x = (Uint32)c->dst_x;
    bi.destination.y = (Uint32)c->dst_y;
    bi.destination.w = (Uint32)c->dst_w;
    bi.destination.h = (Uint32)c->dst_h;
    bi.load_op = c->load_op;
    bi.clear_color = (SDL_FColor){0, 0, 0, 1};
    bi.flip_mode = c->flip;
    bi.filter = c->filter;
    SDL_BlitGPUTexture(cb, &bi);
    submit_wait(cb);
    S.cur->thumb = dst;
    Uint32 n = c->dst_size;
    Uint8 *img = download_rt(dst, n, n);
    if (!img) {
        return;
    }
    Uint32 h2 = n / 2, q = n / 4;   /* centers of the destination quadrants */
    const int R[3] = {255, 0, 0}, G[3] = {0, 255, 0}, B[3] = {0, 0, 255}, Y[3] = {255, 255, 0};
    const int *tl = R, *tr = G, *bl = B, *br = Y;
    if (c->flip & SDL_FLIP_HORIZONTAL) {
        const int *t1 = tl, *t2 = bl;
        tl = tr; tr = t1; bl = br; br = t2;
    }
    if (c->flip & SDL_FLIP_VERTICAL) {
        const int *t1 = tl, *t2 = tr;
        tl = bl; tr = br; bl = t1; br = t2;
    }
    if (c->dst_w == (int)n && c->dst_h == (int)n && c->src_w == 32) {
        CKPX(img, n, q, q, tl[0], tl[1], tl[2], 30, "top-left quadrant");
        CKPX(img, n, h2 + q, q, tr[0], tr[1], tr[2], 30, "top-right quadrant");
        CKPX(img, n, q, h2 + q, bl[0], bl[1], bl[2], 30, "bottom-left quadrant");
        CKPX(img, n, h2 + q, h2 + q, br[0], br[1], br[2], 30, "bottom-right quadrant");
    } else if (c->src_w == 16 && !c->pre_blue) {
        /* sub-rectangle: top-right quadrant (green) at (8,8)-(24,24); the rest = background according to load_op */
        CKPX(img, n, 16, 16, 0, 255, 0, 30, "contents of the sub-rectangle");
        if (c->load_op == SDL_GPU_LOADOP_CLEAR) {
            CKPX(img, n, 2, 2, 0, 0, 0, 12, "outside the rectangle (clear)");
        }
    } else if (c->pre_blue) {
        CKPX(img, n, 8, 8, 255, 0, 0, 30, "left half, top (blit)");
        CKPX(img, n, 8, 24, 0, 0, 255, 30, "left half, bottom (blit)");
        CKPX(img, n, 28, 16, 0, 0, 255, 30, "right half (keeps the blue, LOAD)");
    }
    SDL_free(img);
}

static void sc_blit(void)
{
    Uint8 pat[32 * 32 * 4];
    quad_pattern(pat, 32);
    SDL_GPUTexture *src = mk_tex(32, 32, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, pat, sizeof(pat));
    if (!src) {
        return;
    }
    const BlitCase cases[] = {
        {"B1 BLIT 1:1", SDL_FLIP_NONE, SDL_GPU_FILTER_NEAREST, 32, 0, 0, 32, 32, 0, 0, 32, 32, SDL_GPU_LOADOP_DONT_CARE, false},
        {"B2 BLIT FLIP HORIZONTAL", SDL_FLIP_HORIZONTAL, SDL_GPU_FILTER_NEAREST, 32, 0, 0, 32, 32, 0, 0, 32, 32, SDL_GPU_LOADOP_DONT_CARE, false},
        {"B3 BLIT FLIP VERTICAL", SDL_FLIP_VERTICAL, SDL_GPU_FILTER_NEAREST, 32, 0, 0, 32, 32, 0, 0, 32, 32, SDL_GPU_LOADOP_DONT_CARE, false},
        {"B4 BLIT X2 LINEAR SCALING", SDL_FLIP_NONE, SDL_GPU_FILTER_LINEAR, 64, 0, 0, 32, 32, 0, 0, 64, 64, SDL_GPU_LOADOP_DONT_CARE, false},
        {"B5 BLIT SUBRECT + CLEAR", SDL_FLIP_NONE, SDL_GPU_FILTER_NEAREST, 32, 16, 0, 16, 16, 8, 8, 16, 16, SDL_GPU_LOADOP_CLEAR, false},
        {"B6 HALF BLIT WITH LOAD", SDL_FLIP_NONE, SDL_GPU_FILTER_NEAREST, 32, 0, 0, 16, 32, 0, 0, 16, 32, SDL_GPU_LOADOP_LOAD, true},
    };
    for (unsigned i = 0; i < SDL_arraysize(cases); i++) {
        blit_case(&cases[i], src);
    }
    /* B6 uses the left half of the source: red on top / blue at the bottom; the check looks at the vertical center (y=16 = edge): use red */
    SDL_ReleaseGPUTexture(S.dev, src);
}

/* ---------- mipmaps generados ---------- */

static void sc_genmips(void)
{
    begin_test("M1 GENERATED MIPMAPS 64X64");
    SDL_GPUTexture *t = mk_tex_ex(SDL_GPU_TEXTURETYPE_2D, 64, 64, 1, 7, SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    SDL_GPUGraphicsPipeline *p = tex_pipe(g_tex_fs, false);
    SDL_GPUTexture *rt = mk_rt(7 * 32, 32, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
    if (!t || !p || !rt) {
        return;
    }
    static Uint8 data[64 * 64 * 4];
    for (int y = 0; y < 64; y++) {
        fill_rgba(data + y * 64 * 4, 64, y < 32 ? 255 : 0, 0, y < 32 ? 0 : 255);   /* top half red, bottom half blue */
    }
    up_region(t, 0, 0, 0, 0, 0, 64, 64, 1, data, sizeof(data), 0, 0);
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GenerateMipmapsForGPUTexture(cb, t);
    SDL_GPURenderPass *rp = begin_pass(cb, rt, 0, 0, 0, 1);
    SDL_BindGPUGraphicsPipeline(rp, p);
    VtxTex v[6];
    tex_quad_verts(v, -1, -1, 1, 1, 0, 0, 1, 1);
    SDL_GPUBuffer *vb = mk_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, v, sizeof(v));
    SDL_GPUBufferBinding bb = {vb, 0};
    SDL_BindGPUVertexBuffers(rp, 0, &bb, 1);
    SDL_GPUSampler *smp[7];
    for (int l = 0; l < 7; l++) {
        SDL_GPUSamplerCreateInfo si;
        SDL_zero(si);
        si.min_filter = si.mag_filter = SDL_GPU_FILTER_NEAREST;
        si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        si.min_lod = si.max_lod = (float)l;
        smp[l] = SDL_CreateGPUSampler(S.dev, &si);
        SDL_GPUTextureSamplerBinding tb = {t, smp[l]};
        SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
        push_mvp(cb, -1.0f + (2.0f * (float)l + 1.0f) / 7.0f, 0, 1.0f / 7.0f, 1);
        push_tint(cb, 1, 1, 1, 1);
        SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
    }
    SDL_EndGPURenderPass(rp);
    submit_wait(cb);
    S.cur->thumb = rt;
    Uint8 *img = download_rt(rt, 7 * 32, 32);
    if (img) {
        for (int l = 0; l < 6; l++) {
            char w[32];
            snprintf(w, sizeof(w), "level %d top", l);
            CKPX(img, 7 * 32, l * 32 + 16, 6, 255, 0, 0, 20, w);
            snprintf(w, sizeof(w), "level %d bottom", l);
            CKPX(img, 7 * 32, l * 32 + 16, 25, 0, 0, 255, 20, w);
        }
        CKPX(img, 7 * 32, 6 * 32 + 16, 16, 127, 0, 127, 24, "level 6 (1x1 = average)");
        SDL_free(img);
    }
    for (int l = 0; l < 7; l++) {
        SDL_ReleaseGPUSampler(S.dev, smp[l]);
    }
    SDL_ReleaseGPUBuffer(S.dev, vb);
    SDL_ReleaseGPUGraphicsPipeline(S.dev, p);
}

/* ---------- partial regions (textures without a render target: readback also works on Cemu) ---------- */

static void pattern_xy(Uint8 *d, Uint32 w, Uint32 h)
{
    for (Uint32 y = 0; y < h; y++) {
        for (Uint32 x = 0; x < w; x++) {
            Uint8 *p = d + (y * w + x) * 4;
            p[0] = (Uint8)(x * 16);
            p[1] = (Uint8)(y * 16);
            p[2] = 100;
            p[3] = 255;
        }
    }
}

static void sc_partial_upload(void)
{
    begin_test("P1 PARTIAL UPLOAD (4X4 PATCH)");
    Uint8 base[16 * 16 * 4];
    fill_rgba(base, 16 * 16, 204, 102, 51);
    SDL_GPUTexture *t = mk_tex(16, 16, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, base, sizeof(base));
    if (!t) {
        return;
    }
    Uint8 patch[4 * 4 * 4];
    fill_rgba(patch, 16, 0, 200, 0);
    up_region(t, 0, 0, 0, 6, 6, 4, 4, 1, patch, sizeof(patch), 0, 0);
    Uint8 *img = dl_tex(t, 0, 0, 0, 16, 16, false);
    if (img) {
        CKPX(img, 16, 7, 7, 0, 200, 0, 4, "inside the patch");
        CKPX(img, 16, 9, 9, 0, 200, 0, 4, "inside the patch (corner)");
        CKPX(img, 16, 5, 5, 204, 102, 51, 4, "outside the patch (before)");
        CKPX(img, 16, 10, 10, 204, 102, 51, 4, "outside the patch (after)");
        CKPX(img, 16, 0, 15, 204, 102, 51, 4, "corner of the texture");
        SDL_free(img);
    }
    S.cur->thumb = thumb_of_tex(t, 64, 64);
    SDL_ReleaseGPUTexture(S.dev, t);

    begin_test("P2 PARTIAL UPLOAD WITH ROW PITCH");
    t = mk_tex(16, 16, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, base, sizeof(base));
    if (!t) {
        return;
    }
    /* source of 8 texels per row and 3 rows; only 4x2 are copied (starting at x=0,y=0 of the source) to (1,10) */
    Uint8 src[8 * 3 * 4];
    SDL_zero(src);
    for (int y = 0; y < 3; y++) {
        for (int x = 0; x < 8; x++) {
            Uint8 *px = src + (y * 8 + x) * 4;
            px[0] = (Uint8)(x < 4 ? 250 : 10);
            px[1] = (Uint8)(y * 100);
            px[2] = 0;
            px[3] = 255;
        }
    }
    up_region(t, 0, 0, 0, 1, 10, 4, 2, 1, src, sizeof(src), 8, 3);
    img = dl_tex(t, 0, 0, 0, 16, 16, false);
    if (img) {
        CKPX(img, 16, 1, 10, 250, 0, 0, 4, "texel (0,0) of the source");
        CKPX(img, 16, 4, 10, 250, 0, 0, 4, "texel (3,0) of the source");
        CKPX(img, 16, 2, 11, 250, 100, 0, 4, "row 1 of the source");
        CKPX(img, 16, 5, 10, 204, 102, 51, 4, "outside (the pitch must not let source texels through)");
        CKPX(img, 16, 1, 12, 204, 102, 51, 4, "outside (row 2 is not copied)");
        SDL_free(img);
    }
    S.cur->thumb = thumb_of_tex(t, 64, 64);
    SDL_ReleaseGPUTexture(S.dev, t);
}

static void sc_partial_download_copy(void)
{
    begin_test("P3 PARTIAL DOWNLOAD");
    Uint8 pat[16 * 16 * 4];
    pattern_xy(pat, 16, 16);
    SDL_GPUTexture *t = mk_tex(16, 16, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, pat, sizeof(pat));
    if (!t) {
        return;
    }
    Uint8 *img = dl_tex(t, 0, 4, 5, 6, 3, false);   /* x=4..9, y=5..7 */
    if (img) {
        for (int y = 0; y < 3; y++) {
            for (int x = 0; x < 6; x++) {
                int er = (4 + x) * 16, eg = (5 + y) * 16;
                if (!near_px(img, 6, x, y, er, eg, 100, 4)) {
                    int r, g, b, a;
                    px_get(img, 6, x, y, &r, &g, &b, &a);
                    fail("texel (%d,%d) of the download: got (%d,%d,%d), expected (%d,%d,100)", x, y, r, g, b, er, eg);
                    y = 3;
                    break;
                }
            }
        }
        SDL_free(img);
    }
    S.cur->thumb = thumb_of_tex(t, 64, 64);

    begin_test("P4 PARTIAL TEXTURE->TEXTURE COPY");
    Uint8 solid[16 * 16 * 4];
    fill_rgba(solid, 256, 30, 30, 30);
    SDL_GPUTexture *d = mk_tex(16, 16, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, solid, sizeof(solid));
    if (!d) {
        return;
    }
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cb);
    SDL_GPUTextureLocation sl = {t, 0, 0, 2, 3, 0}, dl = {d, 0, 0, 7, 8, 0};
    SDL_CopyGPUTextureToTexture(cp, &sl, &dl, 5, 4, 1, false);
    SDL_EndGPUCopyPass(cp);
    submit_wait(cb);
    img = dl_tex(d, 0, 0, 0, 16, 16, false);
    if (img) {
        CKPX(img, 16, 7, 8, 2 * 16, 3 * 16, 100, 4, "top-left corner of the copy");
        CKPX(img, 16, 11, 11, 6 * 16, 6 * 16, 100, 4, "bottom-right corner of the copy");
        CKPX(img, 16, 6, 8, 30, 30, 30, 4, "just before the copy");
        CKPX(img, 16, 12, 8, 30, 30, 30, 4, "just after the copy");
        CKPX(img, 16, 0, 0, 30, 30, 30, 4, "fondo");
        SDL_free(img);
    }
    S.cur->thumb = thumb_of_tex(d, 64, 64);
    SDL_ReleaseGPUTexture(S.dev, t);
    SDL_ReleaseGPUTexture(S.dev, d);

    begin_test("P5 PARTIAL DOWNLOAD OF A RENDER TARGET");
    SDL_GPUTexture *rt = mk_rt(32, 32, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
    Uint8 q[32 * 32 * 4];
    quad_pattern(q, 32);
    SDL_GPUTexture *src = mk_tex(32, 32, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 1, q, sizeof(q));
    if (!rt || !src) {
        return;
    }
    cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPUBlitInfo bi;
    SDL_zero(bi);
    bi.source = (SDL_GPUBlitRegion){src, 0, 0, 0, 0, 32, 32};
    bi.destination = (SDL_GPUBlitRegion){rt, 0, 0, 0, 0, 32, 32};
    bi.load_op = SDL_GPU_LOADOP_DONT_CARE;
    SDL_BlitGPUTexture(cb, &bi);
    submit_wait(cb);
    S.cur->thumb = rt;
    img = dl_tex(rt, 0, 12, 4, 8, 8, true);   /* x=12..19, y=4..11: crosses the red|green edge at x=16 */
    if (img) {
        CKPX(img, 8, 1, 1, 255, 0, 0, 30, "left part (red)");
        CKPX(img, 8, 6, 1, 0, 255, 0, 30, "right part (green)");
        SDL_free(img);
    }
    SDL_ReleaseGPUTexture(S.dev, src);
}

/* ---------- array / 3D / cubo ---------- */

static const int kCol[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {0, 255, 255}, {255, 0, 255}};

static SDL_GPUTexture *draw_cells(SDL_GPUShader *fs, SDL_GPUTexture *tex, int ncells, bool vol_depth, int depth)
{
    SDL_GPUGraphicsPipeline *p = tex_pipe(fs, false);
    VtxTex v[6];
    tex_quad_verts(v, -1, -1, 1, 1, 0, 0, 1, 1);
    SDL_GPUBuffer *vb = mk_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, v, sizeof(v));
    SDL_GPUTexture *rt = mk_rt((Uint32)ncells * 32, 32, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
    if (!p || !vb || !rt) {
        return rt;
    }
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPURenderPass *rp = begin_pass(cb, rt, 0, 0, 0, 1);
    SDL_BindGPUGraphicsPipeline(rp, p);
    SDL_GPUBufferBinding bb = {vb, 0};
    SDL_BindGPUVertexBuffers(rp, 0, &bb, 1);
    SDL_GPUTextureSamplerBinding tb = {tex, g_samp_nearest};
    SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
    for (int i = 0; i < ncells; i++) {
        push_mvp(cb, -1.0f + (2.0f * (float)i + 1.0f) / (float)ncells, 0, 1.0f / (float)ncells, 1);
        float c = vol_depth ? ((float)i + 0.5f) / (float)depth : (float)i;
        push_tint(cb, c, 0, 0, 0);   /* the "Coord" UBO of the fragment shader: x = layer / depth / face */
        SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
    }
    SDL_EndGPURenderPass(rp);
    submit_wait(cb);
    SDL_ReleaseGPUBuffer(S.dev, vb);
    SDL_ReleaseGPUGraphicsPipeline(S.dev, p);
    return rt;
}

static void check_cells(SDL_GPUTexture *rt, int ncells)
{
    S.cur->thumb = rt;
    Uint8 *img = download_rt(rt, (Uint32)ncells * 32, 32);
    if (!img) {
        return;
    }
    for (int i = 0; i < ncells; i++) {
        char w[32];
        snprintf(w, sizeof(w), "celda %d", i);
        CKPX(img, (Uint32)ncells * 32, i * 32 + 16, 16, kCol[i][0], kCol[i][1], kCol[i][2], 20, w);
    }
    SDL_free(img);
}

/* Cubemap diagnostic: one fixed direction per cell (+X,-X,+Y,-Y,+Z,-Z); each cell must show the color of its face. */
static SDL_GPUTexture *draw_cube_dirs(SDL_GPUTexture *tex)
{
    SDL_GPUGraphicsPipeline *p = tex_pipe(g_cubedir_fs, false);
    VtxTex v[6];
    tex_quad_verts(v, -1, -1, 1, 1, 0, 0, 1, 1);
    SDL_GPUBuffer *vb = mk_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, v, sizeof(v));
    SDL_GPUTexture *rt = mk_rt(6 * 32, 32, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
    if (!p || !vb || !rt) {
        return rt;
    }
    static const float dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    SDL_GPURenderPass *rp = begin_pass(cb, rt, 0, 0, 0, 1);
    SDL_BindGPUGraphicsPipeline(rp, p);
    SDL_GPUBufferBinding bb = {vb, 0};
    SDL_BindGPUVertexBuffers(rp, 0, &bb, 1);
    SDL_GPUTextureSamplerBinding tb = {tex, g_samp_nearest};
    SDL_BindGPUFragmentSamplers(rp, 0, &tb, 1);
    for (int i = 0; i < 6; i++) {
        push_mvp(cb, -1.0f + (2.0f * (float)i + 1.0f) / 6.0f, 0, 1.0f / 6.0f, 1);
        push_tint(cb, dirs[i][0], dirs[i][1], dirs[i][2], 0);
        SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
    }
    SDL_EndGPURenderPass(rp);
    submit_wait(cb);
    SDL_ReleaseGPUBuffer(S.dev, vb);
    SDL_ReleaseGPUGraphicsPipeline(S.dev, p);
    return rt;
}

static const char *color_name(int r, int g, int b)
{
    static const char *n[6] = {"RED", "GREEN", "BLUE", "YELLOW", "CYAN", "MAGENTA"};
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < 6; i++) {
        int d = SDL_abs(r - kCol[i][0]) + SDL_abs(g - kCol[i][1]) + SDL_abs(b - kCol[i][2]);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return bd < 120 ? n[best] : "OTHER";
}

static void sc_cube_diag(void)
{
    begin_test("T4 CUBEMAP: FIXED DIRECTIONS");
    SDL_GPUTexture *t = mk_tex_ex(SDL_GPU_TEXTURETYPE_CUBE, 8, 8, 6, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (!t || !g_cubedir_fs) {
        return;
    }
    Uint8 d[8 * 8 * 4];
    for (int l = 0; l < 6; l++) {
        fill_rgba(d, 64, kCol[l][0], kCol[l][1], kCol[l][2]);
        up_region(t, 0, (Uint32)l, 0, 0, 0, 8, 8, 1, d, sizeof(d), 0, 0);
    }
    SDL_GPUTexture *rt = draw_cube_dirs(t);
    S.cur->thumb = rt;
    Uint8 *img = download_rt(rt, 6 * 32, 32);
    if (img) {
        static const char *dn[6] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
        char map[120] = "";
        bool ok = true;
        for (int i = 0; i < 6; i++) {
            int r, g, b, a;
            px_get(img, 6 * 32, i * 32 + 16, 16, &r, &g, &b, &a);
            ok = ok && near_px(img, 6 * 32, i * 32 + 16, 16, kCol[i][0], kCol[i][1], kCol[i][2], 20);
            char one[24];
            snprintf(one, sizeof(one), "%s=%s ", dn[i], color_name(r, g, b));
            SDL_strlcat(map, one, sizeof(map));
        }
        if (!ok) {
            fail("the sampled face is not the expected one: %s(expected RED GREEN BLUE YELLOW CYAN MAGENTA)", map);
        }
        SDL_free(img);
    }
}

static void sc_layered(void)
{
    begin_test("T1 2D ARRAY TEXTURE (3 LAYERS)");
    SDL_GPUTexture *t = mk_tex_ex(SDL_GPU_TEXTURETYPE_2D_ARRAY, 8, 8, 3, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (t && g_arr_fs) {
        Uint8 d[8 * 8 * 4];
        for (int l = 0; l < 3; l++) {
            fill_rgba(d, 64, kCol[l][0], kCol[l][1], kCol[l][2]);
            up_region(t, 0, (Uint32)l, 0, 0, 0, 8, 8, 1, d, sizeof(d), 0, 0);
        }
        check_cells(draw_cells(g_arr_fs, t, 3, false, 0), 3);
        SDL_ReleaseGPUTexture(S.dev, t);
    }

    begin_test("T2 3D TEXTURE (4 SLICES)");
    t = mk_tex_ex(SDL_GPU_TEXTURETYPE_3D, 8, 8, 4, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (t && g_vol_fs) {
        Uint8 d[8 * 8 * 4];
        for (int l = 0; l < 4; l++) {
            fill_rgba(d, 64, kCol[l][0], kCol[l][1], kCol[l][2]);
            up_region(t, 0, 0, (Uint32)l, 0, 0, 8, 8, 1, d, sizeof(d), 0, 0);
        }
        check_cells(draw_cells(g_vol_fs, t, 4, true, 4), 4);
        SDL_ReleaseGPUTexture(S.dev, t);
    }

    begin_test("T3 CUBEMAP (6 FACES)");
    t = mk_tex_ex(SDL_GPU_TEXTURETYPE_CUBE, 8, 8, 6, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (t && g_cube_fs) {
        Uint8 d[8 * 8 * 4];
        for (int l = 0; l < 6; l++) {
            fill_rgba(d, 64, kCol[l][0], kCol[l][1], kCol[l][2]);
            up_region(t, 0, (Uint32)l, 0, 0, 0, 8, 8, 1, d, sizeof(d), 0, 0);
        }
        check_cells(draw_cells(g_cube_fs, t, 6, false, 0), 6);
        SDL_ReleaseGPUTexture(S.dev, t);
    }
}

/* Blit from an array layer / 3D slice / cube face to a 2D render target: the center must have the color of that layer. */
static void blit_from_layered(const char *name, SDL_GPUTextureType type, Uint32 n)
{
    begin_test("%s", name);
    SDL_GPUTexture *t = mk_tex_ex(type, 8, 8, n, 1, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    SDL_GPUTexture *rt = mk_rt(n * 8, 8, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, 0);
    if (!t || !rt) {
        return;
    }
    Uint8 d[8 * 8 * 4];
    SDL_Log("  textures created");
    for (Uint32 l = 0; l < n; l++) {
        fill_rgba(d, 64, kCol[l][0], kCol[l][1], kCol[l][2]);
        up_region(t, 0, type == SDL_GPU_TEXTURETYPE_3D ? 0 : l, type == SDL_GPU_TEXTURETYPE_3D ? l : 0, 0, 0, 8, 8, 1, d, sizeof(d), 0, 0);
        SDL_Log("  upload %u done", (unsigned)l);
    }
    SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(S.dev);
    for (Uint32 l = 0; l < n; l++) {
        SDL_GPUBlitInfo bi;
        SDL_zero(bi);
        bi.source.texture = t;
        bi.source.layer_or_depth_plane = l;
        bi.source.w = bi.source.h = 8;
        bi.destination.texture = rt;
        bi.destination.x = l * 8;
        bi.destination.w = bi.destination.h = 8;
        bi.load_op = l == 0 ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        bi.filter = SDL_GPU_FILTER_NEAREST;
        SDL_BlitGPUTexture(cb, &bi);
    }
    SDL_Log("  blits recorded");
    submit_wait(cb);
    SDL_Log("  blits finished");
    S.cur->thumb = rt;
    Uint8 *img = download_rt(rt, n * 8, 8);
    if (img) {
        for (Uint32 l = 0; l < n; l++) {
            char w[32];
            snprintf(w, sizeof(w), "layer %u", (unsigned)l);
            CKPX(img, n * 8, (int)(l * 8 + 4), 4, kCol[l][0], kCol[l][1], kCol[l][2], 20, w);
        }
        SDL_free(img);
    }
}

static void sc_blit_layered(void)
{
    blit_from_layered("B7 BLIT FROM 2D ARRAY (3 LAYERS)", SDL_GPU_TEXTURETYPE_2D_ARRAY, 3);
    blit_from_layered("B8 BLIT FROM 3D TEXTURE (4 SLICES)", SDL_GPU_TEXTURETYPE_3D, 4);
    blit_from_layered("B9 BLIT FROM CUBEMAP (6 FACES)", SDL_GPU_TEXTURETYPE_CUBE, 6);
}

static void scenes_run_ext(void)
{
    ext_init();
    sc_blit();
    sc_genmips();
    sc_partial_upload();
    sc_partial_download_copy();
    sc_layered();
    sc_cube_diag();
    sc_blit_layered();   /* at the end: if Cemu crashes here, the other scenes have already run */
}
