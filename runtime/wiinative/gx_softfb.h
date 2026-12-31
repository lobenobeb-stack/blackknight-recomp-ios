#ifndef WIINATIVE_GX_SOFTFB_H
#define WIINATIVE_GX_SOFTFB_H
#ifdef __cplusplus
extern "C" { /* milestone 8: C++ linkage guard */
#endif

#include <stddef.h>
#include <stdint.h>
#include "gx_metal.h"

/* Software framebuffer capture for headless boot diagnostics.
 *
 * Rasterizes the clip-space triangles gx_metal_submit already
 * produced (XF modelview/projection applied there, exactly as the
 * Metal path consumes them) into an RGB image, so a local boot run
 * can show what the guest is actually drawing without a GPU.
 *
 * Two shading modes:
 *
 *  - Legacy (default, no gx_softfb_set_state call): interpolated
 *    vertex color modulated by a nearest-neighbour texture-0
 *    sample when one is supplied, src-over alpha blend, NDC-z
 *    depth with a less-than test and write. This is what the
 *    original synthetic tests exercise. It is WRONG for the real
 *    title whenever TEV does not modulate: a GX_TEV_REPLACE stage
 *    over a black rasterized color (the common textured-quad
 *    setup) renders black here even though hardware shows the
 *    texture -- the leading hypothesis for black captures with
 *    thousands of draws.
 *
 *  - Configured (gx_softfb_set_state with the guest FIFO state):
 *    TEV-lite + PE-lite, mirroring the float model gx_metal.h
 *    documents for the MSL path. All TEV stages from
 *    gx_tev_config_from_state are evaluated per fragment: regs
 *    prev/C0-C2 initialised from BP 0xE0-0xE7 (prev = vertex
 *    color when never written), color/alpha inputs incl.
 *    TEXC/TEXA/RASC/RASA/konst/one/half/zero, per stage
 *    dest = clamp_or_range((d +/- mix(a, b, c) + bias) * scale)
 *    with bias 0/+0.5/-0.5 (bias 3 is compare mode: unsupported,
 *    treated as bias 0 and counted in diag), scale 1/2/4/0.5,
 *    clamp bit saturates to [0,1], otherwise the signed TEV
 *    range [-1024/255, 1023/255]. Color dest writes rgb, alpha
 *    dest writes a, evaluated color-then-alpha per stage (as the
 *    MSL path does). RASC/RASA are the raw vertex color: XF
 *    lighting is NOT applied here, and fog is NOT applied
 *    (config reports fog enabled so a fogged scene is not
 *    mistaken for a shading bug). Only texture map 0 is sampled
 *    (nearest, repeat wrap) for every TEXC/TEXA input; per-stage
 *    texmap/texcoord selection and swap tables are not applied.
 *    An unbound/invalid texture samples as (0,0,0,0) in this
 *    mode -- honest, and diag records tex validity/dims so a
 *    black replace-texture frame with tex_valid=0 reads as a
 *    texture-binding problem, not a TEV problem.
 *
 *    PE-lite from BP: alpha test 0xF3, blend/color-write cmode0
 *    0x41, depth zmode 0x40 (decoded via gx_metal_pipeline_from_bp
 *    for the latter two). Alpha-test layout (BP 0xF3
 *    TEV_ALPHAFUNC, verified; decoded by the shared
 *    gx_alpha_test_decode in gx_metal.h so softfb and Metal MSL
 *    agree): ref0 bits 0-7, ref1 bits 8-15, comp0 bits 16-18,
 *    comp1 bits 19-21, logic bits 22-23. The common value
 *    0x3F0000 is therefore always AND always (refs 0) and passes
 *    every alpha. Compare funcs use GX numbering (0 never, 1 less,
 *    2 equal, 3 less-equal, 4 greater, 5 not-equal,
 *    6 greater-equal, 7 always) against the fragment alpha as
 *    an 8-bit value; logic 0 AND, 1 OR, 2 XOR, 3 XNOR combines
 *    the two compares. A failed test discards the fragment (no
 *    color or depth write). Note the all-zero reset value of
 *    0xF3 decodes as never AND never = discard everything, and
 *    cmode0=0 has color-write off: that is what the registers
 *    say, so configured mode applies it literally and the diag
 *    counters (alpha_discards, color_write_suppressed) name it.
 *    Blend factors use GX numbering (gx_metal.h); subtract mode
 *    computes dst*dst_factor - src*src_factor, clamped. The
 *    framebuffer keeps an alpha plane (cleared opaque) for
 *    dst-alpha factors and alpha-write; the same blend formula
 *    is applied to the alpha channel (approximation). Depth:
 *    zmode test enable / func / write enable; a disabled test
 *    passes, write still follows the write-enable bit. Alpha
 *    test runs before the depth test (zcomp-location ordering
 *    from cmode1 is not modelled).
 *
 * EFB/XFB: gx_softfb_efb_copy snapshots a rect of this
 * framebuffer (the EFB) into the fb->xfb_* buffer (the presented
 * XFB image) and optionally clears the copied EFB rect, mirroring
 * a BP EFB-copy trigger at capture granularity.
 * gx_softfb_efb_copy_to_guest additionally performs the hardware
 * copy: YUV422 into guest RAM at the BP 0x4b destination with
 * the BP 0x4d row stride, before the BP 0x52 bit11 clear.
 * gx_softfb_vi_scanout_rgb is the matching VI read side: YUV422
 * from the guest XFB the VI registers select (selection itself
 * is wii_hle_vi_scanout_info in wii_hle.h) decoded to RGB.
 * Captures of the real title contain game imagery: local
 * diagnostic use only, never upload.
 */

/* Decoded TEV+PE configuration applied to subsequent draws. */
typedef struct {
    int configured; /* 0 = legacy mode (see header comment) */
    gx_tev_config tev;
    gx_metal_pipeline pe; /* blend/depth/color-write from BP */
    /* Alpha test, BP 0xF3 (layout above, shared decode). */
    gx_alpha_test alpha_test;
    uint32_t bp_zmode, bp_cmode0, bp_alphafunc; /* raw, for diag */
    uint32_t bp_genmode;     /* BP 0x00 raw (TEV stages bits 10-13) */
    uint32_t bp_scissor_tl, bp_scissor_br, bp_scissor_offset;
    /* BP 0x20/0x21/0x59 raw; decoded rect is fb->scissor_* */
    uint32_t bp_tev0_color, bp_tev0_alpha; /* BP 0xC0/0xC1 raw */
    unsigned wrap_s, wrap_t; /* BP mode0 map0: 0 clamp 1 repeat 2 mirror */
    unsigned mag_linear;     /* BP mode0 bit4: 1 = linear mag filter */
} gx_softfb_config;

/* Automated pre-copy EFB vs XFB comparison (aggregate only):
 * computed in gx_softfb_efb_copy before clear. diff_pixels==0
 * proves the snapshot copy is faithful, so corruption visible
 * in XFB was already in the EFB (raster/texture/TEV upstream);
 * diff>0 isolates the copy itself. Quadrants TL,TR,BL,BR;
 * bands are 8 equal row bands; nonblank = != black. */
typedef struct {
    unsigned width, height;
    uint64_t diff_pixels;
    uint64_t efb_hash, xfb_hash; /* FNV-1a over RGB rows */
    unsigned efb_unique, xfb_unique;
    uint64_t efb_nonblank, xfb_nonblank;
    unsigned efb_quad_unique[4], xfb_quad_unique[4];
    uint64_t efb_quad_nonblank[4], xfb_quad_nonblank[4];
    uint64_t efb_band_nonblank[8], xfb_band_nonblank[8];
} gx_softfb_copy_stats;

/* Per-capture diagnostics. Counters accumulate across draws until
 * gx_softfb_reset_diag; the harness prints and resets them at
 * each capture, so a capture line describes exactly the fragments
 * rasterized since the previous capture. */
/* Aggregate transform diagnostics for one draw-state bucket
 * (or the overflow pseudo-bucket), fed only by
 * gx_softfb_draw_record -- plain gx_softfb_draw_triangles draws
 * carry no guest transform and leave valid=0. The raw bbox
 * aggregates the pre-transform source positions
 * (gx_draw_record raw_pos_min/max) across every record draw in
 * the bucket; raw_vertices sums their source vertex counts.
 * Everything else is first-seen only (the bucket key is
 * unchanged, so later draws in the bucket may carry a different
 * PN matrix/projection/viewport-raw): pn_matrix_ids/count/
 * invalid copy the first record's matrix_ids/matrix_count/
 * matrix_invalid, pn_matrix its first position matrix (row-
 * major 3x4, zero when it had none), proj_mode/proj_params its
 * XF projection words 0x1020-0x1026 (xf_misc[0x20..0x26]:
 * 6 params + mode, 0 perspective / 1 orthographic), and
 * viewport_raw its XF viewport words 0x101A-0x101F
 * (xf_misc[0x1a..0x1f], before gx_decode_viewport). Together
 * with the bucket's clip/NDC bbox this separates guest
 * geometry, PN matrix, projection, and viewport causes of
 * misplaced draws. Aggregate numbers only, no imagery. */
typedef struct {
    unsigned valid;        /* a record draw was credited */
    unsigned raw_bbox_valid;
    float raw_min[3], raw_max[3];
    uint64_t raw_vertices; /* summed source vertices */
    uint8_t pn_matrix_ids[10];
    unsigned pn_matrix_count;
    int pn_matrix_invalid;
    float pn_matrix[12];   /* first id's position matrix */
    uint32_t proj_mode;
    float proj_params[6];
    float viewport_raw[6];
} gx_softfb_diag_transform;

/* One distinct draw-state bucket: draws sharing viewport,
 * scissor (decoded + raw BP 0x20/0x21/0x59), genmode/TEV
 * stage-0, alphafunc, zmode, cmode0 and tex-valid aggregate
 * here instead of spamming a line per draw. Buckets are in
 * first-seen order; tex dims are the latest draw's (not part
 * of the key). Legacy mode reports its effective PE state
 * (depth less+write, color/alpha write, src-over blend,
 * alpha always) with raw BP fields zero. Counters are the
 * interval since gx_softfb_reset_diag, like the totals. */
#define GX_SOFTFB_DIAG_STATE_BUCKETS 8
typedef struct {
    unsigned configured;
    float viewport_x, viewport_y, viewport_w, viewport_h;
    int scissor_x0, scissor_y0, scissor_x1, scissor_y1;
    uint32_t bp_genmode, bp_scissor_tl, bp_scissor_br;
    uint32_t bp_scissor_offset, bp_alphafunc, bp_zmode;
    uint32_t bp_cmode0, bp_tev0_color, bp_tev0_alpha;
    unsigned tev_stages;
    const char *stage0_mode; /* gx_softfb_stage0_mode_name */
    unsigned alpha_comp0, alpha_comp1, alpha_logic;
    unsigned alpha_ref0, alpha_ref1;
    unsigned depth_test, depth_func, depth_write;
    unsigned color_write, alpha_write;
    unsigned blend_enabled, blend_subtract, blend_src, blend_dst;
    unsigned tex_valid, tex_width, tex_height;
    uint64_t draws, tris_in, tris_drawn, tris_skipped;
    uint64_t tris_partially_clipped, tris_clipped_away;
    uint64_t fragments, frag_nonblack, alpha_hist[4];
    uint64_t alpha_discards, depth_rejects;
    uint64_t color_write_suppressed, alpha_write_suppressed;
    uint64_t scissor_rejected, bbox_outside_pixels;
    uint64_t pixels_written;
    /* Clip-space bbox over submitted (pre-clip) vertices:
     * raw homogeneous min/max per component, plus NDC
     * (x/w,y/w,z/w) min/max over finite w>0 vertices.
     * Distinguishes all-outside-one-plane (transform/
     * projection/matrix wrong) from degenerate/zero-area.
     * *_valid = at least one vertex contributed. */
    unsigned clip_bbox_valid, ndc_bbox_valid;
    float clip_min[4], clip_max[4];
    float ndc_min[3], ndc_max[3];
    uint64_t clip_vertices, clip_w_nonpositive;
    gx_softfb_diag_transform xform; /* see above; not in key */
} gx_softfb_diag_state;

typedef struct {
    uint64_t draws;            /* draw_triangles calls (one per
                                  draw record in the harness) */
    uint64_t draws_configured, draws_tex_valid;
    uint64_t draws_tex_invalid;
    uint64_t tris_in;          /* source triangles submitted */
    uint64_t tris_drawn;       /* rasterized fan triangles */
    uint64_t tris_skipped;     /* source tris producing nothing:
                                  nonfinite + clipped away +
                                  degenerate (subcounts below) */
    uint64_t tris_partially_clipped; /* survived homogeneous
                                  clipping with a vertex outside */
    uint64_t tris_clipped_away;      /* wholly outside clip vol */
    uint64_t tris_nonfinite, tris_degenerate;
    uint64_t tris_bbox_outside; /* fan tris whose screen bbox
                                  misses the framebuffer entirely */
    uint64_t bbox_pixels;      /* summed clamped fan-tri bbox
                                  area (pre-barycentric) */
    uint64_t bbox_outside_pixels; /* summed bbox area falling
                                  outside the framebuffer */
    uint64_t scissor_rejected; /* in-triangle pixel centres the
                                  scissor test excluded (never
                                  reach the PE stage) */
    uint64_t pixels_written;   /* interval total (fb->pixels_
                                  written is cumulative) */
    uint64_t alpha_write_suppressed; /* passed fragments whose
                                  alpha write cmode0 disabled */
    gx_softfb_diag_state state_buckets[GX_SOFTFB_DIAG_STATE_BUCKETS];
    unsigned state_bucket_count;
    /* Draws whose state matched no bucket once all 8 were
     * taken: counted here, state not retained. */
    uint64_t state_bucket_overflow_draws;
    uint64_t state_bucket_overflow_fragments;
    uint64_t state_bucket_overflow_frag_nonblack;
    uint64_t state_bucket_overflow_alpha_discards;
    uint64_t state_bucket_overflow_depth_rejects;
    uint64_t state_bucket_overflow_scissor_rejected;
    uint64_t state_bucket_overflow_pixels_written;
    unsigned last_state_bucket_plus1; /* 0 = no draw yet,
                                  1..8 = bucket index + 1,
                                  9 = overflow; first-seen
                                  bucket is state_buckets[0] */
    uint64_t fragments;        /* fragments reaching the PE stage */
    uint64_t alpha_hist[4];    /* pre-blend fragment alpha (8-bit):
                                  [0]=0, [1]=1-127, [2]=128-254,
                                  [3]=255; counted before alpha
                                  test / depth so discards show */
    uint64_t frag_nonblack;    /* fragments with any rgb > 0,
                                  pre-blend, before discards */
    uint64_t alpha_discards;   /* fragments failed by alpha test */
    uint64_t depth_rejects;    /* fragments failed by depth test */
    uint64_t color_write_suppressed; /* passed fragments whose
                                  rgb write cmode0 disabled */
    uint64_t compare_unsupported_draws; /* draw calls whose TEV
                                  config used bias==3 compare mode
                                  (treated as bias 0) */
    uint64_t efb_copies;       /* gx_softfb_efb_copy snapshots */
    uint64_t xfb_presents;     /* snapshots taken for presentation */
    unsigned last_copy_efb_unique; /* EFB unique colors pre-clear */
    uint64_t last_copy_efb_nonblank; /* EFB nonblack pre-clear */
    gx_softfb_copy_stats last_copy_stats;
    uint64_t copies_compared, total_diff_pixels;
    /* Guest-RAM XFB writes (gx_softfb_efb_copy_to_guest):
     * completed copies, YUV422 row bytes actually written
     * (padding between rows excluded), failed attempts, and the
     * last completed destination/stride/sequence. */
    uint64_t guest_xfb_writes, guest_xfb_bytes, guest_xfb_errors;
    uint32_t guest_xfb_last_dest;
    unsigned guest_xfb_last_stride_bytes;
    uint64_t guest_xfb_last_sequence;
    /* Interval clip-space bbox totals (same semantics as the
     * per-bucket fields in gx_softfb_diag_state), plus the
     * overflow-bucket bbox. */
    unsigned clip_bbox_valid, ndc_bbox_valid;
    float clip_min[4], clip_max[4];
    float ndc_min[3], ndc_max[3];
    uint64_t clip_vertices, clip_w_nonpositive;
    unsigned overflow_clip_bbox_valid, overflow_ndc_bbox_valid;
    float overflow_clip_min[4], overflow_clip_max[4];
    float overflow_ndc_min[3], overflow_ndc_max[3];
    uint64_t overflow_clip_vertices, overflow_clip_w_nonpositive;
    gx_softfb_diag_transform overflow_xform; /* as bucket xform */
    unsigned tex_valid;        /* last draw call had a texture */
    unsigned tex_width, tex_height; /* its dims (0 when invalid) */
} gx_softfb_diag;

typedef struct {
    unsigned width, height;
    uint8_t *rgb;   /* width*height*3, row-major, top row first */
    uint8_t *alpha; /* width*height, for dst-alpha blend factors */
    float *depth;   /* width*height NDC z, cleared to 1 */
    uint64_t triangles_drawn;  /* rasterized fan triangles after
                                  homogeneous clipping (a clipped
                                  quad counts 2) */
    uint64_t triangles_skipped; /* source triangles wholly clipped
                                  away / non-finite / degenerate */
    uint64_t pixels_written;   /* fragments passing alpha+depth */
    /* Viewport in framebuffer pixels (GX XF viewport decoded by
     * the caller, scaled from EFB coordinates): NDC [-1,1] maps
     * into this rect, not blindly the full image. Defaults to
     * the full framebuffer. Scissor is an inclusive pixel clip
     * rect (GX BP 0x20/0x21), default full. Without these a
     * quarter-viewport guest draw and a half-scale NDC bug look
     * identical in captures. */
    float viewport_x, viewport_y, viewport_w, viewport_h;
    /* Linear scissor rect (inclusive); the per-pixel hardware
     * test wraps it modulo 1024 per axis, so values outside
     * [0,1024) are meaningful and must not be pre-clamped. */
    int scissor_x0, scissor_y0, scissor_x1, scissor_y1;
    gx_softfb_config config; /* shading state for subsequent draws */
    gx_softfb_diag diag;     /* per-capture counters, see above */
    uint8_t clear_r, clear_g, clear_b; /* color of the last clear:
                                  what the current image was
                                  cleared with before drawing */
    /* Last EFB-copy snapshot (the presented XFB image), sized
     * xfb_width x xfb_height; NULL/0 until the first copy. It
     * survives EFB clears/draws until the next copy replaces it. */
    uint8_t *xfb_rgb;   /* xfb_width*xfb_height*3, top row first */
    uint8_t *xfb_alpha; /* xfb_width*xfb_height */
    unsigned xfb_width, xfb_height;
    int xfb_valid;
} gx_softfb;

/* Allocate a width x height framebuffer (640x480 for captures).
 * Returns 0, or -1 on bad arguments / out of memory. Starts in
 * legacy shading mode, cleared black. */
int gx_softfb_init(gx_softfb *fb, unsigned width, unsigned height);
void gx_softfb_free(gx_softfb *fb);

/* Fill with a solid color (alpha opaque), reset depth, and record
 * the clear color in fb->clear_*. Counters keep running (diag is
 * reset explicitly via gx_softfb_reset_diag). */
void gx_softfb_clear(gx_softfb *fb, uint8_t r, uint8_t g, uint8_t b);

/* Set viewport rect / scissor clip in framebuffer pixels.
 * Non-positive viewport size restores the full framebuffer. */
void gx_softfb_set_viewport(gx_softfb *fb, float x, float y,
                            float w, float h);
void gx_softfb_set_scissor(gx_softfb *fb, int x0, int y0,
                           int x1, int y1);

/* Decode TEV+PE config from guest FIFO state and apply it to
 * subsequent draws (configured mode, header comment). The state
 * is copied into the framebuffer; the caller may reuse/free its
 * copy immediately. state == NULL restores legacy mode. Returns
 * 0, or -1 on a NULL framebuffer. Callers feeding a whole step's
 * vertices at once (the boot harness) apply the end-of-step
 * state to every draw in the step: state changes mid-step are
 * not replayed per draw, same limitation as viewport/scissor. */
int gx_softfb_set_state(gx_softfb *fb, const gx_fifo_state *state);

/* Zero the per-capture diagnostic counters. */
void gx_softfb_reset_diag(gx_softfb *fb);

/* Inferred stage-0 color mode for diagnostics: "replace",
 * "modulate", "pass-ras", "pass-prev", "custom", or
 * "legacy-modulate" when unconfigured. Inference is from the
 * canonical combiner encodings (replace: d=TEXC, mix term zero;
 * modulate: d=ZERO, mix(0, RASC, TEXC) or swapped; pass: d=RASC
 * or CPREV with a zero mix term); anything else is "custom". */
const char *gx_softfb_stage0_mode_name(const gx_softfb *fb);

/* Human-readable blend mode for diagnostics, e.g.
 * "legacy-src-over", "off", "src-alpha/one-minus-src-alpha",
 * "one/one-subtract". Writes into buf (always NUL-terminated
 * when capacity > 0). */
void gx_softfb_blend_desc(const gx_softfb *fb, char *buf,
                          size_t capacity);

/* Rasterize count/3 clip-space triangles under the current
 * shading config. tex_rgba (width*height*4 RGBA8, may be NULL)
 * is sampled nearest with repeat wrap as texture map 0.
 * Triangles are clipped homogeneously (Sutherland-Hodgman
 * against the GX clip volume -w<=x,y<=w, -w<=z<=0 -- GX
 * clip z/w is [-1,0], not Metal [0,1] -- interpolating
 * color/uv/normal in clip space, fan-triangulated) before
 * the perspective divide; only wholly-outside, non-finite,
 * or degenerate
 * triangles are skipped (counted). */
/* Rasterize one per-draw record: applies the record's snapshot
 * TEV/PE/viewport/scissor, draws vertices[record->vertex_start ..
 * +vertex_count), then restores the prior config/viewport/scissor.
 * tex_rgba is that draw's decoded texture map 0 (may be NULL). */
void gx_softfb_draw_record(gx_softfb *fb,
                           const gx_metal_vertex *vertices,
                           const gx_draw_record *record,
                           const uint8_t *tex_rgba,
                           unsigned tex_width, unsigned tex_height);

void gx_softfb_draw_triangles(gx_softfb *fb,
                              const gx_metal_vertex *vertices,
                              size_t count,
                              const uint8_t *tex_rgba,
                              unsigned tex_width, unsigned tex_height);

/* Count pixels differing from the given clear color. */
uint64_t gx_softfb_nonblank_pixels(const gx_softfb *fb,
                                   uint8_t r, uint8_t g, uint8_t b);

/* Snapshot the EFB rect (src_x, src_y, width, height), clipped
 * to the framebuffer, into the XFB buffer at its top-left
 * (xfb_width/xfb_height become the clipped size), counting
 * diag.efb_copies and diag.xfb_presents. When clear_after is
 * set, the copied EFB rect is then cleared to
 * (clear_r, clear_g, clear_b, clear_alpha) with depth reset,
 * as an EFB copy with clear does. Returns 0, or -1 on bad
 * arguments, an empty clipped rect, or out of memory (the
 * previous XFB snapshot is kept on failure). */
int gx_softfb_efb_copy(gx_softfb *fb, unsigned src_x, unsigned src_y,
                       unsigned width, unsigned height,
                       int clear_after, uint8_t clear_r,
                       uint8_t clear_g, uint8_t clear_b,
                       uint8_t clear_alpha);

/* Perform a BP 0x52 bit14 EFB->XFB copy into guest RAM: encode
 * the snapshot rect (clipped to the framebuffer, as
 * gx_softfb_efb_copy clips) as YUV422 (Y0 Cb Y1 Cr per pixel
 * pair; an odd clipped width duplicates its last pixel) and
 * write each row at copy->dest_address + y*stride, where stride
 * is copy->dest_stride_bytes (BP 0x4d << 5), or the packed row
 * size when the guest left BP 0x4d unset (0). Row padding bytes
 * between the packed row and the stride are never written.
 * Only after every row lands does the XFB snapshot update and
 * the bit11 clear apply (clear color/alpha from BP 0x4f/0x50 in
 * the snapshot, alpha plane preserved in the snapshot; YUV422
 * itself carries no alpha). Returns 0, or -1 on bad arguments,
 * a stride smaller than the packed row, address overflow, or a
 * guest-write failure -- then the EFB is NOT cleared and the
 * previous XFB snapshot is kept, though guest rows before the
 * failing one may already have landed (counted in diag). */
int gx_softfb_efb_copy_to_guest(gx_softfb *fb,
                                const gx_efb_copy_snapshot *copy,
                                gx_guest_write_fn guest_write,
                                void *guest_user);

/* VI scanout read: decode width x height YUV422 at guest
 * physical `address` (the TFBL/BFBL selection from
 * wii_hle_vi_scanout_info) into rgb (width*height*3, top row
 * first). stride_bytes is the guest row pitch, 0 = packed
 * width*2. Width must be even. Returns 0, or -1 on bad
 * arguments or a guest-read failure (rgb then partially
 * written). No scaling/filtering/interlace weave: rows are the
 * selected field's buffer exactly as stored. */
int gx_softfb_vi_scanout_rgb(uint32_t address,
                             gx_guest_read_fn guest_read,
                             void *guest_user, unsigned width,
                             unsigned height, unsigned stride_bytes,
                             uint8_t *rgb, size_t rgb_cap);

/* Count XFB snapshot pixels differing from the given color. */
unsigned gx_softfb_unique_colors(const gx_softfb *fb, int xfb);
uint64_t gx_softfb_xfb_nonblank_pixels(const gx_softfb *fb,
                                       uint8_t r, uint8_t g, uint8_t b);

/* Write a binary PPM (P6). Returns 0, or -1 on failure. */
int gx_softfb_write_ppm(const gx_softfb *fb, const char *path);
/* Write the XFB snapshot as a binary PPM (P6). -1 if none. */
/* YUV422 (guest XFB format): pairs of RGB pixels -> Y0 Cb Y1 Cr
 * bytes (BT.601 limited range as VI scanout). Encode/decode for
 * guest-RAM XFB writes/capture comparison; round-trip is lossy. */
int gx_yuv422_encode(const uint8_t *rgb, unsigned width, unsigned height,
                     unsigned stride_bytes, uint8_t *out, size_t out_cap);
int gx_yuv422_decode(const uint8_t *yuv, unsigned width, unsigned height,
                     unsigned stride_bytes, uint8_t *rgb, size_t rgb_cap);
int gx_softfb_write_xfb_ppm(const gx_softfb *fb, const char *path);
#ifdef __cplusplus
}
#endif
#endif
