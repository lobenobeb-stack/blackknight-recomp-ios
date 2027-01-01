#include "gx_metal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static float xf_float(uint32_t bits) {
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

int gx_xf_position_matrix(const gx_fifo_state *state, unsigned matrix_id,
                          float out[12]) {
    if (!state || !out) return -1;
    unsigned address = matrix_id * 4;
    if (address + 12 > 0x100) return -1; /* position matrix memory */
    for (unsigned i = 0; i < 12; i++)
        out[i] = xf_float(state->xf[address + i]);
    return 0;
}

int gx_xf_normal_matrix(const gx_fifo_state *state, unsigned matrix_id,
                        float out[9]) {
    if (!state || !out) return -1;
    unsigned address = 0x400 + matrix_id * 3;
    if (address + 9 > 0x460) return -1; /* normal matrix memory */
    for (unsigned i = 0; i < 9; i++)
        out[i] = xf_float(state->xf[address + i]);
    return 0;
}

static int tex_matrix_id_valid(unsigned matrix_id) {
    /* Row selector into position matrix memory (see gx_fifo.c):
     * SDK ids are GX_TEXMTX0..9 = 30,33,...,57 and GX_IDENTITY
     * = 60, but any id whose 12 words fit (id <= 61) reads
     * those rows, as hardware/Dolphin do. Rejecting id 0 (a
     * PN-only CP write) dropped whole chunks and blanked the
     * frame. */
    return matrix_id <= 61;
}

int gx_xf_tex_matrix(const gx_fifo_state *state, unsigned matrix_id,
                     float out[12]) {
    if (!state || !out || !tex_matrix_id_valid(matrix_id)) return -1;
    if (matrix_id == 60) {
        for (unsigned i = 0; i < 12; i++) out[i] = 0.0f;
        out[0] = out[5] = out[10] = 1.0f;
        return 0;
    }
    /* Texture matrices share position matrix memory (XF word
     * id*4); id 61 ends at word 256, the memory size. */
    for (unsigned i = 0; i < 12; i++)
        out[i] = xf_float(state->xf[matrix_id * 4 + i]);
    return 0;
}

/* Texgen 0 decode (XF 0x1040). Field layout (YAGCD ch. 5 /
 * patent register table): bit 1 projection (0 = ST, 2x4 matrix;
 * 1 = STQ, 3x4 with divide by q), bit 2 input form (0 = AB11,
 * 1 = ABC1), bits 4-6 texgen type (0 regular, 1 emboss,
 * 2/3 color), bits 7-11 source row (0 geometry, 1 normal,
 * 5 = texcoord 0, 6-12 = texcoord 1-7). The observed real-title
 * value 0x280 is projection 0, input form 0, type 0, row 5.
 * Texgen 0 runs only when the texgen count (BP gen-mode bits
 * 0-3, mirrored in XF 0x103F low bits) is at least 1; with no
 * texgens the raw texcoord passes through, as before. Only
 * regular generation from geometry/normal/texcoord-0 sources
 * is applied: emboss, color (SRTG), binormal/tangent and
 * texcoord 1-7 sources, and the dual (post) texture matrix
 * leave the raw uv in place -- a documented limitation, not a
 * silent identity claim for those modes. */
typedef struct {
    int apply;
    unsigned projection; /* 0 ST, 1 STQ */
    unsigned input_form; /* 0 AB11, 1 ABC1 */
    unsigned source_row; /* 0 geometry, 1 normal, 5 texcoord 0 */
} gx_texgen0;

static gx_texgen0 texgen0_decode(uint32_t bp_genmode,
                                 uint32_t xf_numtex, uint32_t raw) {
    gx_texgen0 tg;
    unsigned type = (raw >> 4) & 7u;
    tg.projection = (raw >> 1) & 1u;
    tg.input_form = (raw >> 2) & 1u;
    tg.source_row = (raw >> 7) & 31u;
    tg.apply = ((bp_genmode & 0xfu) >= 1 || (xf_numtex & 0xfu) >= 1) &&
               type == 0 &&
               (tg.source_row == 0 || tg.source_row == 1 ||
                tg.source_row == 5);
    return tg;
}

/* Generated texcoord 0: source vector (A,B,C) is the raw guest
 * position, normal, or texcoord 0 (C = 1 for a texcoord source,
 * which has no third component); input form expands it to
 * (A,B,1,1) or (A,B,C,1); the 3x4 texture matrix gives
 * (s,t,q), with ST taking (s,t) and STQ dividing by q. A zero
 * q yields IEEE inf/NaN, as hardware division would; the
 * software rasterizer guards non-finite uv when sampling. */
static void texgen0_apply(const gx_vertex *src, const gx_texgen0 *tg,
                          const float tex_matrix[12], float uv[2]) {
    float a, b, c;
    if (tg->source_row == 0) {
        a = src->x; b = src->y; c = src->z;
    } else if (tg->source_row == 1) {
        a = src->nx; b = src->ny; c = src->nz;
    } else {
        a = src->u; b = src->v; c = 1.0f;
    }
    float in[4] = {a, b, tg->input_form ? c : 1.0f, 1.0f};
    float stq[3];
    for (unsigned row = 0; row < 3; row++)
        stq[row] = tex_matrix[row * 4 + 0] * in[0] +
                   tex_matrix[row * 4 + 1] * in[1] +
                   tex_matrix[row * 4 + 2] * in[2] +
                   tex_matrix[row * 4 + 3] * in[3];
    if (tg->projection) {
        uv[0] = stq[0] / stq[2];
        uv[1] = stq[1] / stq[2];
    } else {
        uv[0] = stq[0];
        uv[1] = stq[1];
    }
}

/* Projection from the 7 XF words 0x1020-0x1026 (params + mode).
 * Shared by gx_xf_projection (live state) and per-draw records,
 * whose snapshot carries the same words at xf_misc[0x20..0x26]. */
static int projection_from_xf_words(const uint32_t words[7],
                                    float out[16]) {
    float p[6];
    for (unsigned i = 0; i < 6; i++)
        p[i] = xf_float(words[i]);
    /* XF 0x1026 is a single ProjectOrtho bit; reserved bits
     * must not reject the chunk. */
    uint32_t mode = words[6] & 1u;
    memset(out, 0, 16 * sizeof(float));
    if (mode == 0) { /* perspective */
        out[0] = p[0]; out[2] = p[1];
        out[5] = p[2]; out[6] = p[3];
        out[10] = p[4]; out[11] = p[5];
        out[14] = -1.0f;
    } else if (mode == 1) { /* orthographic */
        out[0] = p[0]; out[3] = p[1];
        out[5] = p[2]; out[7] = p[3];
        out[10] = p[4]; out[11] = p[5];
        out[15] = 1.0f;
    }
    return 0;
}

int gx_xf_projection(const gx_fifo_state *state, float out[16]) {
    if (!state || !out) return -1;
    return projection_from_xf_words(&state->xf[0x1020], out);
}

static void transform_one(const gx_vertex *src, const float modelview[12],
                          const float normal_matrix[9],
                          const float projection[16],
                          const gx_texgen0 *texgen,
                          const float tex_matrix[12],
                          gx_metal_vertex *v) {
    float x = src->x, y = src->y, z = src->z;
    float ex = x, ey = y, ez = z;
    if (modelview) {
        ex = modelview[0] * x + modelview[1] * y + modelview[2] * z + modelview[3];
        ey = modelview[4] * x + modelview[5] * y + modelview[6] * z + modelview[7];
        ez = modelview[8] * x + modelview[9] * y + modelview[10] * z + modelview[11];
    }
    float cx = ex, cy = ey, cz = ez, cw = 1.0f;
    if (projection) {
        cx = projection[0] * ex + projection[1] * ey + projection[2] * ez + projection[3];
        cy = projection[4] * ex + projection[5] * ey + projection[6] * ez + projection[7];
        cz = projection[8] * ex + projection[9] * ey + projection[10] * ez + projection[11];
        cw = projection[12] * ex + projection[13] * ey + projection[14] * ez + projection[15];
    }
    v->position[0] = cx;
    v->position[1] = cy;
    v->position[2] = cz;
    v->position[3] = cw;
    for (unsigned ch = 0; ch < 4; ch++)
        v->color[ch] = src->rgba[ch] / 255.0f;
    v->uv[0] = src->u;
    v->uv[1] = src->v;
    for (unsigned n = 0; n < 8; n++) {
        v->uvs[n][0] = src->uvs[n][0];
        v->uvs[n][1] = src->uvs[n][1];
    }
    v->has_uv_mask = src->has_uv_mask;
    if (texgen && texgen->apply && tex_matrix) {
        texgen0_apply(src, texgen, tex_matrix, v->uv);
        v->uvs[0][0] = v->uv[0];
        v->uvs[0][1] = v->uv[1];
        v->has_uv_mask |= 1u;
    }
    if (normal_matrix && src->has_normal) {
        /* GX does not renormalize; lighting is not modelled yet. */
        v->normal[0] = normal_matrix[0] * src->nx +
                       normal_matrix[1] * src->ny +
                       normal_matrix[2] * src->nz;
        v->normal[1] = normal_matrix[3] * src->nx +
                       normal_matrix[4] * src->ny +
                       normal_matrix[5] * src->nz;
        v->normal[2] = normal_matrix[6] * src->nx +
                       normal_matrix[7] * src->ny +
                       normal_matrix[8] * src->nz;
    } else {
        v->normal[0] = src->nx;
        v->normal[1] = src->ny;
        v->normal[2] = src->nz;
    }
    v->normal[3] = 0.0f;
}

void gx_transform_vertices(const gx_vertex *in, size_t count,
                           const float modelview[12],
                           const float projection[16],
                           gx_metal_vertex *out) {
    for (size_t i = 0; i < count; i++)
        /* No texgen context in this raw API: uv passes through.
         * The submit paths below apply texgen 0. No viewport
         * context either: clip z stays in the GX [-w,0] volume
         * and window depth is the near=0, far=1 mapping. */
        transform_one(&in[i], modelview, NULL, projection, NULL, NULL,
                      &out[i]);
}

/* Fold the guest viewport depth range and clip mode into clip z.
 * Both renderers derive window depth as 1+z/w (gx_softfb
 * rasterizer, MSL z += w), which is only correct for the
 * GXSetViewport near=0, far=1 case. Hardware window depth is
 * far + (far-near)*(z/w) (gx_decode_viewport_depth), so remap
 * z' = (far-near)*z + (far-1)*w, giving 1+z'/w exactly that.
 * Standard near=0/far=1 guest state leaves z unchanged.
 * Never-written depth registers (raw[2]==raw[5]==0) keep the
 * default mapping instead of collapsing every depth to 0.
 * Known divergence of folding vs a rasterizer-side mapping:
 * the clip volume becomes depth in [0,1], so geometry past the
 * far plane (z/w>0) with far<1 is no longer z-clipped; its
 * depth still tests correctly against the cleared buffer.
 *
 * XF 0x1005 is GXSetClipMode (0=GX_CLIP_ENABLE, 1=GX_CLIP_
 * DISABLE): 2D draws routinely disable clipping, and hardware
 * then rasterizes polygons crossing the far plane instead of
 * discarding them. Clamp z' to [-w,0] so such draws survive
 * the renderers' clip planes with window depth clamped to
 * [0,1]. Limitation: x/y clipping is not disabled (the
 * rasterizer/Metal still clip to the viewport box), and the
 * hardware fixed-point z overflow behaviour past the planes
 * is modelled as saturation, not wrap. */
static void apply_viewport_depth_clip(gx_metal_vertex *v,
                                      const uint32_t viewport_words[6],
                                      uint32_t clip_mode_word) {
    float raw[6];
    for (unsigned i = 0; i < 6; i++)
        raw[i] = xf_float(viewport_words[i]);
    float z = v->position[2], w = v->position[3];
    if (raw[2] != 0.0f || raw[5] != 0.0f) {
        float near_z, far_z;
        gx_decode_viewport_depth(raw, &near_z, &far_z);
        z = (far_z - near_z) * z + (far_z - 1.0f) * w;
    }
    /* Near-plane inclusion is inclusive: guest 2D geometry
     * routinely lands exactly on z=-w (real title: z=-1, w=1),
     * and transform/remap rounding can leave it a few ULPs
     * outside, where Metal's [0,w] clip (after z += w) would
     * discard it. Snap epsilon-outside vertices onto the plane
     * regardless of clip mode; genuinely outside geometry
     * (z=-1.001, w=1) still clips. gx_softfb applies the same
     * relative epsilon in clip_plane_inside. */
    if (w > 0.0f && z < -w) {
        float scale = fabsf(w) > fabsf(z) ? fabsf(w) : fabsf(z);
        if (scale < 1.0f) scale = 1.0f;
        if (z + w >= -1e-6f * scale) z = -w;
    }
    if ((clip_mode_word & 1u) && w > 0.0f) {
        if (z < -w) z = -w;
        if (z > 0.0f) z = 0.0f;
    }
    v->position[2] = z;
}

static const char *tev_expr(gx_tev_op op, const char *previous,
                            const char *input, char *buf, size_t capacity) {
    switch (op) {
    case GX_TEV_REPLACE:
        snprintf(buf, capacity, "%s", input);
        break;
    case GX_TEV_MODULATE:
        snprintf(buf, capacity, "(%s * %s)", previous, input);
        break;
    case GX_TEV_ADD:
        snprintf(buf, capacity, "saturate(%s + %s)", previous, input);
        break;
    case GX_TEV_SUBTRACT:
        snprintf(buf, capacity, "saturate(%s - %s)", previous, input);
        break;
    case GX_TEV_BLEND:
        snprintf(buf, capacity, "mix(%s, %s, in.color.a)", previous, input);
        break;
    }
    return buf;
}

int gx_metal_shader_source(const gx_tev_stage *stages, size_t stage_count,
                           char *out, size_t capacity) {
    if (!stages || !out || !capacity || stage_count < 1 || stage_count > 4)
        return -1;
    int written = snprintf(out, capacity,
        "#include <metal_stdlib>\n"
        "using namespace metal;\n"
        "struct GXVertex { float4 position; float4 color; float2 uv; float4 normal; };\n"
        "struct GXOut { float4 position [[position]]; float4 color; float2 uv; float3 normal; };\n"
        "vertex GXOut gx_vertex(constant GXVertex *vertices [[buffer(0)]],\n"
        "                       uint id [[vertex_id]]) {\n"
        "  GXOut out;\n"
        "  out.position = vertices[id].position;\n"
        "  out.position.z += out.position.w; /* GX z/w [-1,0] -> Metal [0,1] */\n"
        "  out.color = vertices[id].color;\n"
        "  out.uv = vertices[id].uv;\n"
        "  out.normal = vertices[id].normal;\n"
        "  return out;\n"
        "}\n"
        "fragment float4 gx_fragment(GXOut in [[stage_in]],\n"
        "                            texture2d<float> tex [[texture(0)]],\n"
        "                            sampler samp [[sampler(0)]]) {\n"
        "  float4 previous = in.color;\n");
    if (written < 0 || (size_t)written >= capacity) return -1;
    size_t used = (size_t)written;
    for (size_t i = 0; i < stage_count; i++) {
        const gx_tev_stage *stage = &stages[i];
        char input[128], color_expr[256], alpha_expr[256], line[768];
        if (stage->use_texture && stage->use_vertex_color)
            snprintf(input, sizeof input, "(tex.sample(samp, in.uv) * in.color)");
        else if (stage->use_texture)
            snprintf(input, sizeof input, "tex.sample(samp, in.uv)");
        else if (stage->use_vertex_color)
            snprintf(input, sizeof input, "in.color");
        else
            snprintf(input, sizeof input, "float4(%.6g, %.6g, %.6g, %.6g)",
                     stage->konst[0], stage->konst[1], stage->konst[2],
                     stage->konst[3]);
        char color_input[160], alpha_input[160];
        snprintf(color_input, sizeof color_input, "%s.rgb", input);
        snprintf(alpha_input, sizeof alpha_input, "%s.a", input);
        tev_expr(stage->color_op, "previous.rgb", color_input,
                 color_expr, sizeof color_expr);
        tev_expr(stage->alpha_op, "previous.a", alpha_input,
                 alpha_expr, sizeof alpha_expr);
        written = snprintf(line, sizeof line,
                           "  previous = float4(%s, %s);\n",
                           color_expr, alpha_expr);
        if (written < 0 || used + (size_t)written >= capacity) return -1;
        memcpy(out + used, line, (size_t)written);
        used += (size_t)written;
    }
    written = snprintf(out + used, capacity - used,
                       "  return previous;\n}\n");
    if (written < 0 || used + (size_t)written >= capacity) return -1;
    return (int)(used + (size_t)written);
}

/* ---- BP/XF-decoded TEV, fog, lighting (see gx_metal.h) ---- */

static unsigned bp_field(uint32_t v, unsigned shift, unsigned bits) {
    return (v >> shift) & ((1u << bits) - 1u);
}

void gx_alpha_test_decode(uint32_t raw, gx_alpha_test *out) {
    if (!out) return;
    out->ref0 = bp_field(raw, 0, 8);
    out->ref1 = bp_field(raw, 8, 8);
    out->comp0 = bp_field(raw, 16, 3);
    out->comp1 = bp_field(raw, 19, 3);
    out->logic = bp_field(raw, 22, 2);
    out->raw = raw;
}

static int gx_alpha_compare(unsigned func, unsigned alpha8,
                            unsigned ref) {
    switch (func & 7u) {
    case 0: return 0;              /* never */
    case 1: return alpha8 < ref;   /* less */
    case 2: return alpha8 == ref;  /* equal */
    case 3: return alpha8 <= ref;  /* less-equal */
    case 4: return alpha8 > ref;   /* greater */
    case 5: return alpha8 != ref;  /* not-equal */
    case 6: return alpha8 >= ref;  /* greater-equal */
    default: return 1;             /* always */
    }
}

int gx_alpha_test_passes(const gx_alpha_test *test, unsigned alpha8) {
    if (!test) return 1;
    int first = gx_alpha_compare(test->comp0, alpha8, test->ref0);
    int second = gx_alpha_compare(test->comp1, alpha8, test->ref1);
    switch (test->logic & 3u) {
    case 0: return first && second;  /* AND */
    case 1: return first || second;  /* OR */
    case 2: return first != second;  /* XOR */
    default: return first == second; /* XNOR */
    }
}

static float tev_reg_component(uint32_t raw, unsigned shift) {
    /* Signed 11-bit component, 255 == 1.0. */
    int value = (int)bp_field(raw, shift, 11);
    if (value & 0x400) value -= 0x800;
    return value / 255.0f;
}

static void unpack_xf_color(uint32_t packed, float out[4]) {
    out[0] = (packed & 0xffu) / 255.0f;
    out[1] = ((packed >> 8) & 0xffu) / 255.0f;
    out[2] = ((packed >> 16) & 0xffu) / 255.0f;
    out[3] = ((packed >> 24) & 0xffu) / 255.0f;
}

int gx_tev_config_from_state(const gx_fifo_state *state,
                             gx_tev_config *config) {
    if (!state || !config) return -1;
    memset(config, 0, sizeof *config);
    config->stage_count = bp_field(state->bp[0x00], 10, 4) + 1;
    for (unsigned s = 0; s < config->stage_count; s++) {
        uint32_t color_env = state->bp[0xc0 + 2 * s];
        uint32_t alpha_env = state->bp[0xc1 + 2 * s];
        gx_tev_stage_config *stage = &config->stages[s];
        stage->color_d = bp_field(color_env, 0, 4);
        stage->color_c = bp_field(color_env, 4, 4);
        stage->color_b = bp_field(color_env, 8, 4);
        stage->color_a = bp_field(color_env, 12, 4);
        stage->color_bias = bp_field(color_env, 16, 2);
        stage->color_subtract = bp_field(color_env, 18, 1);
        stage->color_clamp = bp_field(color_env, 19, 1);
        stage->color_scale = bp_field(color_env, 20, 2);
        stage->color_dest = bp_field(color_env, 22, 2);
        stage->alpha_d = bp_field(alpha_env, 4, 3);
        stage->alpha_c = bp_field(alpha_env, 7, 3);
        stage->alpha_b = bp_field(alpha_env, 10, 3);
        stage->alpha_a = bp_field(alpha_env, 13, 3);
        stage->alpha_bias = bp_field(alpha_env, 16, 2);
        stage->alpha_subtract = bp_field(alpha_env, 18, 1);
        stage->alpha_clamp = bp_field(alpha_env, 19, 1);
        stage->alpha_scale = bp_field(alpha_env, 20, 2);
        stage->alpha_dest = bp_field(alpha_env, 22, 2);
        unsigned ksel = bp_field(state->bp[0xf6 + s / 2],
                                 (s & 1) ? 14 : 4, 10);
        stage->kcsel = ksel & 0x1fu;
        stage->kasel = (ksel >> 5) & 0x1fu;
        /* TEV order (BP 0x28+s/2, 12 bits/stage, milestone 14). */
        unsigned order = bp_field(state->bp[0x28 + s / 2],
                                  (s & 1) ? 12 : 0, 12);
        stage->texmap = order & 7u;
        stage->texcoord = (order >> 3) & 7u;
        stage->tex_enable = (order >> 6) & 1u;
        stage->color_channel = (order >> 7) & 7u;
        if (stage->color_bias == 3 || stage->alpha_bias == 3)
            config->compare_unsupported = 1;
    }
    for (unsigned i = 0; i < 4; i++) {
        /* RA pair at 0xE0+2i (red shift 12, alpha shift 0), BG at
         * 0xE1+2i (blue shift 12, green shift 0). */
        uint32_t ra = state->tev_reg_raw[2 * i];
        uint32_t bg = state->tev_reg_raw[2 * i + 1];
        config->reg_written[i] =
            (state->tev_reg_written >> (2 * i)) & 3u;
        config->reg_color[i][0] = tev_reg_component(ra, 12);
        config->reg_color[i][1] = tev_reg_component(bg, 0);
        config->reg_color[i][2] = tev_reg_component(bg, 12);
        config->reg_color[i][3] = tev_reg_component(ra, 0);
        uint32_t kra = state->tev_konst_raw[2 * i];
        uint32_t kbg = state->tev_konst_raw[2 * i + 1];
        config->konst_written[i] =
            (state->tev_konst_written >> (2 * i)) & 3u;
        config->konst[i][0] = bp_field(kra, 12, 8) / 255.0f;
        config->konst[i][1] = bp_field(kbg, 0, 8) / 255.0f;
        config->konst[i][2] = bp_field(kbg, 12, 8) / 255.0f;
        config->konst[i][3] = bp_field(kra, 0, 8) / 255.0f;
    }
    gx_alpha_test_decode(state->bp[0xf3], &config->alpha_test);
    gx_fog_config *fog = &config->fog;
    fog->param0 = state->bp[0xee];
    fog->param1 = state->bp[0xef];
    fog->param2 = state->bp[0xf0];
    fog->param3 = state->bp[0xf1];
    fog->type = bp_field(fog->param3, 21, 3);
    fog->enabled = fog->type != 0;
    fog->color[0] = bp_field(state->bp[0xf2], 16, 8) / 255.0f;
    fog->color[1] = bp_field(state->bp[0xf2], 8, 8) / 255.0f;
    fog->color[2] = bp_field(state->bp[0xf2], 0, 8) / 255.0f;

    gx_lighting_config *lighting = &config->lighting;
    uint32_t ctrl = state->xf[0x100e]; /* color channel 0 control */
    lighting->enabled = ctrl & 1u;
    lighting->ambient_from_vertex = bp_field(ctrl, 1, 1);
    lighting->material_from_vertex = bp_field(ctrl, 2, 1);
    lighting->light_mask = bp_field(ctrl, 3, 8);
    lighting->diffuse_function = bp_field(ctrl, 11, 2);
    unpack_xf_color(state->xf[0x100a], lighting->ambient);
    unpack_xf_color(state->xf[0x100c], lighting->material);
    for (unsigned i = 0; i < 8; i++) {
        const uint32_t *light = &state->xf[0x600 + 16 * i];
        unpack_xf_color(light[0], lighting->lights[i].color);
        for (unsigned k = 0; k < 3; k++) {
            lighting->lights[i].cos_attenuation[k] =
                xf_float(light[1 + k]);
            lighting->lights[i].distance_attenuation[k] =
                xf_float(light[4 + k]);
            lighting->lights[i].position[k] = xf_float(light[7 + k]);
            lighting->lights[i].direction[k] = xf_float(light[10 + k]);
        }
    }
    return 0;
}

typedef struct {
    char *out;
    size_t capacity;
    size_t used;
    int failed;
} msl_writer;

static void msl_add(msl_writer *w, const char *text) {
    if (w->failed) return;
    size_t len = strlen(text);
    if (w->used + len >= w->capacity) {
        w->failed = 1;
        return;
    }
    memcpy(w->out + w->used, text, len + 1);
    w->used += len;
}

static void msl_addf(msl_writer *w, const char *format, ...) {
    char buf[1024];
    va_list args;
    va_start(args, format);
    int written = vsnprintf(buf, sizeof buf, format, args);
    va_end(args);
    if (written < 0 || (size_t)written >= sizeof buf) {
        w->failed = 1;
        return;
    }
    msl_add(w, buf);
}

static float finite_or_zero(float v) {
    return (v == v && v > -1e30f && v < 1e30f) ? v : 0.0f;
}

/* Konst color select -> MSL float3 expression. */
static void konst_color_expr(const gx_tev_config *config, unsigned kcsel,
                             char *buf, size_t capacity) {
    static const float fractions[8] = {1.0f, 7.0f / 8, 3.0f / 4,
                                       5.0f / 8, 0.5f, 3.0f / 8,
                                       0.25f, 1.0f / 8};
    if (kcsel < 8) {
        snprintf(buf, capacity, "float3(%.6g)", fractions[kcsel]);
    } else if (kcsel >= 12 && kcsel < 16) {
        const float *k = config->konst[kcsel - 12];
        snprintf(buf, capacity, "float3(%.6g, %.6g, %.6g)",
                 finite_or_zero(k[0]), finite_or_zero(k[1]),
                 finite_or_zero(k[2]));
    } else if (kcsel >= 16) {
        unsigned component = (kcsel - 16) / 4;
        const float *k = config->konst[(kcsel - 16) % 4];
        snprintf(buf, capacity, "float3(%.6g)",
                 finite_or_zero(k[component]));
    } else { /* 8-11: unused selects, documented as zero */
        snprintf(buf, capacity, "float3(0.0)");
    }
}

static void konst_alpha_expr(const gx_tev_config *config, unsigned kasel,
                             char *buf, size_t capacity) {
    static const float fractions[8] = {1.0f, 7.0f / 8, 3.0f / 4,
                                       5.0f / 8, 0.5f, 3.0f / 8,
                                       0.25f, 1.0f / 8};
    if (kasel < 8) {
        snprintf(buf, capacity, "%.6g", fractions[kasel]);
    } else if (kasel >= 16) {
        unsigned component = (kasel - 16) / 4;
        const float *k = config->konst[(kasel - 16) % 4];
        snprintf(buf, capacity, "%.6g", finite_or_zero(k[component]));
    } else {
        snprintf(buf, capacity, "0.0");
    }
}

static void color_input_expr(const gx_tev_config *config,
                             const gx_tev_stage_config *stage,
                             unsigned input, char *buf, size_t capacity) {
    switch (input) {
    case 0: snprintf(buf, capacity, "regs[0].rgb"); break;
    case 1: snprintf(buf, capacity, "float3(regs[0].a)"); break;
    case 2: snprintf(buf, capacity, "regs[1].rgb"); break;
    case 3: snprintf(buf, capacity, "float3(regs[1].a)"); break;
    case 4: snprintf(buf, capacity, "regs[2].rgb"); break;
    case 5: snprintf(buf, capacity, "float3(regs[2].a)"); break;
    case 6: snprintf(buf, capacity, "regs[3].rgb"); break;
    case 7: snprintf(buf, capacity, "float3(regs[3].a)"); break;
    case 8: snprintf(buf, capacity, "texel.rgb"); break;
    case 9: snprintf(buf, capacity, "float3(texel.a)"); break;
    case 10: snprintf(buf, capacity, "in.color.rgb"); break;
    case 11: snprintf(buf, capacity, "float3(in.color.a)"); break;
    case 12: snprintf(buf, capacity, "float3(1.0)"); break;
    case 13: snprintf(buf, capacity, "float3(0.5)"); break;
    case 14: konst_color_expr(config, stage->kcsel, buf, capacity); break;
    default: snprintf(buf, capacity, "float3(0.0)"); break;
    }
}

static void alpha_input_expr(const gx_tev_config *config,
                             const gx_tev_stage_config *stage,
                             unsigned input, char *buf, size_t capacity) {
    switch (input) {
    case 0: snprintf(buf, capacity, "regs[0].a"); break;
    case 1: snprintf(buf, capacity, "regs[1].a"); break;
    case 2: snprintf(buf, capacity, "regs[2].a"); break;
    case 3: snprintf(buf, capacity, "regs[3].a"); break;
    case 4: snprintf(buf, capacity, "texel.a"); break;
    case 5: snprintf(buf, capacity, "in.color.a"); break;
    case 6: konst_alpha_expr(config, stage->kasel, buf, capacity); break;
    default: snprintf(buf, capacity, "0.0"); break;
    }
}

static const char *tev_bias_literal(unsigned bias) {
    return bias == 1 ? "0.5" : bias == 2 ? "-0.5" : "0.0";
}

static const char *tev_scale_literal(unsigned scale) {
    return scale == 1 ? "2.0" : scale == 2 ? "4.0"
           : scale == 3 ? "0.5" : "1.0";
}

/* One alpha-test compare as an MSL bool expression over gx_alpha8. */
static void alpha_compare_expr(unsigned func, unsigned ref,
                               char *buf, size_t capacity) {
    const char *op;
    switch (func & 7u) {
    case 0: snprintf(buf, capacity, "false"); return; /* never */
    case 1: op = "<"; break;
    case 2: op = "=="; break;
    case 3: op = "<="; break;
    case 4: op = ">"; break;
    case 5: op = "!="; break;
    case 6: op = ">="; break;
    default: snprintf(buf, capacity, "true"); return; /* always */
    }
    snprintf(buf, capacity, "gx_alpha8 %s %uu", op, ref & 0xffu);
}

int gx_metal_shader_source_config(const gx_tev_config *config,
                                  char *out, size_t capacity) {
    if (!config || !out || !capacity || config->stage_count < 1 ||
        config->stage_count > 16)
        return -1;
    msl_writer w = {out, capacity, 0, 0};
    out[0] = '\0';
    const gx_lighting_config *lighting = &config->lighting;
    msl_add(&w,
        "#include <metal_stdlib>\n"
        "using namespace metal;\n"
        "struct GXVertex { float4 position; float4 color; float2 uv; float4 normal; };\n"
        "struct GXOut { float4 position [[position]]; float4 color; float2 uv; float3 normal; float fog_depth; };\n"
        "static float3 gx_tev_range(float3 v) { return clamp(v, float3(-4.0157), float3(4.0118)); }\n"
        "static float gx_tev_range(float v) { return clamp(v, -4.0157, 4.0118); }\n"
        "vertex GXOut gx_vertex(constant GXVertex *vertices [[buffer(0)]],\n"
        "                       uint id [[vertex_id]]) {\n"
        "  GXOut out;\n"
        "  out.position = vertices[id].position;\n"
        "  out.position.z += out.position.w; /* GX z/w [-1,0] -> Metal [0,1] */\n"
        "  out.uv = vertices[id].uv;\n"
        "  out.normal = vertices[id].normal.xyz;\n"
        "  out.fog_depth = vertices[id].position.w != 0.0 ?\n"
        "      saturate(1.0 + vertices[id].position.z / vertices[id].position.w) : 0.0;\n");
    if (lighting->enabled) {
        /* Simplified XF lighting (gx_metal.h): constants baked in,
         * directional term per masked light, no attenuation. */
        msl_add(&w, "  float3 n = normalize(vertices[id].normal.xyz + float3(1e-6));\n");
        if (lighting->ambient_from_vertex)
            msl_add(&w, "  float3 light_sum = vertices[id].color.rgb;\n");
        else
            msl_addf(&w, "  float3 light_sum = float3(%.6g, %.6g, %.6g);\n",
                     finite_or_zero(lighting->ambient[0]),
                     finite_or_zero(lighting->ambient[1]),
                     finite_or_zero(lighting->ambient[2]));
        for (unsigned i = 0; i < 8; i++) {
            if (!(lighting->light_mask & (1u << i))) continue;
            const float *dir = lighting->lights[i].direction;
            const float *pos = lighting->lights[i].position;
            float vx = finite_or_zero(dir[0]), vy = finite_or_zero(dir[1]),
                  vz = finite_or_zero(dir[2]);
            if (vx == 0 && vy == 0 && vz == 0) {
                vx = finite_or_zero(pos[0]);
                vy = finite_or_zero(pos[1]);
                vz = finite_or_zero(pos[2]);
            }
            const float *color = lighting->lights[i].color;
            msl_addf(&w,
                     "  light_sum += float3(%.6g, %.6g, %.6g) * "
                     "max(dot(n, normalize(float3(%.6g, %.6g, %.6g) + float3(1e-6))), 0.0);\n",
                     finite_or_zero(color[0]), finite_or_zero(color[1]),
                     finite_or_zero(color[2]), vx, vy, vz);
        }
        if (lighting->material_from_vertex)
            msl_add(&w,
                    "  out.color = float4(vertices[id].color.rgb * light_sum,\n"
                    "                     vertices[id].color.a);\n");
        else
            msl_addf(&w,
                     "  out.color = float4(float3(%.6g, %.6g, %.6g) * light_sum,\n"
                     "                     vertices[id].color.a);\n",
                     finite_or_zero(lighting->material[0]),
                     finite_or_zero(lighting->material[1]),
                     finite_or_zero(lighting->material[2]));
    } else {
        msl_add(&w, "  out.color = vertices[id].color;\n");
    }
    msl_add(&w,
        "  return out;\n"
        "}\n"
        "fragment float4 gx_fragment(GXOut in [[stage_in]],\n"
        "                            texture2d<float> tex [[texture(0)]],\n"
        "                            sampler samp [[sampler(0)]]) {\n"
        "  float4 texel = tex.sample(samp, in.uv);\n"
        "  float4 regs[4];\n");
    for (unsigned i = 0; i < 4; i++) {
        if (i == 0 && !config->reg_written[0])
            msl_add(&w, "  regs[0] = in.color;\n");
        else
            msl_addf(&w, "  regs[%u] = float4(%.6g, %.6g, %.6g, %.6g);\n",
                     i, finite_or_zero(config->reg_color[i][0]),
                     finite_or_zero(config->reg_color[i][1]),
                     finite_or_zero(config->reg_color[i][2]),
                     finite_or_zero(config->reg_color[i][3]));
    }
    for (unsigned s = 0; s < config->stage_count; s++) {
        const gx_tev_stage_config *stage = &config->stages[s];
        char a[160], b[160], c[160], d[160];
        color_input_expr(config, stage, stage->color_a, a, sizeof a);
        color_input_expr(config, stage, stage->color_b, b, sizeof b);
        color_input_expr(config, stage, stage->color_c, c, sizeof c);
        color_input_expr(config, stage, stage->color_d, d, sizeof d);
        msl_addf(&w,
                 "  regs[%u].rgb = %s((%s %s mix(%s, %s, %s) + float3(%s)) * %s);\n",
                 stage->color_dest,
                 stage->color_clamp ? "saturate" : "gx_tev_range",
                 d, stage->color_subtract ? "-" : "+", a, b, c,
                 tev_bias_literal(stage->color_bias),
                 tev_scale_literal(stage->color_scale));
        alpha_input_expr(config, stage, stage->alpha_a, a, sizeof a);
        alpha_input_expr(config, stage, stage->alpha_b, b, sizeof b);
        alpha_input_expr(config, stage, stage->alpha_c, c, sizeof c);
        alpha_input_expr(config, stage, stage->alpha_d, d, sizeof d);
        msl_addf(&w,
                 "  regs[%u].a = %s((%s %s mix(%s, %s, %s) + %s) * %s);\n",
                 stage->alpha_dest,
                 stage->alpha_clamp ? "saturate" : "gx_tev_range",
                 d, stage->alpha_subtract ? "-" : "+", a, b, c,
                 tev_bias_literal(stage->alpha_bias),
                 tev_scale_literal(stage->alpha_scale));
    }
    {
        /* PE alpha test (BP 0xF3, gx_alpha_test): identical decode
         * to the software framebuffer; discard before fog/return. */
        const gx_alpha_test *at = &config->alpha_test;
        char pass0[64], pass1[64];
        alpha_compare_expr(at->comp0, at->ref0, pass0, sizeof pass0);
        alpha_compare_expr(at->comp1, at->ref1, pass1, sizeof pass1);
        const char *logic_op = (at->logic & 3u) == 0 ? "&&"
                               : (at->logic & 3u) == 1 ? "||"
                               : (at->logic & 3u) == 2 ? "!=" : "==";
        msl_addf(&w,
                 "  // BP 0xF3 alpha test raw=0x%06x ref0=%u comp0=%u "
                 "ref1=%u comp1=%u logic=%u\n"
                 "  uint gx_alpha8 = uint(saturate(regs[0].a) * 255.0 + 0.5);\n"
                 "  bool gx_alpha_pass0 = %s;\n"
                 "  bool gx_alpha_pass1 = %s;\n"
                 "  if (!(gx_alpha_pass0 %s gx_alpha_pass1)) discard_fragment();\n",
                 at->raw & 0xffffffu, at->ref0, at->comp0, at->ref1,
                 at->comp1, at->logic, pass0, pass1, logic_op);
    }
    if (config->fog.enabled) {
        /* Documented approximation: factor from NDC depth with the
         * curve selected by fog type; hardware converts screen z
         * to eye space with the BP 0xEE-0xF0 a/b parameters. */
        const char *factor;
        switch (config->fog.type) {
        case 4: factor = "1.0 - exp(-3.0 * in.fog_depth)"; break;
        case 5: factor = "1.0 - exp(-3.0 * in.fog_depth * in.fog_depth)"; break;
        case 6: factor = "exp(-3.0 * (1.0 - in.fog_depth))"; break;
        case 7: factor = "exp(-3.0 * (1.0 - in.fog_depth) * (1.0 - in.fog_depth))"; break;
        default: factor = "in.fog_depth"; break; /* linear + others */
        }
        msl_addf(&w,
                 "  regs[0].rgb = mix(regs[0].rgb, float3(%.6g, %.6g, %.6g), saturate(%s));\n",
                 finite_or_zero(config->fog.color[0]),
                 finite_or_zero(config->fog.color[1]),
                 finite_or_zero(config->fog.color[2]), factor);
    }
    msl_add(&w, "  return regs[0];\n}\n");
    if (w.failed) return -1;
    return (int)w.used;
}

int gx_metal_shader_source_from_state(const gx_fifo_state *state,
                                      char *out, size_t capacity) {
    gx_tev_config config;
    if (gx_tev_config_from_state(state, &config) != 0) return -1;
    return gx_metal_shader_source_config(&config, out, capacity);
}

void gx_metal_pipeline_from_bp(const uint32_t bp[256],
                               gx_metal_pipeline *pipeline) {
    uint32_t zmode = bp[0x40];
    uint32_t cmode0 = bp[0x41];
    memset(pipeline, 0, sizeof *pipeline);
    pipeline->depth_test_enabled = zmode & 1;
    pipeline->depth_func = (zmode >> 1) & 7;
    pipeline->depth_write_enabled = (zmode >> 4) & 1;
    pipeline->blend_enabled = cmode0 & 1;
    pipeline->color_write_enabled = (cmode0 >> 3) & 1;
    pipeline->alpha_write_enabled = (cmode0 >> 4) & 1;
    pipeline->dst_factor = (cmode0 >> 5) & 7;
    pipeline->src_factor = (cmode0 >> 8) & 7;
    pipeline->blend_subtract = (cmode0 >> 11) & 1;
}

#include <stdlib.h>

static unsigned bp_tex_reg(unsigned base, unsigned map) {
    return base + (map & 3u) + ((map & 4u) ? 0x20u : 0u);
}

int gx_metal_texture_from_bp(const uint32_t bp[256], unsigned map,
                             gx_metal_texture *out) {
    if (!bp || !out || map > 7) return -1;
    memset(out, 0, sizeof *out);
    uint32_t image0 = bp[bp_tex_reg(0x88, map)];
    uint32_t image3 = bp[bp_tex_reg(0x94, map)];
    uint32_t mode0 = bp[bp_tex_reg(0x80, map)];
    out->width = (image0 & 0x3ffu) + 1;
    out->height = ((image0 >> 10) & 0x3ffu) + 1;
    out->format = (image0 >> 20) & 0xfu;
    out->guest_address = (image3 & 0x1fffffu) << 5;
    out->wrap_s = mode0 & 3u;
    out->wrap_t = (mode0 >> 2) & 3u;
    uint32_t tlut = bp[bp_tex_reg(0x98, map)];
    out->tlut_offset = tlut & 0x3ffu;
    out->tlut_format = (tlut >> 10) & 3u;
    out->valid = image3 != 0 &&
                 gx_texture_size((enum gx_format)out->format,
                                 out->width, out->height) != 0;
    return 0;
}

int gx_metal_decode_texture(const gx_metal_texture *texture,
                            gx_guest_read_fn guest_read, void *guest_user,
                            uint8_t *rgba_out, size_t rgba_capacity) {
    if (!texture || !texture->valid || !guest_read || !rgba_out) return -1;
    if (texture->format == GX_C4 || texture->format == GX_C8 ||
        texture->format == GX_C14X2)
        return -1; /* needs TLUT; not faked */
    size_t source_size = gx_texture_size((enum gx_format)texture->format,
                                         texture->width, texture->height);
    if (!source_size || rgba_capacity < (size_t)texture->width *
                                            texture->height * 4)
        return -1;
    uint8_t *source = malloc(source_size);
    if (!source) return -1;
    int rc = guest_read(guest_user, texture->guest_address, source,
                        source_size);
    if (rc == 0)
        rc = gx_decode_rgba8((enum gx_format)texture->format,
                             texture->width, texture->height, source,
                             source_size, rgba_out, rgba_capacity);
    free(source);
    return rc ? -1 : 0;
}

const char *gx_texture_decode_status_name(gx_texture_decode_status status) {
    switch (status) {
    case GX_TEX_DECODE_OK: return "ok";
    case GX_TEX_DECODE_NOT_BOUND: return "not-bound";
    case GX_TEX_DECODE_UNSUPPORTED: return "unsupported-format";
    case GX_TEX_DECODE_NO_TLUT: return "no-tlut";
    case GX_TEX_DECODE_GUEST_READ: return "guest-read-failed";
    case GX_TEX_DECODE_NO_SPACE: return "no-space";
    }
    return "unknown";
}

gx_texture_decode_status gx_metal_decode_bound_texture(
    const gx_fifo_state *state, unsigned map, uint8_t *rgba_out,
    size_t rgba_capacity, size_t *rgba_len_out) {
    if (rgba_len_out) *rgba_len_out = 0;
    if (!state || map > 7 || !rgba_out) return GX_TEX_DECODE_UNSUPPORTED;
    gx_metal_texture texture;
    gx_metal_texture_from_bp(state->bp, map, &texture);
    if (!texture.valid) return GX_TEX_DECODE_NOT_BOUND;
    size_t rgba_len = (size_t)texture.width * texture.height * 4;
    if (rgba_capacity < rgba_len) return GX_TEX_DECODE_NO_SPACE;
    /* Draw-time texel snapshot (map 0) wins over live guest RAM,
     * which the guest may have overwritten since the draw. */
    size_t source_size = gx_texture_size((enum gx_format)texture.format,
                                         texture.width, texture.height);
    const uint8_t *snap = NULL;
    if (map == 0 && state->tex0_snapshot_valid &&
        state->tex0_snapshot_bytes &&
        state->tex0_snapshot_address == texture.guest_address &&
        state->tex0_snapshot_format == texture.format &&
        state->tex0_snapshot_width == texture.width &&
        state->tex0_snapshot_height == texture.height &&
        state->tex0_snapshot_byte_count >= source_size)
        snap = state->tex0_snapshot_bytes;
    if (!snap && !state->guest_read) return GX_TEX_DECODE_GUEST_READ;
    int paletted = texture.format == GX_C4 || texture.format == GX_C8 ||
                   texture.format == GX_C14X2;
    if (!paletted) {
        int rc = snap ? gx_decode_rgba8((enum gx_format)texture.format,
                                        texture.width, texture.height,
                                        snap, source_size, rgba_out,
                                        rgba_capacity)
                      : gx_metal_decode_texture(&texture,
                                                state->guest_read,
                                                state->guest_user,
                                                rgba_out, rgba_capacity);
        if (rc != 0)
            return GX_TEX_DECODE_GUEST_READ;
        if (rgba_len_out) *rgba_len_out = rgba_len;
        return GX_TEX_DECODE_OK;
    }
    if (texture.tlut_format > GX_TLUT_RGB5A3)
        return GX_TEX_DECODE_UNSUPPORTED;
    const gx_tlut_load *load = NULL;
    for (unsigned i = 0; i < GX_TLUT_LOAD_SLOTS; i++) {
        if (state->tlut_loads[i].valid &&
            state->tlut_loads[i].dest == texture.tlut_offset) {
            load = &state->tlut_loads[i];
            break;
        }
    }
    size_t entries = texture.format == GX_C4 ? 16
                     : texture.format == GX_C8 ? 256 : 16384;
    if (!load || !load->byte_count)
        return GX_TEX_DECODE_NO_TLUT;
    /* Partial TLUT loads are legal (guest loads only the entries
     * it uses; GXLoadTlut size is in 32-byte units). Rejecting a
     * load shorter than the full palette dropped the whole
     * texture. Read what was loaded into a zeroed palette;
     * indices past the load read entry 0, not a decode failure. */
    size_t palette_read = load->byte_count < entries * 2
                              ? load->byte_count : entries * 2;
    uint8_t *source = malloc(source_size);
    uint8_t *palette = calloc(entries, 2);
    if (!source || !palette) {
        free(source);
        free(palette);
        return GX_TEX_DECODE_NO_SPACE;
    }
    gx_texture_decode_status status = GX_TEX_DECODE_OK;
    if (snap)
        memcpy(source, snap, source_size);
    else if (state->guest_read(state->guest_user, texture.guest_address,
                               source, source_size) != 0)
        status = GX_TEX_DECODE_GUEST_READ;
    if (status == GX_TEX_DECODE_OK) {
        /* TMEM snapshot taken at load time wins over live guest
         * RAM (which the guest may have reused since). */
        size_t pal_snap = load->snapshot_bytes < palette_read
                          ? load->snapshot_bytes : palette_read;
        memcpy(palette, load->palette, pal_snap);
        if (pal_snap < palette_read &&
            (!state->guest_read ||
             state->guest_read(state->guest_user,
                              load->guest_address + (uint32_t)pal_snap,
                              palette + pal_snap, palette_read - pal_snap) != 0))
            status = GX_TEX_DECODE_GUEST_READ;
    }
    if (status == GX_TEX_DECODE_OK &&
        gx_decode_rgba8_tlut((enum gx_format)texture.format,
                                  texture.width, texture.height, source,
                                  source_size,
                                  (enum gx_tlut_format)texture.tlut_format,
                                  palette, entries, rgba_out,
                                  rgba_capacity) != 0)
        status = GX_TEX_DECODE_UNSUPPORTED;
    free(source);
    free(palette);
    if (status == GX_TEX_DECODE_OK && rgba_len_out)
        *rgba_len_out = rgba_len;
    return status;
}

/* ---- Decoded-texture cache (see gx_metal.h) ---- */

void gx_texture_cache_init(gx_texture_cache *cache) {
    if (!cache) return;
    memset(cache, 0, sizeof *cache);
    cache->initialized = 1;
}

static void cache_drop_entry(gx_texture_cache_entry *entry) {
    free(entry->rgba);
    memset(entry, 0, sizeof *entry);
}

void gx_texture_cache_free(gx_texture_cache *cache) {
    if (!cache) return;
    for (unsigned i = 0; i < GX_TEXTURE_CACHE_ENTRIES; i++)
        cache_drop_entry(&cache->entries[i]);
    memset(cache, 0, sizeof *cache);
}

void gx_texture_cache_invalidate_all(gx_texture_cache *cache) {
    if (!cache) return;
    for (unsigned i = 0; i < GX_TEXTURE_CACHE_ENTRIES; i++)
        cache_drop_entry(&cache->entries[i]);
    cache->invalidations++;
}

void gx_texture_cache_invalidate_address(gx_texture_cache *cache,
                                         uint32_t address, size_t size) {
    if (!cache) return;
    uint64_t begin = address;
    uint64_t end = begin + (size ? size : 1);
    int dropped = 0;
    for (unsigned i = 0; i < GX_TEXTURE_CACHE_ENTRIES; i++) {
        gx_texture_cache_entry *entry = &cache->entries[i];
        if (!entry->valid) continue;
        size_t texel_bytes = gx_texture_size(
            (enum gx_format)entry->format, entry->width, entry->height);
        uint64_t entry_begin = entry->guest_address;
        uint64_t entry_end = entry_begin + texel_bytes;
        int overlaps = begin < entry_end && entry_begin < end;
        if (!overlaps && entry->palette_bytes) {
            uint64_t pal_begin = entry->palette_address;
            uint64_t pal_end = pal_begin + entry->palette_bytes;
            overlaps = begin < pal_end && pal_begin < end;
        }
        if (overlaps) {
            cache_drop_entry(entry);
            dropped = 1;
        }
    }
    if (dropped) cache->invalidations++;
}

gx_texture_decode_status gx_texture_cache_get(
    gx_texture_cache *cache, const gx_fifo_state *state, unsigned map,
    const gx_texture_cache_entry **entry_out) {
    if (entry_out) *entry_out = NULL;
    if (!cache || !state || map > 7) return GX_TEX_DECODE_UNSUPPORTED;
    if (!cache->initialized) gx_texture_cache_init(cache);
    if (cache->generation_seen != state->bp_tex_generation) {
        /* BP texture registers / TLUT / EFB copy changed since the
         * entries were decoded: drop them all (documented coarse
         * invalidation) rather than risk stale pixels. */
        gx_texture_cache_invalidate_all(cache);
        cache->generation_seen = state->bp_tex_generation;
    }
    gx_metal_texture binding;
    gx_metal_texture_from_bp(state->bp, map, &binding);
    if (!binding.valid) return GX_TEX_DECODE_NOT_BOUND;
    uint32_t palette_address = 0, palette_bytes = 0;
    for (unsigned i = 0; i < GX_TLUT_LOAD_SLOTS; i++) {
        if (state->tlut_loads[i].valid &&
            state->tlut_loads[i].dest == binding.tlut_offset) {
            palette_address = state->tlut_loads[i].guest_address;
            palette_bytes = state->tlut_loads[i].byte_count;
            break;
        }
    }
    for (unsigned i = 0; i < GX_TEXTURE_CACHE_ENTRIES; i++) {
        gx_texture_cache_entry *entry = &cache->entries[i];
        if (entry->valid &&
            entry->guest_address == binding.guest_address &&
            entry->format == binding.format &&
            entry->width == binding.width &&
            entry->height == binding.height &&
            entry->tlut_offset == binding.tlut_offset &&
            entry->tlut_format == binding.tlut_format &&
            entry->palette_address == palette_address &&
            entry->palette_bytes == palette_bytes) {
            entry->last_used = ++cache->use_counter;
            cache->hits++;
            if (entry_out) *entry_out = entry;
            return GX_TEX_DECODE_OK;
        }
    }
    cache->misses++;
    size_t rgba_len = (size_t)binding.width * binding.height * 4;
    uint8_t *rgba = malloc(rgba_len);
    if (!rgba) return GX_TEX_DECODE_NO_SPACE;
    size_t decoded_len = 0;
    gx_texture_decode_status status = gx_metal_decode_bound_texture(
        state, map, rgba, rgba_len, &decoded_len);
    if (status != GX_TEX_DECODE_OK) {
        free(rgba);
        return status; /* failures are not cached */
    }
    gx_texture_cache_entry *slot = NULL;
    for (unsigned i = 0; i < GX_TEXTURE_CACHE_ENTRIES; i++) {
        if (!cache->entries[i].valid) {
            slot = &cache->entries[i];
            break;
        }
        if (!slot || cache->entries[i].last_used < slot->last_used)
            slot = &cache->entries[i];
    }
    if (slot->valid) cache->evictions++;
    cache_drop_entry(slot);
    slot->guest_address = binding.guest_address;
    slot->format = binding.format;
    slot->width = binding.width;
    slot->height = binding.height;
    slot->tlut_offset = binding.tlut_offset;
    slot->tlut_format = binding.tlut_format;
    slot->palette_address = palette_address;
    slot->palette_bytes = palette_bytes;
    slot->rgba = rgba;
    slot->rgba_len = decoded_len;
    slot->last_used = ++cache->use_counter;
    slot->valid = 1;
    if (entry_out) *entry_out = slot;
    return GX_TEX_DECODE_OK;
}

/* Clip-space audit histogram (gx_fifo.h): NDC bounds and
 * quadrant counts over every submitted vertex. */
static void audit_clip(gx_fifo_state *state,
                       const gx_metal_vertex *out, size_t count) {
    for (size_t i = 0; i < count; i++) {
        const float *p = out[i].position;
        state->stat_clip_vertices++;
        if (!isfinite(p[0]) || !isfinite(p[1]) ||
            !isfinite(p[3]) || p[3] <= 0.0f) {
            state->stat_clip_outside++;
            continue;
        }
        float nx = p[0] / p[3], ny = p[1] / p[3];
        int first = state->stat_clip_quadrants[0] +
                        state->stat_clip_quadrants[1] +
                        state->stat_clip_quadrants[2] +
                        state->stat_clip_quadrants[3] == 0;
        if (first || nx < state->stat_clip_min_x)
            state->stat_clip_min_x = nx;
        if (first || nx > state->stat_clip_max_x)
            state->stat_clip_max_x = nx;
        if (first || ny < state->stat_clip_min_y)
            state->stat_clip_min_y = ny;
        if (first || ny > state->stat_clip_max_y)
            state->stat_clip_max_y = ny;
        state->stat_clip_quadrants[(ny >= 0.0f ? 2 : 0) +
                                   (nx >= 0.0f ? 1 : 0)]++;
        if (nx < -1.0f || nx > 1.0f || ny < -1.0f || ny > 1.0f)
            state->stat_clip_outside++;
    }
}

static gx_texgen0 record_texgen0(const gx_draw_record *record) {
    return texgen0_decode(record->state.bp[0x00],
                          record->state.xf_numtex,
                          record->state.xf_texgen[0]);
}

/* Snapshot matrix rows as floats. The record carries the full
 * XF matrix memory (gx_fifo.h), so any id <= 61 resolves here
 * regardless of the diagnostic slot caps; callers validate
 * id <= 61 first. Normal rows exist only for id <= 29. */
static void snapshot_pos_matrix(const gx_draw_record *record,
                                unsigned id, float out[12]) {
    for (unsigned k = 0; k < 12; k++)
        out[k] = xf_float(record->state.xf_pos_matrix[id * 4 + k]);
}
static void snapshot_normal_matrix(const gx_draw_record *record,
                                   unsigned id, float out[9]) {
    for (unsigned k = 0; k < 9; k++)
        out[k] = id <= 29
            ? xf_float(record->state.xf_normal_matrix[id * 3 + k])
            : 0.0f;
}
static void snapshot_tex_matrix(const gx_draw_record *record,
                                unsigned id, float out[12]) {
    if (id == 60) { /* GX_IDENTITY: synthesized, as gx_fifo.c */
        for (unsigned k = 0; k < 12; k++) out[k] = 0.0f;
        out[0] = out[5] = out[10] = 1.0f;
        return;
    }
    snapshot_pos_matrix(record, id, out);
}

/* Transform every record's vertices with its snapshot projection
 * (XF 0x1020-0x1026 at xf_misc[0x20..0x26]) and snapshot matrix
 * memory, unless explicit modelview/projection override them
 * (gx_metal.h). Per-record isolation: a record that cannot
 * transform (position/tex matrix id > 61, unknown snapshot
 * projection, broken tiling) drops alone -- counted in
 * the dropped out-params and the state
 * counters -- while its neighbours render; accepted records
 * and vertices are compacted to the front of records[]/out[]
 * with vertex_start rebased. Returns accepted vertices;
 * *accepted_records_out receives the accepted record count. */
static size_t transform_records(gx_fifo_state *state,
                                const gx_vertex *scratch,
                                size_t total_vertices,
                                gx_draw_record *records,
                                size_t record_count,
                                const float modelview[12],
                                const float projection[16],
                                gx_metal_vertex *out,
                                size_t *accepted_records_out,
                                size_t *dropped_records_out,
                                size_t *dropped_vertices_out) {
    size_t expected_start = 0;
    size_t write_vertex = 0, write_record = 0;
    size_t dropped_records = 0, dropped_vertices = 0;
    for (size_t r = 0; r < record_count; r++) {
        /* Copy the header fields we need before compaction can
         * overwrite records[r] (write_record <= r). The snapshot
         * is read through `record` only before the copy below,
         * and when write_record == r the copy is a self-assign
         * of the same slot after transforming. */
        gx_draw_record *record = &records[r];
        size_t vertex_start = record->vertex_start;
        size_t vertex_count = record->vertex_count;
        int bad = vertex_start != expected_start ||
                  vertex_count > total_vertices - expected_start;
        expected_start += vertex_count;
        float snapshot_projection[16];
        const float *record_projection = projection;
        if (!bad && !record_projection) {
            if (projection_from_xf_words(
                    &record->state.xf_misc[0x20],
                    snapshot_projection) != 0)
                bad = 1;
            else
                record_projection = snapshot_projection;
        }
        gx_texgen0 texgen = record_texgen0(record);
        if (!bad) {
            for (size_t i = 0; i < vertex_count && !bad; i++) {
                const gx_vertex *v = &scratch[vertex_start + i];
                if (!modelview && v->position_matrix_index > 61)
                    bad = 1;
                /* Texgen is independent of the modelview
                 * override: it replaces position matrices only. */
                if (texgen.apply && v->tex0_matrix_index > 61)
                    bad = 1;
            }
        }
        if (bad) {
            dropped_records++;
            dropped_vertices += vertex_count;
            state->stat_dropped_records++;
            state->stat_dropped_record_vertices += vertex_count;
            continue;
        }
        unsigned last_id = 0, last_tex_id = 0;
        int have_last = 0, have_last_tex = 0;
        float pos[12], nrm[9], tex[12];
        for (size_t i = 0; i < vertex_count; i++) {
            size_t index = vertex_start + i;
            const float *tex_matrix = NULL;
            if (texgen.apply) {
                unsigned tex_id = scratch[index].tex0_matrix_index;
                if (!have_last_tex || tex_id != last_tex_id) {
                    snapshot_tex_matrix(record, tex_id, tex);
                    last_tex_id = tex_id;
                    have_last_tex = 1;
                }
                tex_matrix = tex;
            }
            if (modelview) {
                transform_one(&scratch[index], modelview, NULL,
                              record_projection, &texgen, tex_matrix,
                              &out[write_vertex]);
            } else {
                unsigned id = scratch[index].position_matrix_index;
                if (!have_last || id != last_id) {
                    snapshot_pos_matrix(record, id, pos);
                    snapshot_normal_matrix(record, id, nrm);
                    last_id = id;
                    have_last = 1;
                }
                transform_one(&scratch[index], pos, nrm,
                              record_projection, &texgen, tex_matrix,
                              &out[write_vertex]);
            }
            /* Snapshot viewport depth range (XF 0x101A-0x101F at
             * xf_misc[0x1A..]) + clip mode (XF 0x1005). */
            apply_viewport_depth_clip(&out[write_vertex],
                                      &record->state.xf_misc[0x1a],
                                      record->state.xf_misc[5]);
            write_vertex++;
        }
        if (write_record != r)
            records[write_record] = *record;
        records[write_record].vertex_start =
            write_vertex - vertex_count;
        write_record++;
    }
    /* Vertices past the last record (broken tiling) cannot be
     * attributed to a draw; count them dropped, never render. */
    if (expected_start < total_vertices) {
        dropped_vertices += total_vertices - expected_start;
        state->stat_dropped_record_vertices +=
            total_vertices - expected_start;
    }
    *accepted_records_out = write_record;
    *dropped_records_out = dropped_records;
    *dropped_vertices_out = dropped_vertices;
    return write_vertex;
}

int gx_metal_submit_draws(gx_fifo_state *state, const uint8_t *bytes,
                          size_t length, const float modelview[12],
                          const float projection[16],
                          gx_vertex *scratch, gx_metal_vertex *out,
                          size_t capacity, gx_draw_record *records,
                          size_t record_capacity,
                          size_t *record_count_out,
                          gx_metal_draw *draw) {
    if (record_count_out) *record_count_out = 0;
    if (!state || !draw || (length && !bytes) ||
        (capacity && (!scratch || !out)))
        return -1;
    memset(draw, 0, sizeof *draw);
    uint64_t efb_before = state->efb_copy_count;
    uint64_t dropped_cmd_before = state->stat_dropped_commands;
    uint64_t dropped_bytes_before = state->stat_dropped_bytes;
    uint64_t unrendered_before = state->stat_unrendered_primitives;
    uint64_t unknown_before = state->stat_unknown_opcodes;
    size_t record_count = 0;
    gx_fifo_result result = gx_fifo_process_draws(
        state, bytes, length, scratch, capacity, records,
        record_capacity, &record_count);
    draw->fifo_status = result.status;
    draw->fifo_offset = result.offset;
    draw->draws = result.draws;
    draw->efb_copy_count = state->efb_copy_count;
    draw->efb_copies_this_submit = state->efb_copy_count - efb_before;
    draw->efb_last_copy = state->efb_last_copy;
    draw->xfb_present_pending = state->xfb_present_pending;
    draw->tev_stage_count = ((state->bp[0x00] >> 10) & 0xfu) + 1;
    gx_metal_pipeline_from_bp(state->bp, &draw->pipeline);
    gx_metal_texture_from_bp(state->bp, 0, &draw->texture0);
    /* Partial-chunk acceptance: even on a FIFO TRUNCATED/
     * NO_SPACE stop, the completed prefix (result.vertices /
     * record_count) transforms and is returned; fifo_offset
     * is where the caller resumes. Counted drops inside the
     * chunk already continued past the offending command in
     * gx_fifo.c. */
    size_t accepted_vertices = 0;
    if (records) {
        size_t accepted_records = 0;
        accepted_vertices = transform_records(
            state, scratch, result.vertices, records, record_count,
            modelview, projection, out, &accepted_records,
            &draw->dropped_records, &draw->dropped_record_vertices);
        if (record_count_out) *record_count_out = accepted_records;
        draw->draws = accepted_records;
    } else {
        /* Legacy end-of-chunk transform (gx_metal.h): final XF
         * projection and final XF matrix memory for every
         * vertex, including draws before a mid-chunk change.
         * Triangle-granular isolation: a triangle with an
         * out-of-range matrix id drops alone (counted, output
         * compacted); neighbours still render. */
        float xf_projection[16];
        int projection_bad = 0;
        if (!projection) {
            if (gx_xf_projection(state, xf_projection) != 0)
                projection_bad = 1;
            else
                projection = xf_projection;
        }
        gx_texgen0 texgen = texgen0_decode(state->bp[0x00],
                                           state->xf[0x103f],
                                           state->xf[0x1040]);
        size_t write_vertex = 0;
        for (size_t base = 0; base + 3 <= result.vertices;
             base += 3) {
            int bad = projection_bad;
            for (size_t i = base; i < base + 3 && !bad; i++) {
                if (!modelview &&
                    scratch[i].position_matrix_index > 61)
                    bad = 1;
                if (texgen.apply &&
                    !tex_matrix_id_valid(
                        scratch[i].tex0_matrix_index))
                    bad = 1;
            }
            if (bad) {
                draw->dropped_records++;
                draw->dropped_record_vertices += 3;
                state->stat_dropped_records++;
                state->stat_dropped_record_vertices += 3;
                continue;
            }
            for (size_t i = base; i < base + 3; i++) {
                float pos[12], nrm[9], tex[12];
                const float *pos_ptr = modelview;
                const float *nrm_ptr = NULL;
                const float *tex_ptr = NULL;
                if (!modelview) {
                    unsigned id = scratch[i].position_matrix_index;
                    /* id <= 61 validated above; normal rows
                     * exist only for id <= 29 (zero beyond,
                     * matching the record path). */
                    gx_xf_position_matrix(state, id, pos);
                    if (gx_xf_normal_matrix(state, id, nrm) != 0)
                        memset(nrm, 0, sizeof nrm);
                    pos_ptr = pos;
                    nrm_ptr = nrm;
                }
                if (texgen.apply) {
                    gx_xf_tex_matrix(state,
                                     scratch[i].tex0_matrix_index,
                                     tex);
                    tex_ptr = tex;
                }
                transform_one(&scratch[i], pos_ptr, nrm_ptr,
                              projection, &texgen, tex_ptr,
                              &out[write_vertex]);
                apply_viewport_depth_clip(&out[write_vertex],
                                          &state->xf[0x101a],
                                          state->xf[0x1005]);
                write_vertex++;
            }
        }
        accepted_vertices = write_vertex;
        if (!accepted_vertices)
            draw->draws = 0;
    }
    draw->vertices = accepted_vertices;
    draw->dropped_commands =
        state->stat_dropped_commands - dropped_cmd_before;
    draw->dropped_bytes =
        state->stat_dropped_bytes - dropped_bytes_before;
    draw->unrendered_primitives =
        state->stat_unrendered_primitives - unrendered_before;
    draw->unknown_opcodes =
        state->stat_unknown_opcodes - unknown_before;
    if (draw->fifo_status == GX_FIFO_OK && draw->dropped_records)
        draw->fifo_status = GX_FIFO_UNSUPPORTED_LAYOUT;
    audit_clip(state, out, accepted_vertices);
    return 0;
}

int gx_metal_submit(gx_fifo_state *state, const uint8_t *bytes,
                    size_t length, const float modelview[12],
                    const float projection[16], gx_vertex *scratch,
                    gx_metal_vertex *out, size_t capacity,
                    gx_metal_draw *draw) {
    /* records NULL: legacy end-of-chunk transform (gx_metal.h). */
    return gx_metal_submit_draws(state, bytes, length, modelview,
                                 projection, scratch, out, capacity,
                                 NULL, 0, NULL, draw);
}
