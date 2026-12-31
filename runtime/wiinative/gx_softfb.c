#include "gx_softfb.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int gx_softfb_init(gx_softfb *fb, unsigned width, unsigned height) {
    if (!fb || !width || !height)
        return -1;
    memset(fb, 0, sizeof *fb);
    fb->width = width;
    fb->height = height;
    fb->rgb = malloc((size_t)width * height * 3);
    fb->alpha = malloc((size_t)width * height);
    fb->depth = malloc((size_t)width * height * sizeof(float));
    if (!fb->rgb || !fb->alpha || !fb->depth) {
        gx_softfb_free(fb);
        return -1;
    }
    gx_softfb_clear(fb, 0, 0, 0);
    gx_softfb_set_viewport(fb, 0, 0, 0, 0); /* full */
    gx_softfb_set_scissor(fb, 0, 0, (int)width - 1, (int)height - 1);
    return 0;
}

void gx_softfb_set_viewport(gx_softfb *fb, float x, float y,
                            float w, float h) {
    if (!fb)
        return;
    if (!(w > 0.0f) || !(h > 0.0f) || !isfinite(x) || !isfinite(y) ||
        !isfinite(w) || !isfinite(h)) {
        fb->viewport_x = 0.0f;
        fb->viewport_y = 0.0f;
        fb->viewport_w = (float)fb->width;
        fb->viewport_h = (float)fb->height;
        return;
    }
    fb->viewport_x = x;
    fb->viewport_y = y;
    fb->viewport_w = w;
    fb->viewport_h = h;
}

void gx_softfb_set_scissor(gx_softfb *fb, int x0, int y0,
                           int x1, int y1) {
    if (!fb)
        return;
    fb->scissor_x0 = x0;
    fb->scissor_y0 = y0;
    fb->scissor_x1 = x1;
    fb->scissor_y1 = y1;
}

/* Hardware scissor test. The SU compares rasterizer coordinates
 * in a 1024x1024 space: the linear rect decoded from BP
 * 0x20/0x21/0x59 (gx_decode_scissor) wraps modulo 1024, so a
 * scissor offset of +/-1024 (GXSetScissorBoxOffset(-1024,0),
 * linear rect x 1024..1663 for a full-screen scissor) is a
 * no-op and a rect crossing x=1024 draws on both sides with the
 * middle clipped (Dolphin scissor rework, Pokechu22 2022;
 * Major Minor's Majestic March). A linear rect wider/taller
 * than 1023 covers every pixel on that axis; an inverted rect
 * (x1<x0 or y1<y0) covers none. */
static int scissor_contains(const gx_softfb *fb, int x, int y) {
    int w = fb->scissor_x1 - fb->scissor_x0;
    int h = fb->scissor_y1 - fb->scissor_y0;
    if (w < 0 || h < 0)
        return 0;
    if (w < 1023) {
        int dx = (x - fb->scissor_x0) % 1024;
        if (dx < 0) dx += 1024;
        if (dx > w) return 0;
    }
    if (h < 1023) {
        int dy = (y - fb->scissor_y0) % 1024;
        if (dy < 0) dy += 1024;
        if (dy > h) return 0;
    }
    return 1;
}

void gx_softfb_free(gx_softfb *fb) {
    if (!fb)
        return;
    free(fb->rgb);
    free(fb->alpha);
    free(fb->depth);
    free(fb->xfb_rgb);
    free(fb->xfb_alpha);
    fb->rgb = NULL;
    fb->alpha = NULL;
    fb->depth = NULL;
    fb->xfb_rgb = NULL;
    fb->xfb_alpha = NULL;
    fb->xfb_width = fb->xfb_height = 0;
    fb->xfb_valid = 0;
}

void gx_softfb_clear(gx_softfb *fb, uint8_t r, uint8_t g, uint8_t b) {
    if (!fb || !fb->rgb)
        return;
    fb->clear_r = r;
    fb->clear_g = g;
    fb->clear_b = b;
    size_t pixels = (size_t)fb->width * fb->height;
    for (size_t i = 0; i < pixels; i++) {
        fb->rgb[3 * i] = r;
        fb->rgb[3 * i + 1] = g;
        fb->rgb[3 * i + 2] = b;
        fb->alpha[i] = 255;
        fb->depth[i] = 1.0f;
    }
}

int gx_softfb_set_state(gx_softfb *fb, const gx_fifo_state *state) {
    if (!fb)
        return -1;
    memset(&fb->config, 0, sizeof fb->config);
    if (!state)
        return 0; /* legacy mode */
    if (gx_tev_config_from_state(state, &fb->config.tev) != 0)
        return -1;
    gx_metal_pipeline_from_bp(state->bp, &fb->config.pe);
    uint32_t alphafunc = state->bp[0xf3];
    gx_alpha_test_decode(alphafunc, &fb->config.alpha_test);
    fb->config.bp_zmode = state->bp[0x40];
    fb->config.bp_cmode0 = state->bp[0x41];
    fb->config.bp_alphafunc = alphafunc;
    fb->config.bp_genmode = state->bp[0x00];
    fb->config.bp_scissor_tl = state->bp[0x20];
    fb->config.bp_scissor_br = state->bp[0x21];
    fb->config.bp_scissor_offset = state->bp[0x59];
    fb->config.bp_tev0_color = state->bp[0xc0];
    fb->config.bp_tev0_alpha = state->bp[0xc1];
    fb->config.wrap_s = state->bp[0x80] & 3u;
    fb->config.wrap_t = (state->bp[0x80] >> 2) & 3u;
    fb->config.mag_linear = (state->bp[0x80] >> 4) & 1u;
    fb->config.configured = 1;
    return 0;
}

void gx_softfb_reset_diag(gx_softfb *fb) {
    if (fb)
        memset(&fb->diag, 0, sizeof fb->diag);
}

/* GX color-input numbering (gx_metal.h). */
enum {
    TEV_IN_CPREV = 0, TEV_IN_TEXC = 8, TEV_IN_RASC = 10,
    TEV_IN_ZERO = 15
};

const char *gx_softfb_stage0_mode_name(const gx_softfb *fb) {
    if (!fb || !fb->config.configured)
        return "legacy-modulate";
    const gx_tev_stage_config *s = &fb->config.tev.stages[0];
    if (s->color_subtract || s->color_bias || s->color_scale)
        return "custom";
    int mix_zero = s->color_a == TEV_IN_ZERO &&
                   s->color_b == TEV_IN_ZERO;
    if (s->color_d == TEV_IN_TEXC && mix_zero)
        return "replace";
    if (s->color_d == TEV_IN_RASC && mix_zero)
        return "pass-ras";
    if (s->color_d == TEV_IN_CPREV && mix_zero)
        return "pass-prev";
    if (s->color_d == TEV_IN_ZERO && s->color_a == TEV_IN_ZERO &&
        ((s->color_b == TEV_IN_RASC && s->color_c == TEV_IN_TEXC) ||
         (s->color_b == TEV_IN_TEXC && s->color_c == TEV_IN_RASC)))
        return "modulate";
    return "custom";
}

static const char *blend_factor_name(unsigned factor) {
    static const char *names[8] = {
        "zero", "one", "src-color", "one-minus-src-color",
        "src-alpha", "one-minus-src-alpha", "dst-alpha",
        "one-minus-dst-alpha",
    };
    return names[factor & 7u];
}

void gx_softfb_blend_desc(const gx_softfb *fb, char *buf,
                          size_t capacity) {
    if (!buf || !capacity)
        return;
    if (!fb || !fb->config.configured) {
        snprintf(buf, capacity, "legacy-src-over");
        return;
    }
    const gx_metal_pipeline *pe = &fb->config.pe;
    if (!pe->blend_enabled) {
        snprintf(buf, capacity, "off");
        return;
    }
    snprintf(buf, capacity, "%s/%s%s",
             blend_factor_name(pe->src_factor),
             blend_factor_name(pe->dst_factor),
             pe->blend_subtract ? "-subtract" : "");
}

static float clamp01(float v) {
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* ---- TEV-lite fragment evaluation (gx_softfb.h) ---- */

static float konst_component(const gx_tev_config *tev, unsigned sel,
                             int alpha_sel) {
    static const float fractions[8] = {1.0f, 7.0f / 8, 3.0f / 4,
                                       5.0f / 8, 0.5f, 3.0f / 8,
                                       0.25f, 1.0f / 8};
    if (sel < 8)
        return fractions[sel];
    if (!alpha_sel && sel >= 12 && sel < 16)
        return -1.0f; /* whole konst color; handled by caller */
    if (sel >= 16) {
        unsigned component = (sel - 16) / 4;
        return tev->konst[(sel - 16) % 4][component];
    }
    return 0.0f; /* unused selects 8-11 (and kasel 12-15) */
}

static void konst_color(const gx_tev_config *tev, unsigned kcsel,
                        float out[3]) {
    if (kcsel >= 12 && kcsel < 16) {
        for (int c = 0; c < 3; c++)
            out[c] = tev->konst[kcsel - 12][c];
        return;
    }
    float v = konst_component(tev, kcsel, 0);
    out[0] = out[1] = out[2] = v;
}

static void tev_color_input(const gx_tev_config *tev,
                            const gx_tev_stage_config *stage,
                            unsigned input, const float regs[4][4],
                            const float texel[4], const float ras[4],
                            float out[3]) {
    switch (input) {
    case 0: case 2: case 4: case 6: /* CPREV/C0/C1/C2 */
        out[0] = regs[input / 2][0];
        out[1] = regs[input / 2][1];
        out[2] = regs[input / 2][2];
        break;
    case 1: case 3: case 5: case 7: /* APREV/A0/A1/A2 replicated */
        out[0] = out[1] = out[2] = regs[input / 2][3];
        break;
    case 8: /* TEXC */
        out[0] = texel[0]; out[1] = texel[1]; out[2] = texel[2];
        break;
    case 9: /* TEXA */
        out[0] = out[1] = out[2] = texel[3];
        break;
    case 10: /* RASC */
        out[0] = ras[0]; out[1] = ras[1]; out[2] = ras[2];
        break;
    case 11: /* RASA */
        out[0] = out[1] = out[2] = ras[3];
        break;
    case 12:
        out[0] = out[1] = out[2] = 1.0f;
        break;
    case 13:
        out[0] = out[1] = out[2] = 0.5f;
        break;
    case 14: /* KONST */
        konst_color(tev, stage->kcsel, out);
        break;
    default: /* 15 ZERO */
        out[0] = out[1] = out[2] = 0.0f;
        break;
    }
}

static float tev_alpha_input(const gx_tev_config *tev,
                             const gx_tev_stage_config *stage,
                             unsigned input, const float regs[4][4],
                             const float texel[4], const float ras[4]) {
    switch (input) {
    case 0: case 1: case 2: case 3: /* APREV/A0/A1/A2 */
        return regs[input][3];
    case 4: /* TEXA */
        return texel[3];
    case 5: /* RASA */
        return ras[3];
    case 6: /* KONST */
        return konst_component(tev, stage->kasel, 1);
    default: /* 7 ZERO */
        return 0.0f;
    }
}

static float tev_bias(unsigned bias) {
    /* Bias 3 (compare) is unsupported: treated as 0, counted in
     * diag.compare_unsupported_draws. */
    return bias == 1 ? 0.5f : bias == 2 ? -0.5f : 0.0f;
}

static float tev_scale(unsigned scale) {
    return scale == 1 ? 2.0f : scale == 2 ? 4.0f
           : scale == 3 ? 0.5f : 1.0f;
}

static float tev_clamp(float v, int clamp) {
    if (clamp)
        return clamp01(v);
    float lo = -1024.0f / 255.0f, hi = 1023.0f / 255.0f;
    return v < lo ? lo : v > hi ? hi : v;
}

/* Evaluate all stages; result is prev (regs[0]) in out_rgba. */
static void tev_evaluate(const gx_tev_config *tev,
                         const float ras[4], const float texel[4],
                         float out_rgba[4]) {
    float regs[4][4];
    for (int i = 0; i < 4; i++)
        for (int c = 0; c < 4; c++)
            regs[i][c] = tev->reg_color[i][c];
    if (!tev->reg_written[0])
        for (int c = 0; c < 4; c++)
            regs[0][c] = ras[c];
    unsigned stages = tev->stage_count;
    if (stages < 1) stages = 1;
    if (stages > 16) stages = 16;
    for (unsigned s = 0; s < stages; s++) {
        const gx_tev_stage_config *stage = &tev->stages[s];
        float a[3], b[3], c[3], d[3];
        tev_color_input(tev, stage, stage->color_a, regs, texel,
                        ras, a);
        tev_color_input(tev, stage, stage->color_b, regs, texel,
                        ras, b);
        tev_color_input(tev, stage, stage->color_c, regs, texel,
                        ras, c);
        tev_color_input(tev, stage, stage->color_d, regs, texel,
                        ras, d);
        float sign = stage->color_subtract ? -1.0f : 1.0f;
        for (int ch = 0; ch < 3; ch++) {
            float mix = a[ch] * (1.0f - c[ch]) + b[ch] * c[ch];
            regs[stage->color_dest & 3][ch] = tev_clamp(
                (d[ch] + sign * mix + tev_bias(stage->color_bias)) *
                    tev_scale(stage->color_scale),
                stage->color_clamp);
        }
        float aa = tev_alpha_input(tev, stage, stage->alpha_a, regs,
                                   texel, ras);
        float ab = tev_alpha_input(tev, stage, stage->alpha_b, regs,
                                   texel, ras);
        float ac = tev_alpha_input(tev, stage, stage->alpha_c, regs,
                                   texel, ras);
        float ad = tev_alpha_input(tev, stage, stage->alpha_d, regs,
                                   texel, ras);
        float asign = stage->alpha_subtract ? -1.0f : 1.0f;
        float amix = aa * (1.0f - ac) + ab * ac;
        regs[stage->alpha_dest & 3][3] = tev_clamp(
            (ad + asign * amix + tev_bias(stage->alpha_bias)) *
                tev_scale(stage->alpha_scale),
            stage->alpha_clamp);
    }
    for (int c = 0; c < 4; c++)
        out_rgba[c] = regs[0][c];
}

/* ---- PE-lite ---- */

/* GX compare funcs (depth): 0 never, 1 less, 2 equal,
 * 3 less-equal, 4 greater, 5 not-equal, 6 greater-equal,
 * 7 always. Alpha test uses gx_alpha_test_passes. */
static int gx_compare(unsigned func, float lhs, float rhs) {
    switch (func & 7u) {
    case 0: return 0;
    case 1: return lhs < rhs;
    case 2: return lhs == rhs;
    case 3: return lhs <= rhs;
    case 4: return lhs > rhs;
    case 5: return lhs != rhs;
    case 6: return lhs >= rhs;
    default: return 1;
    }
}

/* Blend factor value for one channel (GX numbering, gx_metal.h). */
static float blend_factor(unsigned factor, float src,
                          float src_alpha, float dst_alpha) {
    switch (factor & 7u) {
    case 0: return 0.0f;
    case 1: return 1.0f;
    case 2: return src;
    case 3: return 1.0f - src;
    case 4: return src_alpha;
    case 5: return 1.0f - src_alpha;
    case 6: return dst_alpha;
    default: return 1.0f - dst_alpha;
    }
}

/* ---- Homogeneous clipping ----
 * Clip-space triangles are clipped against the six GX clip
 * planes (-w<=x<=w, -w<=y<=w, -w<=z<=0) with
 * Sutherland-Hodgman before the perspective divide. GX clip
 * z is NOT Metal/D3D [0,w]: XF projection parameters produce
 * z/w in [-1,0] (near=-1, far=0; window depth is
 * farZ + zRange*(z/w), Dolphin's OpenGL conversion is
 * z_gl = w + 2*z_gx). Clipping against 0<=z<=w therefore
 * discarded every normally-projected guest triangle
 * (efb_nonblank 1500 -> 0 in the real title, whose fullscreen
 * quad sits at cz=-w/2); the MSL shader remaps z += w for
 * Metal's [0,w] volume instead. The old whole-triangle
 * w<=0 rejection dropped every triangle crossing the camera
 * plane or a frustum edge -- large background/movie quads and
 * near geometry lost whole halves. Attributes (color, uv,
 * normal) interpolate linearly in clip space along clipped
 * edges, which is the homogeneous-correct interpolation; the
 * rasterizer's perspective weights finish the job per pixel. */
#define GX_CLIP_MAX_VERTICES 9 /* triangle + one vertex per plane */

static float clip_plane_distance(const gx_metal_vertex *v, int plane) {
    float x = v->position[0], y = v->position[1];
    float z = v->position[2], w = v->position[3];
    switch (plane) {
    case 0: return x + w;
    case 1: return w - x;
    case 2: return y + w;
    case 3: return w - y;
    case 4: return z + w; /* near plane z = -w */
    default: return -z;   /* far plane z = 0 */
    }
}

/* Plane membership is inclusive, with a small relative epsilon.
 * Guest 2D/title geometry commonly lands exactly on the near
 * plane (z=-1, w=1 in the real title's buckets 1-2); float
 * transform/remap rounding can put it a few ULPs outside
 * (z+w ~ -1e-7, invisible in the 6-decimal bbox), and a strict
 * sign test then clips every such triangle away. 1e-6 relative
 * to the clip-coordinate scale absorbs rounding without
 * admitting genuinely outside geometry (z=-1.001 still clips). */
static int clip_plane_inside(const gx_metal_vertex *v, int plane) {
    float scale = fabsf(v->position[3]);
    float coord = fabsf(v->position[plane < 2 ? 0 :
                                    plane < 4 ? 1 : 2]);
    if (coord > scale) scale = coord;
    if (scale < 1.0f) scale = 1.0f;
    return clip_plane_distance(v, plane) >= -1e-6f * scale;
}

static gx_metal_vertex clip_lerp(const gx_metal_vertex *a,
                                 const gx_metal_vertex *b, float t) {
    gx_metal_vertex out;
    for (int i = 0; i < 4; i++) {
        out.position[i] = a->position[i] +
                          (b->position[i] - a->position[i]) * t;
        out.color[i] = a->color[i] + (b->color[i] - a->color[i]) * t;
        out.normal[i] = a->normal[i] +
                        (b->normal[i] - a->normal[i]) * t;
    }
    for (int i = 0; i < 2; i++)
        out.uv[i] = a->uv[i] + (b->uv[i] - a->uv[i]) * t;
    return out;
}

/* Clip one triangle; returns the polygon vertex count (0 when
 * wholly outside any plane), polygon in out[] in winding order. */
static unsigned clip_triangle(const gx_metal_vertex in[3],
                              gx_metal_vertex out[GX_CLIP_MAX_VERTICES]) {
    gx_metal_vertex poly[2][GX_CLIP_MAX_VERTICES];
    unsigned count = 3;
    for (int i = 0; i < 3; i++) {
        poly[0][i] = in[i];
        /* Snap epsilon-outside near-plane vertices onto z=-w so
         * window depth is exactly 0, not a negative rounding
         * residue (see clip_plane_inside). */
        float z = poly[0][i].position[2];
        float w = poly[0][i].position[3];
        if (w > 0.0f && z < -w && clip_plane_inside(&in[i], 4))
            poly[0][i].position[2] = -w;
    }
    for (int plane = 0; plane < 6 && count; plane++) {
        const gx_metal_vertex *src = poly[plane & 1];
        gx_metal_vertex *dst = poly[!(plane & 1)];
        unsigned dst_count = 0;
        for (unsigned i = 0; i < count; i++) {
            const gx_metal_vertex *cur = &src[i];
            const gx_metal_vertex *prev = &src[(i + count - 1) % count];
            float d_cur = clip_plane_distance(cur, plane);
            float d_prev = clip_plane_distance(prev, plane);
            int cur_in = clip_plane_inside(cur, plane);
            int prev_in = clip_plane_inside(prev, plane);
            if (cur_in != prev_in) {
                /* Edge crosses the plane; d_prev - d_cur is
                 * nonzero because the signs differ. */
                float t = d_prev / (d_prev - d_cur);
                dst[dst_count++] = clip_lerp(prev, cur, t);
            }
            if (cur_in) dst[dst_count++] = *cur;
        }
        count = dst_count;
    }
    /* Six planes (even) leave the result in poly[0]; an early
     * emptying plane leaves count 0, so poly[0] is never read
     * stale. */
    for (unsigned i = 0; i < count; i++) out[i] = poly[0][i];
    return count;
}

/* Rasterize one clipped triangle (w > 0, NDC inside the clip
 * volume). Returns 1 when it had finite nonzero area. */
static int rasterize_clipped_triangle(gx_softfb *fb,
                                      const gx_softfb_config *config,
                                      const gx_metal_vertex tri[3],
                                      const uint8_t *tex_rgba,
                                      unsigned tex_width,
                                      unsigned tex_height) {
    float sx[3], sy[3], sz[3], iw[3];
    for (int i = 0; i < 3; i++) {
        const float *p = tri[i].position;
        /* Clipping guarantees -w<=x,y<=w and -w<=z<=0; w == 0
         * survives only for a degenerate edge through the clip
         * origin, which has no finite NDC image. */
        if (!isfinite(p[0]) || !isfinite(p[1]) ||
            !isfinite(p[2]) || !isfinite(p[3]) || p[3] <= 0.0f)
            return 0;
        iw[i] = 1.0f / p[3];
        float ndc_x = p[0] * iw[i];
        float ndc_y = p[1] * iw[i];
        /* Window depth in [0,1]: 1 + z/w (near z=-w -> 0,
         * far z=0 -> 1), matching the cleared depth of 1 and
         * the GX compare-function ordering. */
        sz[i] = 1.0f + p[2] * iw[i];
        sx[i] = fb->viewport_x +
                (ndc_x * 0.5f + 0.5f) * fb->viewport_w;
        sy[i] = fb->viewport_y +
                (0.5f - ndc_y * 0.5f) * fb->viewport_h;
    }
    float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) -
                 (sy[1] - sy[0]) * (sx[2] - sx[0]);
    if (!isfinite(area) || area == 0.0f)
        return 0;
    float min_x = fminf(sx[0], fminf(sx[1], sx[2]));
    float max_x = fmaxf(sx[0], fmaxf(sx[1], sx[2]));
    float min_y = fminf(sy[0], fminf(sy[1], sy[2]));
    float max_y = fmaxf(sy[0], fmaxf(sy[1], sy[2]));
    int x0 = (int)floorf(min_x), x1 = (int)ceilf(max_x);
    int y0 = (int)floorf(min_y), y1 = (int)ceilf(max_y);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)fb->width) x1 = (int)fb->width;
    if (y1 > (int)fb->height) y1 = (int)fb->height;
    {   /* Bbox diagnostics (diag only): clamped area scanned
         * vs area falling outside the framebuffer. Raw extents
         * are clamped to a sane range before multiplying so a
         * huge guest viewport cannot overflow the counters. */
        double rx0 = floor((double)min_x), rx1 = ceil((double)max_x);
        double ry0 = floor((double)min_y), ry1 = ceil((double)max_y);
        if (rx0 < -1e6) rx0 = -1e6;
        if (ry0 < -1e6) ry0 = -1e6;
        if (rx1 > 1e6) rx1 = 1e6;
        if (ry1 > 1e6) ry1 = 1e6;
        uint64_t raw_area = (uint64_t)((rx1 - rx0) * (ry1 - ry0));
        uint64_t clamped_area = (x1 > x0 && y1 > y0)
            ? (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0) : 0;
        fb->diag.bbox_pixels += clamped_area;
        if (raw_area > clamped_area)
            fb->diag.bbox_outside_pixels += raw_area - clamped_area;
        if (!clamped_area)
            fb->diag.tris_bbox_outside++;
    }
    /* Scissor clip is per pixel, not a bbox intersect: the
     * hardware rect wraps modulo 1024 (scissor_contains), so
     * a rect partly or wholly past x/y=1024 can still cover
     * framebuffer pixels, and an off-screen rect must clip
     * everything instead of falling back to full-screen. */
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((sx[1] - px) * (sy[2] - py) -
                        (sy[1] - py) * (sx[2] - px)) / area;
            float w1 = ((sx[2] - px) * (sy[0] - py) -
                        (sy[2] - py) * (sx[0] - px)) / area;
            float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f)
                continue;
            /* Scissor test after the barycentric test so
             * scissor_rejected counts in-triangle pixel
             * centres, not bbox corners. */
            if (!scissor_contains(fb, x, y)) {
                fb->diag.scissor_rejected++;
                continue;
            }
            /* Perspective-correct interpolation weights. */
            float pw0 = w0 * iw[0], pw1 = w1 * iw[1],
                  pw2 = w2 * iw[2];
            float pw_sum = pw0 + pw1 + pw2;
            if (pw_sum == 0.0f)
                continue;
            pw0 /= pw_sum;
            pw1 /= pw_sum;
            pw2 /= pw_sum;
            float z = w0 * sz[0] + w1 * sz[1] + w2 * sz[2];
            size_t idx = (size_t)y * fb->width + x;

            float ras[4];
            for (int c = 0; c < 4; c++)
                ras[c] = pw0 * tri[0].color[c] +
                         pw1 * tri[1].color[c] +
                         pw2 * tri[2].color[c];
            float texel[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            if (tex_rgba) {
                float u = pw0 * tri[0].uv[0] +
                          pw1 * tri[1].uv[0] +
                          pw2 * tri[2].uv[0];
                float v = pw0 * tri[0].uv[1] +
                          pw1 * tri[1].uv[1] +
                          pw2 * tri[2].uv[1];
                /* STQ texgen with q == 0 (or a guest uv at the
                 * float limit) can yield inf/NaN; sample texel
                 * (0,0) instead of casting NaN to an index. */
                if (!isfinite(u)) u = 0.0f;
                if (!isfinite(v)) v = 0.0f;
                /* Wrap per BP mode0 (legacy: repeat). Clamp
                 * textures previously repeated, smearing edge
                 * texels across UV>1 regions. */
                unsigned ws = config->configured ? config->wrap_s : 1;
                unsigned wt = config->configured ? config->wrap_t : 1;
                if (ws == 0) u = fminf(fmaxf(u, 0.0f), 0.99999f);
                else if (ws == 2) { float m=fmodf(fabsf(u),2.0f); u = m>1.0f?2.0f-m:m; if(u>=1.0f)u=0.99999f; }
                else u -= floorf(u);
                if (wt == 0) v = fminf(fmaxf(v, 0.0f), 0.99999f);
                else if (wt == 2) { float m=fmodf(fabsf(v),2.0f); v = m>1.0f?2.0f-m:m; if(v>=1.0f)v=0.99999f; }
                else v -= floorf(v);
                if (config->configured && config->mag_linear) {
                    /* Bilinear mag filter (BP mode0 bit4);
                     * nearest-only sampling aliased scaled
                     * movie/background quads. Texel centers
                     * at (i+0.5)/dim, edges clamped. */
                    float fx = u * tex_width - 0.5f;
                    float fy = v * tex_height - 0.5f;
                    int ix = (int)floorf(fx), iy = (int)floorf(fy);
                    float ax = fx - ix, ay = fy - iy;
                    for (int c = 0; c < 4; c++) {
                        float sum = 0.0f;
                        for (int j = 0; j < 2; j++)
                            for (int i = 0; i < 2; i++) {
                                int sx2 = ix + i, sy2 = iy + j;
                                if (sx2 < 0) sx2 = 0;
                                if (sy2 < 0) sy2 = 0;
                                if (sx2 >= (int)tex_width)
                                    sx2 = (int)tex_width - 1;
                                if (sy2 >= (int)tex_height)
                                    sy2 = (int)tex_height - 1;
                                sum += (i ? ax : 1.0f - ax) *
                                       (j ? ay : 1.0f - ay) *
                                       tex_rgba[((size_t)sy2 *
                                                 tex_width + sx2) *
                                                    4 + c];
                            }
                        texel[c] = sum / 255.0f;
                    }
                } else {
                    unsigned tx = (unsigned)(u * tex_width);
                    unsigned ty = (unsigned)(v * tex_height);
                    if (tx >= tex_width) tx = tex_width - 1;
                    if (ty >= tex_height) ty = tex_height - 1;
                    const uint8_t *sample =
                        tex_rgba + ((size_t)ty * tex_width + tx) * 4;
                    for (int c = 0; c < 4; c++)
                        texel[c] = sample[c] / 255.0f;
                }
            }

            float rgba[4];
            if (config->configured) {
                tev_evaluate(&config->tev, ras, texel, rgba);
            } else {
                /* Legacy: vertex color x texture (when bound). */
                for (int c = 0; c < 4; c++)
                    rgba[c] = ras[c] *
                              (tex_rgba ? texel[c] : 1.0f);
            }

            /* Diagnostics: pre-blend, before any discard. */
            unsigned alpha8 =
                (unsigned)(clamp01(rgba[3]) * 255.0f + 0.5f);
            fb->diag.fragments++;
            fb->diag.alpha_hist[alpha8 == 0 ? 0
                                : alpha8 < 128 ? 1
                                : alpha8 < 255 ? 2 : 3]++;
            if (rgba[0] > 0.0f || rgba[1] > 0.0f ||
                rgba[2] > 0.0f)
                fb->diag.frag_nonblack++;

            if (config->configured &&
                !gx_alpha_test_passes(&config->alpha_test, alpha8)) {
                fb->diag.alpha_discards++;
                continue;
            }
            int depth_pass;
            if (config->configured) {
                depth_pass = !config->pe.depth_test_enabled ||
                    gx_compare(config->pe.depth_func, z,
                               fb->depth[idx]);
            } else {
                depth_pass = z < fb->depth[idx];
            }
            if (!depth_pass) {
                fb->diag.depth_rejects++;
                continue;
            }

            float src_alpha = clamp01(rgba[3]);
            float dst_alpha = fb->alpha[idx] / 255.0f;
            int color_write = !config->configured ||
                              config->pe.color_write_enabled;
            if (!color_write)
                fb->diag.color_write_suppressed++;
            for (int c = 0; c < 3; c++) {
                if (!color_write)
                    break;
                float src = clamp01(rgba[c]);
                float dst = fb->rgb[3 * idx + c] / 255.0f;
                float out;
                if (!config->configured) {
                    out = src * src_alpha +
                          dst * (1.0f - src_alpha);
                } else if (!config->pe.blend_enabled) {
                    out = src;
                } else {
                    float sf = blend_factor(
                        config->pe.src_factor, src,
                        src_alpha, dst_alpha);
                    float df = blend_factor(
                        config->pe.dst_factor, src,
                        src_alpha, dst_alpha);
                    out = config->pe.blend_subtract
                              ? dst * df - src * sf
                              : src * sf + dst * df;
                }
                fb->rgb[3 * idx + c] =
                    (uint8_t)(clamp01(out) * 255.0f + 0.5f);
            }
            if (config->configured &&
                !config->pe.alpha_write_enabled)
                fb->diag.alpha_write_suppressed++;
            if (!config->configured ||
                config->pe.alpha_write_enabled) {
                float out_alpha;
                if (!config->configured) {
                    out_alpha = src_alpha +
                        dst_alpha * (1.0f - src_alpha);
                } else if (!config->pe.blend_enabled) {
                    out_alpha = src_alpha;
                } else {
                    float sf = blend_factor(
                        config->pe.src_factor, src_alpha,
                        src_alpha, dst_alpha);
                    float df = blend_factor(
                        config->pe.dst_factor, src_alpha,
                        src_alpha, dst_alpha);
                    out_alpha = config->pe.blend_subtract
                        ? dst_alpha * df - src_alpha * sf
                        : src_alpha * sf + dst_alpha * df;
                }
                fb->alpha[idx] = (uint8_t)(
                    clamp01(out_alpha) * 255.0f + 0.5f);
            }
            if (!config->configured ||
                config->pe.depth_write_enabled)
                fb->depth[idx] = z;
            fb->pixels_written++;
            fb->diag.pixels_written++;
        }
    }

    return 1;
}


/* ---- Per-draw state buckets (gx_softfb.h diag) ----
 * The bucket for a draw is resolved before rasterizing and
 * credited afterwards with the diag-counter deltas the draw
 * produced, so the rasterizer itself only maintains totals. */
static void diag_state_from_draw(const gx_softfb *fb,
                                 unsigned tex_valid,
                                 unsigned tex_width,
                                 unsigned tex_height,
                                 gx_softfb_diag_state *out) {
    const gx_softfb_config *config = &fb->config;
    memset(out, 0, sizeof *out);
    out->configured = config->configured != 0;
    out->viewport_x = fb->viewport_x;
    out->viewport_y = fb->viewport_y;
    out->viewport_w = fb->viewport_w;
    out->viewport_h = fb->viewport_h;
    out->scissor_x0 = fb->scissor_x0;
    out->scissor_y0 = fb->scissor_y0;
    out->scissor_x1 = fb->scissor_x1;
    out->scissor_y1 = fb->scissor_y1;
    out->stage0_mode = gx_softfb_stage0_mode_name(fb);
    out->tex_valid = tex_valid;
    out->tex_width = tex_width;
    out->tex_height = tex_height;
    if (config->configured) {
        out->bp_genmode = config->bp_genmode;
        out->bp_scissor_tl = config->bp_scissor_tl;
        out->bp_scissor_br = config->bp_scissor_br;
        out->bp_scissor_offset = config->bp_scissor_offset;
        out->bp_alphafunc = config->bp_alphafunc;
        out->bp_zmode = config->bp_zmode;
        out->bp_cmode0 = config->bp_cmode0;
        out->bp_tev0_color = config->bp_tev0_color;
        out->bp_tev0_alpha = config->bp_tev0_alpha;
        out->tev_stages = config->tev.stage_count;
        out->alpha_comp0 = config->alpha_test.comp0;
        out->alpha_comp1 = config->alpha_test.comp1;
        out->alpha_logic = config->alpha_test.logic;
        out->alpha_ref0 = config->alpha_test.ref0;
        out->alpha_ref1 = config->alpha_test.ref1;
        out->depth_test = config->pe.depth_test_enabled != 0;
        out->depth_func = config->pe.depth_func;
        out->depth_write = config->pe.depth_write_enabled != 0;
        out->color_write = config->pe.color_write_enabled != 0;
        out->alpha_write = config->pe.alpha_write_enabled != 0;
        out->blend_enabled = config->pe.blend_enabled != 0;
        out->blend_subtract = config->pe.blend_subtract != 0;
        out->blend_src = config->pe.src_factor;
        out->blend_dst = config->pe.dst_factor;
    } else { /* legacy effective PE state, raw BP stays zero */
        out->alpha_comp0 = out->alpha_comp1 = 7; /* always */
        out->depth_test = 1;
        out->depth_func = 1; /* less */
        out->depth_write = 1;
        out->color_write = out->alpha_write = 1;
        out->blend_enabled = 1;
        out->blend_src = 4; /* src alpha */
        out->blend_dst = 5; /* one minus src alpha */
    }
}

static int diag_state_same_key(const gx_softfb_diag_state *a,
                               const gx_softfb_diag_state *b) {
    return a->configured == b->configured &&
           a->viewport_x == b->viewport_x &&
           a->viewport_y == b->viewport_y &&
           a->viewport_w == b->viewport_w &&
           a->viewport_h == b->viewport_h &&
           a->scissor_x0 == b->scissor_x0 &&
           a->scissor_y0 == b->scissor_y0 &&
           a->scissor_x1 == b->scissor_x1 &&
           a->scissor_y1 == b->scissor_y1 &&
           a->bp_genmode == b->bp_genmode &&
           a->bp_scissor_tl == b->bp_scissor_tl &&
           a->bp_scissor_br == b->bp_scissor_br &&
           a->bp_scissor_offset == b->bp_scissor_offset &&
           a->bp_alphafunc == b->bp_alphafunc &&
           a->bp_zmode == b->bp_zmode &&
           a->bp_cmode0 == b->bp_cmode0 &&
           a->bp_tev0_color == b->bp_tev0_color &&
           a->bp_tev0_alpha == b->bp_tev0_alpha &&
           a->tex_valid == b->tex_valid;
}

/* Snapshot of the diag totals one draw can move, for bucket
 * delta crediting. */
typedef struct {
    uint64_t tris_drawn, tris_skipped, tris_partially_clipped;
    uint64_t tris_clipped_away, fragments, frag_nonblack;
    uint64_t alpha_hist[4], alpha_discards, depth_rejects;
    uint64_t color_write_suppressed, alpha_write_suppressed;
    uint64_t scissor_rejected, bbox_outside_pixels;
    uint64_t pixels_written;
} diag_totals_snapshot;

static diag_totals_snapshot diag_snapshot(const gx_softfb_diag *d) {
    diag_totals_snapshot snap;
    snap.tris_drawn = d->tris_drawn;
    snap.tris_skipped = d->tris_skipped;
    snap.tris_partially_clipped = d->tris_partially_clipped;
    snap.tris_clipped_away = d->tris_clipped_away;
    snap.fragments = d->fragments;
    snap.frag_nonblack = d->frag_nonblack;
    for (int i = 0; i < 4; i++) snap.alpha_hist[i] = d->alpha_hist[i];
    snap.alpha_discards = d->alpha_discards;
    snap.depth_rejects = d->depth_rejects;
    snap.color_write_suppressed = d->color_write_suppressed;
    snap.alpha_write_suppressed = d->alpha_write_suppressed;
    snap.scissor_rejected = d->scissor_rejected;
    snap.bbox_outside_pixels = d->bbox_outside_pixels;
    snap.pixels_written = d->pixels_written;
    return snap;
}

static void diag_bbox_add(unsigned *clip_valid, float clip_min[4],
                          float clip_max[4], unsigned *ndc_valid,
                          float ndc_min[3], float ndc_max[3],
                          uint64_t *vertices,
                          uint64_t *w_nonpositive,
                          const gx_metal_vertex *v) {
    (*vertices)++;
    int finite = 1;
    for (int c = 0; c < 4; c++)
        if (!isfinite(v->position[c])) finite = 0;
    if (!finite) return;
    if (!*clip_valid) {
        for (int c = 0; c < 4; c++)
            clip_min[c] = clip_max[c] = v->position[c];
        *clip_valid = 1;
    } else {
        for (int c = 0; c < 4; c++) {
            if (v->position[c] < clip_min[c])
                clip_min[c] = v->position[c];
            if (v->position[c] > clip_max[c])
                clip_max[c] = v->position[c];
        }
    }
    float w = v->position[3];
    if (w <= 0.0f) {
        (*w_nonpositive)++;
        return;
    }
    if (!*ndc_valid) {
        for (int c = 0; c < 3; c++)
            ndc_min[c] = ndc_max[c] = v->position[c] / w;
        *ndc_valid = 1;
    } else {
        for (int c = 0; c < 3; c++) {
            float n = v->position[c] / w;
            if (n < ndc_min[c]) ndc_min[c] = n;
            if (n > ndc_max[c]) ndc_max[c] = n;
        }
    }
}

/* Credit one draw record's transform to a bucket (or overflow):
 * raw bbox aggregates across draws, PN/projection/viewport-raw
 * are first-seen only (gx_softfb.h). Diagnostics only; the
 * bucket key (diag_state_same_key) deliberately ignores all of
 * this, so bucket assignment is unchanged. */
static float diag_xf_float(uint32_t bits) {
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static void diag_transform_credit(gx_softfb_diag_transform *dst,
                                  const gx_draw_record *record) {
    if (!record)
        return;
    dst->raw_vertices += record->source_vertices;
    if (record->raw_pos_valid) {
        if (!dst->raw_bbox_valid) {
            for (int c = 0; c < 3; c++) {
                dst->raw_min[c] = record->raw_pos_min[c];
                dst->raw_max[c] = record->raw_pos_max[c];
            }
            dst->raw_bbox_valid = 1;
        } else {
            for (int c = 0; c < 3; c++) {
                if (record->raw_pos_min[c] < dst->raw_min[c])
                    dst->raw_min[c] = record->raw_pos_min[c];
                if (record->raw_pos_max[c] > dst->raw_max[c])
                    dst->raw_max[c] = record->raw_pos_max[c];
            }
        }
    }
    if (dst->valid)
        return; /* first-seen transform already stored */
    dst->valid = 1;
    dst->pn_matrix_count = record->matrix_count > 10
                               ? 10 : record->matrix_count;
    memcpy(dst->pn_matrix_ids, record->matrix_ids,
           dst->pn_matrix_count);
    dst->pn_matrix_invalid = record->matrix_invalid;
    if (record->matrix_count > 0)
        memcpy(dst->pn_matrix, record->pos_matrix[0],
               sizeof dst->pn_matrix);
    for (int i = 0; i < 6; i++) {
        dst->proj_params[i] =
            diag_xf_float(record->state.xf_misc[0x20 + i]);
        dst->viewport_raw[i] =
            diag_xf_float(record->state.xf_misc[0x1a + i]);
    }
    dst->proj_mode = record->state.xf_misc[0x26];
}

static void draw_triangles_record(gx_softfb *fb,
                                  const gx_metal_vertex *vertices,
                                  size_t count,
                                  const uint8_t *tex_rgba,
                                  unsigned tex_width,
                                  unsigned tex_height,
                                  const gx_draw_record *record) {
    if (!fb || !fb->rgb || !vertices)
        return;
    if (!tex_width || !tex_height)
        tex_rgba = NULL;
    fb->diag.tex_valid = tex_rgba != NULL;
    fb->diag.tex_width = tex_rgba ? tex_width : 0;
    fb->diag.tex_height = tex_rgba ? tex_height : 0;
    const gx_softfb_config *config = &fb->config;
    if (config->configured && config->tev.compare_unsupported)
        fb->diag.compare_unsupported_draws++;
    /* Resolve this draw's state bucket (or overflow) and
     * snapshot totals for delta crediting after the draw. */
    gx_softfb_diag_state draw_state;
    diag_state_from_draw(fb, tex_rgba != NULL,
                         tex_rgba ? tex_width : 0,
                         tex_rgba ? tex_height : 0, &draw_state);
    gx_softfb_diag_state *bucket = NULL;
    for (unsigned i = 0; i < fb->diag.state_bucket_count; i++)
        if (diag_state_same_key(&fb->diag.state_buckets[i],
                                &draw_state)) {
            bucket = &fb->diag.state_buckets[i];
            break;
        }
    if (!bucket &&
        fb->diag.state_bucket_count < GX_SOFTFB_DIAG_STATE_BUCKETS) {
        bucket = &fb->diag.state_buckets[fb->diag.state_bucket_count++];
        *bucket = draw_state;
    }
    if (bucket) {
        bucket->draws++;
        bucket->tex_width = draw_state.tex_width;
        bucket->tex_height = draw_state.tex_height;
        fb->diag.last_state_bucket_plus1 =
            (unsigned)(bucket - fb->diag.state_buckets) + 1;
        diag_transform_credit(&bucket->xform, record);
    } else {
        fb->diag.state_bucket_overflow_draws++;
        fb->diag.last_state_bucket_plus1 =
            GX_SOFTFB_DIAG_STATE_BUCKETS + 1;
        diag_transform_credit(&fb->diag.overflow_xform, record);
    }
    fb->diag.draws++;
    if (config->configured)
        fb->diag.draws_configured++;
    if (tex_rgba)
        fb->diag.draws_tex_valid++;
    else
        fb->diag.draws_tex_invalid++;
    diag_totals_snapshot before = diag_snapshot(&fb->diag);
    for (size_t t = 0; t + 2 < count; t += 3) {
        for (int i = 0; i < 3; i++) {
            diag_bbox_add(&fb->diag.clip_bbox_valid,
                          fb->diag.clip_min, fb->diag.clip_max,
                          &fb->diag.ndc_bbox_valid,
                          fb->diag.ndc_min, fb->diag.ndc_max,
                          &fb->diag.clip_vertices,
                          &fb->diag.clip_w_nonpositive,
                          &vertices[t + i]);
            if (bucket)
                diag_bbox_add(&bucket->clip_bbox_valid,
                              bucket->clip_min, bucket->clip_max,
                              &bucket->ndc_bbox_valid,
                              bucket->ndc_min, bucket->ndc_max,
                              &bucket->clip_vertices,
                              &bucket->clip_w_nonpositive,
                              &vertices[t + i]);
            else
                diag_bbox_add(&fb->diag.overflow_clip_bbox_valid,
                              fb->diag.overflow_clip_min,
                              fb->diag.overflow_clip_max,
                              &fb->diag.overflow_ndc_bbox_valid,
                              fb->diag.overflow_ndc_min,
                              fb->diag.overflow_ndc_max,
                              &fb->diag.overflow_clip_vertices,
                              &fb->diag.overflow_clip_w_nonpositive,
                              &vertices[t + i]);
        }
        fb->diag.tris_in++;
        if (bucket)
            bucket->tris_in++;
        int finite = 1;
        for (int i = 0; i < 3; i++)
            for (int c = 0; c < 4; c++)
                if (!isfinite(vertices[t + i].position[c]))
                    finite = 0;
        if (!finite) {
            fb->triangles_skipped++;
            fb->diag.tris_skipped++;
            fb->diag.tris_nonfinite++;
            continue;
        }
        int clipped = 0;
        for (int i = 0; i < 3 && !clipped; i++)
            for (int plane = 0; plane < 6; plane++)
                if (!clip_plane_inside(&vertices[t + i], plane))
                    clipped = 1;
        gx_metal_vertex polygon[GX_CLIP_MAX_VERTICES];
        unsigned polygon_count = clip_triangle(&vertices[t], polygon);
        if (polygon_count < 3) {
            /* Wholly outside the clip volume (e.g. behind the
             * camera): hardware clips it away entirely. */
            fb->triangles_skipped++;
            fb->diag.tris_skipped++;
            fb->diag.tris_clipped_away++;
            continue;
        }
        if (clipped)
            fb->diag.tris_partially_clipped++;
        /* Fan-triangulate the clipped polygon, preserving
         * winding. triangles_drawn counts rasterized fan
         * triangles; a source triangle whose clipped polygon is
         * entirely degenerate counts once as skipped. */
        unsigned drawn = 0;
        for (unsigned i = 1; i + 1 < polygon_count; i++) {
            gx_metal_vertex fan[3] = {polygon[0], polygon[i],
                                      polygon[i + 1]};
            drawn += (unsigned)rasterize_clipped_triangle(
                fb, config, fan, tex_rgba, tex_width, tex_height);
        }
        if (drawn) {
            fb->triangles_drawn += drawn;
            fb->diag.tris_drawn += drawn;
        } else {
            fb->triangles_skipped++;
            fb->diag.tris_skipped++;
            fb->diag.tris_degenerate++;
        }
    }
    /* Credit the draw's counter deltas to its bucket, or to
     * the overflow totals when no bucket was available. */
    diag_totals_snapshot after = diag_snapshot(&fb->diag);
    if (bucket) {
        bucket->tris_drawn += after.tris_drawn - before.tris_drawn;
        bucket->tris_skipped +=
            after.tris_skipped - before.tris_skipped;
        bucket->tris_partially_clipped +=
            after.tris_partially_clipped -
            before.tris_partially_clipped;
        bucket->tris_clipped_away +=
            after.tris_clipped_away - before.tris_clipped_away;
        bucket->fragments += after.fragments - before.fragments;
        bucket->frag_nonblack +=
            after.frag_nonblack - before.frag_nonblack;
        for (int i = 0; i < 4; i++)
            bucket->alpha_hist[i] +=
                after.alpha_hist[i] - before.alpha_hist[i];
        bucket->alpha_discards +=
            after.alpha_discards - before.alpha_discards;
        bucket->depth_rejects +=
            after.depth_rejects - before.depth_rejects;
        bucket->color_write_suppressed +=
            after.color_write_suppressed -
            before.color_write_suppressed;
        bucket->alpha_write_suppressed +=
            after.alpha_write_suppressed -
            before.alpha_write_suppressed;
        bucket->scissor_rejected +=
            after.scissor_rejected - before.scissor_rejected;
        bucket->bbox_outside_pixels +=
            after.bbox_outside_pixels - before.bbox_outside_pixels;
        bucket->pixels_written +=
            after.pixels_written - before.pixels_written;
    } else {
        fb->diag.state_bucket_overflow_fragments +=
            after.fragments - before.fragments;
        fb->diag.state_bucket_overflow_frag_nonblack +=
            after.frag_nonblack - before.frag_nonblack;
        fb->diag.state_bucket_overflow_alpha_discards +=
            after.alpha_discards - before.alpha_discards;
        fb->diag.state_bucket_overflow_depth_rejects +=
            after.depth_rejects - before.depth_rejects;
        fb->diag.state_bucket_overflow_scissor_rejected +=
            after.scissor_rejected - before.scissor_rejected;
        fb->diag.state_bucket_overflow_pixels_written +=
            after.pixels_written - before.pixels_written;
    }
}

void gx_softfb_draw_triangles(gx_softfb *fb,
                              const gx_metal_vertex *vertices,
                              size_t count,
                              const uint8_t *tex_rgba,
                              unsigned tex_width, unsigned tex_height) {
    /* No draw record: bucket transform diagnostics stay
     * invalid for draws made through this entry point. */
    draw_triangles_record(fb, vertices, count, tex_rgba,
                          tex_width, tex_height, NULL);
}

uint64_t gx_softfb_nonblank_pixels(const gx_softfb *fb,
                                   uint8_t r, uint8_t g, uint8_t b) {
    if (!fb || !fb->rgb)
        return 0;
    uint64_t count = 0;
    size_t pixels = (size_t)fb->width * fb->height;
    for (size_t i = 0; i < pixels; i++)
        if (fb->rgb[3 * i] != r || fb->rgb[3 * i + 1] != g ||
            fb->rgb[3 * i + 2] != b)
            count++;
    return count;
}

unsigned gx_softfb_unique_colors(const gx_softfb *fb, int xfb);
int gx_softfb_efb_copy(gx_softfb *fb, unsigned src_x, unsigned src_y,
                       unsigned width, unsigned height,
                       int clear_after, uint8_t clear_r,
                       uint8_t clear_g, uint8_t clear_b,
                       uint8_t clear_alpha) {
    if (!fb || !fb->rgb || !width || !height ||
        src_x >= fb->width || src_y >= fb->height)
        return -1;
    if (width > fb->width - src_x) width = fb->width - src_x;
    if (height > fb->height - src_y) height = fb->height - src_y;
    uint8_t *rgb = malloc((size_t)width * height * 3);
    uint8_t *alpha = malloc((size_t)width * height);
    if (!rgb || !alpha) {
        free(rgb);
        free(alpha);
        return -1;
    }
    for (unsigned y = 0; y < height; y++) {
        size_t src = (size_t)(src_y + y) * fb->width + src_x;
        memcpy(rgb + (size_t)y * width * 3, fb->rgb + src * 3,
               (size_t)width * 3);
        memcpy(alpha + (size_t)y * width, fb->alpha + src, width);
    }
    free(fb->xfb_rgb);
    free(fb->xfb_alpha);
    fb->xfb_rgb = rgb;
    fb->xfb_alpha = alpha;
    fb->xfb_width = width;
    fb->xfb_height = height;
    fb->xfb_valid = 1;
    fb->diag.efb_copies++;
    fb->diag.xfb_presents++;
    /* Pre-clear EFB content: distinguishes "draws never landed"
     * from "copy+clear legitimately left a uniform EFB". */
    fb->diag.last_copy_efb_unique = gx_softfb_unique_colors(fb, 0);
    fb->diag.last_copy_efb_nonblank =
        gx_softfb_nonblank_pixels(fb, 0, 0, 0);
    {   /* Pre-clear EFB rect vs XFB snapshot comparison. */
        gx_softfb_copy_stats *cs = &fb->diag.last_copy_stats;
        memset(cs, 0, sizeof *cs);
        cs->width = width; cs->height = height;
        cs->efb_hash = cs->xfb_hash = 1469598103934665603ull;
        static uint8_t *seen; /* 4 quadrants x 2^24-bit bitmaps */
        if (!seen) seen = calloc(5, 1u << 21);
        if (seen) memset(seen, 0, 5u << 21);
        for (unsigned y = 0; y < height; y++)
            for (unsigned x = 0; x < width; x++) {
                const uint8_t *e = fb->rgb +
                    ((size_t)(src_y + y) * fb->width + src_x + x) * 3;
                const uint8_t *s = rgb + ((size_t)y * width + x) * 3;
                if (memcmp(e, s, 3)) cs->diff_pixels++;
                for (int k = 0; k < 3; k++) {
                    cs->efb_hash = (cs->efb_hash ^ e[k]) * 1099511628211ull;
                    cs->xfb_hash = (cs->xfb_hash ^ s[k]) * 1099511628211ull;
                }
                unsigned q = (y * 2 >= height ? 2 : 0) +
                             (x * 2 >= width ? 1 : 0);
                unsigned band = height ? (y * 8) / height : 0;
                if (band > 7) band = 7;
                if (e[0] || e[1] || e[2]) {
                    cs->efb_nonblank++; cs->efb_quad_nonblank[q]++;
                    cs->efb_band_nonblank[band]++;
                }
                if (s[0] || s[1] || s[2]) {
                    cs->xfb_nonblank++; cs->xfb_quad_nonblank[q]++;
                    cs->xfb_band_nonblank[band]++;
                }
                if (seen) {
                    unsigned ce = (e[0] << 16) | (e[1] << 8) | e[2];
                    unsigned cx = (s[0] << 16) | (s[1] << 8) | s[2];
                    uint8_t *all = seen + (size_t)4 * (1u << 21);
                    if (!(all[ce >> 3] & (1u << (ce & 7)))) {
                        all[ce >> 3] |= 1u << (ce & 7);
                        cs->efb_unique++;
                    }
                    (void)cx;
                }
            }
        /* XFB quadrant unique: second pass, bitmaps reused. */
        if (seen) {
            memset(seen, 0, 5u << 21);
            for (unsigned y = 0; y < height; y++)
                for (unsigned x = 0; x < width; x++) {
                    const uint8_t *s = rgb + ((size_t)y * width + x) * 3;
                    unsigned q = (y * 2 >= height ? 2 : 0) +
                                 (x * 2 >= width ? 1 : 0);
                    unsigned c = (s[0] << 16) | (s[1] << 8) | s[2];
                    uint8_t *map = seen + (size_t)q * (1u << 21);
                    if (!(map[c >> 3] & (1u << (c & 7)))) {
                        map[c >> 3] |= 1u << (c & 7);
                        cs->xfb_quad_unique[q]++;
                    }
                    uint8_t *all = seen + (size_t)4 * (1u << 21);
                    if (!(all[c >> 3] & (1u << (c & 7)))) {
                        all[c >> 3] |= 1u << (c & 7);
                        cs->xfb_unique++;
                    }
                }
        }
        fb->diag.copies_compared++;
        fb->diag.total_diff_pixels += cs->diff_pixels;
    }
    if (clear_after) {
        for (unsigned y = 0; y < height; y++)
            for (unsigned x = 0; x < width; x++) {
                size_t idx = (size_t)(src_y + y) * fb->width +
                             src_x + x;
                fb->rgb[3 * idx] = clear_r;
                fb->rgb[3 * idx + 1] = clear_g;
                fb->rgb[3 * idx + 2] = clear_b;
                fb->alpha[idx] = clear_alpha;
                fb->depth[idx] = 1.0f;
            }
        if (src_x == 0 && src_y == 0 && width == fb->width &&
            height == fb->height) {
            fb->clear_r = clear_r;
            fb->clear_g = clear_g;
            fb->clear_b = clear_b;
        }
    }
    return 0;
}

uint64_t gx_softfb_xfb_nonblank_pixels(const gx_softfb *fb,
                                       uint8_t r, uint8_t g,
                                       uint8_t b) {
    if (!fb || !fb->xfb_valid || !fb->xfb_rgb)
        return 0;
    uint64_t count = 0;
    size_t pixels = (size_t)fb->xfb_width * fb->xfb_height;
    for (size_t i = 0; i < pixels; i++)
        if (fb->xfb_rgb[3 * i] != r || fb->xfb_rgb[3 * i + 1] != g ||
            fb->xfb_rgb[3 * i + 2] != b)
            count++;
    return count;
}

static int write_ppm_rgb(const uint8_t *rgb, unsigned width,
                         unsigned height, const char *path) {
    if (!rgb || !path)
        return -1;
    FILE *out = fopen(path, "wb");
    if (!out)
        return -1;
    int ok = fprintf(out, "P6\n%u %u\n255\n", width, height) > 0 &&
             fwrite(rgb, 1, (size_t)width * height * 3, out) ==
                 (size_t)width * height * 3;
    if (fclose(out) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

int gx_softfb_write_ppm(const gx_softfb *fb, const char *path) {
    if (!fb)
        return -1;
    return write_ppm_rgb(fb->rgb, fb->width, fb->height, path);
}

int gx_softfb_write_xfb_ppm(const gx_softfb *fb, const char *path) {
    if (!fb || !fb->xfb_valid)
        return -1;
    return write_ppm_rgb(fb->xfb_rgb, fb->xfb_width, fb->xfb_height,
                         path);
}

void gx_softfb_draw_record(gx_softfb *fb,
                           const gx_metal_vertex *vertices,
                           const gx_draw_record *record,
                           const uint8_t *tex_rgba,
                           unsigned tex_width, unsigned tex_height) {
    if (!fb || !vertices || !record)
        return;
    /* Retain record config after draw for capture diagnostics
     * (stage0/blend must name last record, not legacy). */
    float svx = fb->viewport_x, svy = fb->viewport_y;
    float svw = fb->viewport_w, svh = fb->viewport_h;
    int ssx0 = fb->scissor_x0, ssy0 = fb->scissor_y0;
    int ssx1 = fb->scissor_x1, ssy1 = fb->scissor_y1;
    gx_fifo_state state;
    gx_draw_snapshot_state(record, &state);
    gx_softfb_set_state(fb, &state);
    /* Viewport from snapshot XF 0x101A-0x101F (xf_misc[0x1A..]). */
    float raw[6], vx, vy, vw, vh;
    for (int i = 0; i < 6; i++) {
        uint32_t bits = record->state.xf_misc[0x1a + i];
        memcpy(&raw[i], &bits, sizeof raw[i]);
    }
    gx_decode_viewport(raw, &vx, &vy, &vw, &vh);
    /* Honour the decoded viewport exactly (gx_softfb_set_viewport
     * restores full-framebuffer only for non-positive/non-finite
     * sizes, i.e. never-written XF viewport registers). A size
     * cap here silently un-clipped large guest viewports. */
    gx_softfb_set_viewport(fb, vx, vy, vw, vh);
    int x0, y0, x1, y1;
    gx_decode_scissor(state.bp[0x20], state.bp[0x21], state.bp[0x59],
                      &x0, &y0, &x1, &y1, NULL, NULL);
    /* Honour the decoded scissor exactly, including rects that
     * wrap modulo 1024 or miss the framebuffer entirely
     * (scissor_contains). Only the never-written all-zero
     * register state (linear rect 0,0,0,0) means "no scissor
     * configured yet" and keeps the full-framebuffer default;
     * substituting full-screen for any other off-screen rect
     * un-clipped draws the guest had scissored away. */
    if (state.bp[0x20] || state.bp[0x21] || state.bp[0x59])
        gx_softfb_set_scissor(fb, x0, y0, x1, y1);
    else
        gx_softfb_set_scissor(fb, 0, 0, (int)fb->width - 1,
                              (int)fb->height - 1);
    draw_triangles_record(fb, vertices + record->vertex_start,
                          record->vertex_count, tex_rgba,
                          tex_width, tex_height, record);
    fb->viewport_x = svx; fb->viewport_y = svy;
    fb->viewport_w = svw; fb->viewport_h = svh;
    fb->scissor_x0 = ssx0; fb->scissor_y0 = ssy0;
    fb->scissor_x1 = ssx1; fb->scissor_y1 = ssy1;
}

unsigned gx_softfb_unique_colors(const gx_softfb *fb, int xfb) {
    if (!fb) return 0;
    const uint8_t *rgb = xfb ? fb->xfb_rgb : fb->rgb;
    unsigned w = xfb ? fb->xfb_width : fb->width;
    unsigned h = xfb ? fb->xfb_height : fb->height;
    if (!rgb || !w || !h) return 0;
    static uint8_t seen[1 << 21]; /* 24-bit color bitmap /8 */
    memset(seen, 0, sizeof seen);
    unsigned unique = 0;
    for (size_t i = 0; i < (size_t)w * h; i++) {
        unsigned c = ((unsigned)rgb[3*i] << 16) | ((unsigned)rgb[3*i+1] << 8) | rgb[3*i+2];
        if (!(seen[c >> 3] & (1u << (c & 7)))) { seen[c >> 3] |= 1u << (c & 7); unique++; }
    }
    return unique;
}

static int clamp255(int v){return v<0?0:v>255?255:v;}
int gx_yuv422_encode(const uint8_t *rgb, unsigned width, unsigned height,
                     unsigned stride_bytes, uint8_t *out, size_t out_cap) {
    if (!rgb || !out || !width || !height || (width & 1)) return -1;
    if (!stride_bytes) stride_bytes = width * 2;
    if (stride_bytes < width * 2 || out_cap < (size_t)stride_bytes * height)
        return -1;
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x += 2) {
            const uint8_t *p0 = rgb + ((size_t)y * width + x) * 3;
            const uint8_t *p1 = p0 + 3;
            int y0 = 16 + (66*p0[0] + 129*p0[1] + 25*p0[2] + 128) / 256;
            int y1 = 16 + (66*p1[0] + 129*p1[1] + 25*p1[2] + 128) / 256;
            int r = (p0[0] + p1[0]) / 2, g = (p0[1] + p1[1]) / 2,
                b = (p0[2] + p1[2]) / 2;
            int cb = 128 + (-38*r - 74*g + 112*b + 128) / 256;
            int cr = 128 + (112*r - 94*g - 18*b + 128) / 256;
            uint8_t *o = out + (size_t)y * stride_bytes + x * 2;
            o[0] = (uint8_t)clamp255(y0); o[1] = (uint8_t)clamp255(cb);
            o[2] = (uint8_t)clamp255(y1); o[3] = (uint8_t)clamp255(cr);
        }
    return 0;
}
int gx_yuv422_decode(const uint8_t *yuv, unsigned width, unsigned height,
                     unsigned stride_bytes, uint8_t *rgb, size_t rgb_cap) {
    if (!yuv || !rgb || !width || !height || (width & 1)) return -1;
    if (!stride_bytes) stride_bytes = width * 2;
    if (stride_bytes < width * 2 || rgb_cap < (size_t)width * height * 3)
        return -1;
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x += 2) {
            const uint8_t *i = yuv + (size_t)y * stride_bytes + x * 2;
            for (int k = 0; k < 2; k++) {
                int yy = (i[k*2] - 16) * 298 / 256;
                int cb = i[1] - 128, cr = i[3] - 128;
                uint8_t *p = rgb + ((size_t)y * width + x + k) * 3;
                p[0] = (uint8_t)clamp255(yy + 409 * cr / 256);
                p[1] = (uint8_t)clamp255(yy - 100 * cb / 256 - 208 * cr / 256);
                p[2] = (uint8_t)clamp255(yy + 516 * cb / 256);
            }
        }
    return 0;
}

int gx_softfb_efb_copy_to_guest(gx_softfb *fb,
                                const gx_efb_copy_snapshot *copy,
                                gx_guest_write_fn guest_write,
                                void *guest_user) {
    if (!fb || !fb->rgb || !copy || !guest_write ||
        !copy->dest_address || !copy->width || !copy->height ||
        copy->src_x >= fb->width || copy->src_y >= fb->height) {
        if (fb) fb->diag.guest_xfb_errors++;
        return -1;
    }
    unsigned width = copy->width, height = copy->height;
    if (width > fb->width - copy->src_x) width = fb->width - copy->src_x;
    if (height > fb->height - copy->src_y)
        height = fb->height - copy->src_y;
    unsigned even_width = (width + 1u) & ~1u;
    unsigned row_bytes = even_width * 2u;
    unsigned stride = copy->dest_stride_bytes
                          ? copy->dest_stride_bytes : row_bytes;
    uint64_t last = (uint64_t)copy->dest_address +
                    (uint64_t)(height - 1) * stride + row_bytes;
    if (stride < row_bytes || last > 0x100000000ull) {
        fb->diag.guest_xfb_errors++;
        return -1;
    }
    /* Encode the whole rect before writing or clearing anything:
     * a guest-write failure must not lose the EFB frame to the
     * bit11 clear (see header). */
    uint8_t *yuv = malloc((size_t)row_bytes * height);
    uint8_t *row_rgb = malloc((size_t)even_width * 3);
    if (!yuv || !row_rgb) {
        free(yuv);
        free(row_rgb);
        fb->diag.guest_xfb_errors++;
        return -1;
    }
    for (unsigned y = 0; y < height; y++) {
        const uint8_t *src = fb->rgb +
            ((size_t)(copy->src_y + y) * fb->width + copy->src_x) * 3;
        memcpy(row_rgb, src, (size_t)width * 3);
        if (even_width != width) /* duplicate last pixel */
            memcpy(row_rgb + (size_t)width * 3,
                   src + (size_t)(width - 1) * 3, 3);
        if (gx_yuv422_encode(row_rgb, even_width, 1, 0,
                             yuv + (size_t)y * row_bytes,
                             row_bytes) != 0) {
            free(yuv);
            free(row_rgb);
            fb->diag.guest_xfb_errors++;
            return -1;
        }
    }
    free(row_rgb);
    for (unsigned y = 0; y < height; y++) {
        uint32_t address = copy->dest_address + y * stride;
        if (guest_write(guest_user, address,
                        yuv + (size_t)y * row_bytes, row_bytes) != 0) {
            free(yuv);
            fb->diag.guest_xfb_errors++;
            return -1; /* EFB/snapshot untouched; earlier rows landed */
        }
        fb->diag.guest_xfb_bytes += row_bytes;
    }
    free(yuv);
    /* Guest XFB is complete: snapshot + bit11 clear, exactly as
     * the capture-only copy does (alpha from BP 0x4f high byte). */
    if (gx_softfb_efb_copy(fb, copy->src_x, copy->src_y, copy->width,
                           copy->height, copy->clear_enable,
                           (uint8_t)(copy->clear_ar & 0xffu),
                           (uint8_t)((copy->clear_gb >> 8) & 0xffu),
                           (uint8_t)(copy->clear_gb & 0xffu),
                           (uint8_t)((copy->clear_ar >> 8) & 0xffu)) != 0) {
        fb->diag.guest_xfb_errors++;
        return -1;
    }
    fb->diag.guest_xfb_writes++;
    fb->diag.guest_xfb_last_dest = copy->dest_address;
    fb->diag.guest_xfb_last_stride_bytes = stride;
    fb->diag.guest_xfb_last_sequence = copy->sequence;
    return 0;
}

int gx_softfb_vi_scanout_rgb(uint32_t address,
                             gx_guest_read_fn guest_read,
                             void *guest_user, unsigned width,
                             unsigned height, unsigned stride_bytes,
                             uint8_t *rgb, size_t rgb_cap) {
    if (!address || !guest_read || !rgb || !width || !height ||
        (width & 1u) || rgb_cap < (size_t)width * height * 3)
        return -1;
    if (!stride_bytes) stride_bytes = width * 2u;
    if (stride_bytes < width * 2u ||
        (uint64_t)address + (uint64_t)(height - 1) * stride_bytes +
                width * 2u > 0x100000000ull)
        return -1;
    uint8_t *row = malloc((size_t)width * 2);
    if (!row) return -1;
    for (unsigned y = 0; y < height; y++) {
        if (guest_read(guest_user, address + y * stride_bytes, row,
                       (size_t)width * 2) != 0 ||
            gx_yuv422_decode(row, width, 1, 0,
                             rgb + (size_t)y * width * 3,
                             (size_t)width * 3) != 0) {
            free(row);
            return -1;
        }
    }
    free(row);
    return 0;
}
