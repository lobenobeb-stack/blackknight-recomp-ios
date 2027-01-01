#ifndef WIINATIVE_GX_METAL_H
#define WIINATIVE_GX_METAL_H
#ifdef __cplusplus
extern "C" { /* milestone 8: C++ linkage guard */
#endif

#include <stddef.h>
#include <stdint.h>
#include "gx_fifo.h"
#include "gx_texture.h"

/* Portable GX -> Metal translation layer. Everything here is plain C so
 * it is unit-tested on Linux; the iOS renderer consumes the converted
 * vertices, generated MSL source and pipeline description with Metal. */

typedef struct {
    float position[4]; /* GX clip space, after modelview +
                          projection: -w<=x,y<=w, -w<=z<=0
                          (z/w in [-1,0], near=-1, far=0) */
    float color[4];
    float uv[2];        /* texcoord 0 mirror */
    float uvs[8][2];    /* per-set texcoords (m19) */
    uint8_t has_uv_mask;
    float normal[4]; /* xyz + 0; matches MSL float4 layout */
} gx_metal_vertex;

/* Transform guest vertices: modelview is a row-major 3x4 matrix,
 * projection a row-major 4x4 matrix. Either may be NULL for
 * identity. No texgen context here: uv passes through raw. The
 * submit paths below apply texgen 0. Output position is GX
 * clip space (-w<=z<=0); the MSL vertex shader remaps
 * z += w into Metal's [0,w] volume before [[position]], so
 * Metal hardware performs homogeneous clipping, while the
 * software framebuffer (gx_softfb) clips against the GX
 * volume on the CPU. */
void gx_transform_vertices(const gx_vertex *in, size_t count,
                           const float modelview[12],
                           const float projection[16],
                           gx_metal_vertex *out);

typedef enum {
    GX_TEV_REPLACE = 0,
    GX_TEV_MODULATE,
    GX_TEV_ADD,
    GX_TEV_SUBTRACT,
    GX_TEV_BLEND /* mix(previous, texture, vertex alpha) */
} gx_tev_op;

typedef struct {
    gx_tev_op color_op;
    gx_tev_op alpha_op;
    int use_texture;
    int use_vertex_color;
    float konst[4];
} gx_tev_stage;

/* Generate MSL vertex+fragment source for up to 4 TEV stages.
 * Returns the byte count written (excluding NUL), or -1 if the buffer
 * is too small or the stage count is invalid. */
int gx_metal_shader_source(const gx_tev_stage *stages, size_t stage_count,
                           char *out, size_t capacity);

/* ---- BP/XF-decoded TEV, fog and lighting configuration ----
 * Register layouts follow the WiiBrew Hardware/GX pages and the
 * YAGCD chapter 5 BP/XF register lists; the arithmetic is the
 * simplified float model documented here, not cycle-exact TEV.
 *
 * TEV stages: BP gen-mode (0x00) bits 10-13 hold stage_count-1.
 * Per stage s, the color combiner is BP 0xC0+2s and the alpha
 * combiner BP 0xC1+2s (interleaved pairs, 16 stages to 0xDF).
 * Color env fields: d/a/b/c input selects are 4 bits each at
 * shifts 0/12/8/4 (d low), bias bits 16-17, subtract bit 18,
 * clamp bit 19, scale bits 20-21, dest reg bits 22-23. Alpha env:
 * swap selects bits 0-3 (parsed, not applied), d/c/b/a selects
 * 3 bits each at shifts 4/7/10/13, then bias/sub/clamp/scale/dest
 * as color. Stage math (float, per channel):
 *   dest = clamp_or_range((d +/- mix(a, b, c) + bias) * scale)
 * with bias 0/+0.5/-0.5 (bias 3 is the compare mode: unsupported,
 * treated as bias 0 and flagged in compare_unsupported), scale
 * 1/2/4/0.5, clamp bit = saturate to [0,1], otherwise the signed
 * TEV range approximated as [-1024/255, 1023/255]. Color inputs
 * use GX numbering 0 CPREV, 1 APREV, 2 C0, 3 A0, 4 C1, 5 A1,
 * 6 C2, 7 A2, 8 TEXC, 9 TEXA, 10 RASC, 11 RASA, 12 ONE, 13 HALF,
 * 14 KONST, 15 ZERO; alpha inputs 0 APREV, 1 A0, 2 A1, 3 A2,
 * 4 TEXA, 5 RASA, 6 KONST, 7 ZERO. TEXC/TEXA sample texture(0)
 * with the vertex UV (per-stage texmap/texcoord order BP
 * 0x28-0x2f decoded since milestone 14; swap tables are not
 * applied), RASC/RASA are the (lit) vertex color. Dest regs
 * 0 prev, 1-3 = C0-C2; color dest writes rgb, alpha dest writes a.
 * Initial regs come from BP 0xE0-0xE7 reg colors (signed 11-bit
 * components / 255; prev defaults to the vertex color when never
 * written). Konst colors K0-K3 share BP 0xE0-0xE7 with bit 23 set
 * (8-bit components in the same RA/BG fields); per-stage konst
 * selection is BP 0xF6+s/2, 10 bits at shift 4 (even s) or 14
 * (odd s): kcsel low 5 bits, kasel high 5. kcsel 0-7 are the
 * fractions 1,7/8,3/4,5/8,1/2,3/8,1/4,1/8, 12-15 K0-K3 rgb,
 * 16-19/20-23/24-27/28-31 the R/G/B/A component replicated;
 * kasel 0-7 fractions, 16-19/20-23/24-27/28-31 K R/G/B/A. */
typedef struct {
    uint8_t color_a, color_b, color_c, color_d;
    uint8_t alpha_a, alpha_b, alpha_c, alpha_d;
    uint8_t color_bias, alpha_bias;   /* 0 zero, 1 +half, 2 -half, 3 compare */
    uint8_t color_scale, alpha_scale; /* 0 x1, 1 x2, 2 x4, 3 /2 */
    uint8_t color_dest, alpha_dest;   /* 0 prev, 1-3 C0-C2 */
    int color_subtract, alpha_subtract;
    int color_clamp, alpha_clamp;
    unsigned kcsel, kasel;
    /* TEV order, BP 0x28+s/2 (milestone 14): two stages per
     * register, 12 bits each at shift (s&1)*12 -- texmap bits
     * 0-2, texcoord bits 3-5, texmap-enable bit 6, color
     * channel bits 7-9 (7 = GX_COLOR_NULL). */
    uint8_t texmap, texcoord, color_channel;
    int tex_enable;
} gx_tev_stage_config;

/* Fog from BP 0xEE-0xF2 (YAGCD TEV_FOG_PARAM_0..3 + color):
 * type is BP 0xF1 bits 21-23 (GX numbering: 0 none, 2 linear,
 * 4 exp, 5 exp2, 6/7 reverse exp/exp2), color BP 0xF2 as
 * R bits 16-23, G 8-15, B 0-7. The a/b screen-to-eye parameters
 * (0xEE-0xF0) are carried raw; the shader factor is a documented
 * approximation from NDC depth, not the hardware eye-space
 * conversion (see gx_metal_shader_source_config). */
typedef struct {
    unsigned type;
    float color[3];
    uint32_t param0, param1, param2, param3; /* BP 0xEE-0xF1 raw */
    int enabled; /* type != 0 */
} gx_fog_config;

/* Simplified XF lighting for color channel 0: channel control XF
 * 0x100E (bit 0 enable, bit 1 ambient-from-vertex, bit 2
 * material-from-vertex, bits 3-10 light mask, bits 11-12 diffuse
 * function), ambient XF 0x100A, material XF 0x100C (both packed
 * A<<24|B<<16|G<<8|R), lights at XF 0x600 + 16*i (color word,
 * cos/distance attenuation triples, position, direction). The
 * shader term is ambient + sum over masked lights of
 * light_color * max(dot(normal, dir_to_light), 0), where
 * dir_to_light uses the light direction when nonzero (directional
 * simplification) else normalize(light_pos); attenuation,
 * specular and the alpha channel are not modelled. When lighting
 * is disabled the vertex color passes through unchanged. */
typedef struct {
    int enabled;
    int ambient_from_vertex;
    int material_from_vertex;
    unsigned light_mask;
    unsigned diffuse_function;
    float ambient[4];
    float material[4];
    struct {
        float color[4];
        float position[3];
        float direction[3];
        float cos_attenuation[3];
        float distance_attenuation[3];
    } lights[8];
} gx_lighting_config;

/* PE alpha test, BP 0xF3 (TEV_ALPHAFUNC). Verified field layout:
 * ref0 bits 0-7, ref1 bits 8-15, comp0 bits 16-18, comp1 bits
 * 19-21, logic bits 22-23. (An earlier softfb decode used
 * comp0>>8 / logic>>11 / ref1>>13 / comp1>>21, which turned the
 * common always/always value 0x3F0000 into a discard-everything
 * test.) Compare funcs use GX numbering: 0 never, 1 less,
 * 2 equal, 3 less-equal, 4 greater, 5 not-equal, 6 greater-equal,
 * 7 always, evaluated as alpha8 <cmp> ref. Logic combines the two
 * compares: 0 AND, 1 OR, 2 XOR, 3 XNOR. Shared by the Metal MSL
 * discard and the software framebuffer so both paths agree. */
typedef struct {
    unsigned ref0, ref1;
    unsigned comp0, comp1;
    unsigned logic;
    uint32_t raw; /* BP 0xF3 value as decoded, for diagnostics */
} gx_alpha_test;

void gx_alpha_test_decode(uint32_t raw, gx_alpha_test *out);
/* 1 when a fragment with 8-bit alpha alpha8 passes the test. */
int gx_alpha_test_passes(const gx_alpha_test *test, unsigned alpha8);

typedef struct {
    unsigned stage_count; /* 1-16 */
    gx_tev_stage_config stages[16];
    float reg_color[4][4]; /* prev, C0, C1, C2 initial values */
    int reg_written[4];
    float konst[4][4];     /* K0-K3 */
    int konst_written[4];
    int compare_unsupported; /* any stage used bias==3 compare mode */
    gx_alpha_test alpha_test; /* BP 0xF3, emitted as MSL discard */
    gx_fog_config fog;
    gx_lighting_config lighting;
} gx_tev_config;

/* Decode TEV/fog/lighting config from persistent FIFO state.
 * Returns 0, or -1 on bad arguments. */
int gx_tev_config_from_state(const gx_fifo_state *state,
                             gx_tev_config *config);

/* Generate MSL for a decoded config: vertex shader applies the
 * simplified lighting term (constants baked in), fragment shader
 * samples texture(0) with the interpolated UV for TEXC/TEXA inputs,
 * evaluates each TEV stage into its dest register, discards
 * fragments failing the BP 0xF3 alpha test (gx_alpha_test), and
 * finally mixes prev.rgb toward the fog color by an NDC-depth factor
 * (linear/exp curves by fog type; approximation, see above).
 * Returns bytes written excluding NUL, or -1 if too small/invalid.
 * A 16-stage config needs roughly 8 KiB. */
int gx_metal_shader_source_config(const gx_tev_config *config,
                                  char *out, size_t capacity);

/* Convenience: decode config from state and generate MSL. */
int gx_metal_shader_source_from_state(const gx_fifo_state *state,
                                      char *out, size_t capacity);

/* Pipeline state derived from BP registers (PE Z-mode 0x40, C-mode0 0x41).
 * Blend factors use GX numbering: 0 zero, 1 one, 2 src color,
 * 3 one-minus-src-color, 4 src alpha, 5 one-minus-src-alpha,
 * 6 dst alpha, 7 one-minus-dst-alpha. Depth funcs use GX numbering:
 * 0 never, 1 less, 2 equal, 3 less-equal, 4 greater, 5 not-equal,
 * 6 greater-equal, 7 always. */
typedef struct {
    int blend_enabled;
    int blend_subtract;
    unsigned src_factor;
    unsigned dst_factor;
    int depth_test_enabled;
    int depth_write_enabled;
    unsigned depth_func;
    int color_write_enabled;
    int alpha_write_enabled;
} gx_metal_pipeline;

void gx_metal_pipeline_from_bp(const uint32_t bp[256],
                               gx_metal_pipeline *pipeline);

/* Texture binding decoded from BP texture registers for one map (0-7):
 * image0 (0x88/0xA8 + map) holds width-1, height-1 and format;
 * image3 (0x94/0xB4 + map) holds the guest address >> 5;
 * mode0 (0x80/0xA0 + map) holds wrap modes in its low bits. */
typedef struct {
    unsigned width, height;
    unsigned format;      /* enum gx_format */
    uint32_t guest_address;
    unsigned wrap_s, wrap_t; /* 0 clamp, 1 repeat, 2 mirror */
    unsigned tlut_offset; /* TX_TLUT (0x98/0xB8 + map) bits 0-9:
                             raw TMEM TLUT offset field */
    unsigned tlut_format; /* TX_TLUT bits 10-11: enum gx_tlut_format */
    int valid;            /* image3 bound and format/size decodable;
                             this is the "texture enabled" signal used
                             here (BP gen-mode texgen count is not
                             parsed yet) */
} gx_metal_texture;

int gx_metal_texture_from_bp(const uint32_t bp[256], unsigned map,
                             gx_metal_texture *out);

/* Decode a bound texture from guest memory to RGBA8 for MTLTexture
 * upload. Paletted formats return -1 here (no TLUT context); use
 * gx_metal_decode_bound_texture for those. */
int gx_metal_decode_texture(const gx_metal_texture *texture,
                            gx_guest_read_fn guest_read, void *guest_user,
                            uint8_t *rgba_out, size_t rgba_capacity);

typedef enum {
    GX_TEX_DECODE_OK = 0,
    GX_TEX_DECODE_NOT_BOUND,       /* no valid binding for the map */
    GX_TEX_DECODE_UNSUPPORTED,     /* unknown format / TLUT format */
    GX_TEX_DECODE_NO_TLUT,         /* paletted, but no recorded TLUT
                                      load for the bound offset, or the
                                      load is smaller than the palette */
    GX_TEX_DECODE_GUEST_READ,      /* no guest_read, or read failed */
    GX_TEX_DECODE_NO_SPACE         /* rgba_capacity too small */
} gx_texture_decode_status;

const char *gx_texture_decode_status_name(gx_texture_decode_status status);

/* Decode the texture currently bound to map (0-7) in state to RGBA8,
 * reading texels (and, for paletted formats, the palette recorded by
 * the matching TLUT load) through state->guest_read. On OK,
 * *rgba_len_out (if non-NULL) is width*height*4. Failures are
 * reported honestly via the status; nothing is substituted. */
gx_texture_decode_status gx_metal_decode_bound_texture(
    const gx_fifo_state *state, unsigned map, uint8_t *rgba_out,
    size_t rgba_capacity, size_t *rgba_len_out);

/* Decoded-texture cache keyed by guest address, format, dimensions
 * and palette identity (TLUT offset/format plus the recorded TLUT
 * load's guest address/size). Entries hold owned RGBA8. The cache
 * watches gx_fifo_state.bp_tex_generation: any BP texture-register
 * change, TLUT load, texture invalidate, or EFB copy trigger
 * (gx_fifo.c) invalidates all entries on the next lookup -- coarse
 * but never stale with respect to register state. In-place guest
 * RAM texel rewrites with no register write are NOT detected
 * (matching TMEM behaviour until an invalidate); callers can force
 * it with gx_texture_cache_invalidate_all/_address. LRU eviction
 * beyond GX_TEXTURE_CACHE_ENTRIES distinct keys. */
#define GX_TEXTURE_CACHE_ENTRIES 16
typedef struct {
    uint32_t guest_address;
    unsigned format, width, height;
    unsigned tlut_offset, tlut_format;
    uint32_t palette_address; /* recorded TLUT load, 0 if none */
    uint32_t palette_bytes;
    uint8_t *rgba;            /* owned, width*height*4 when valid */
    size_t rgba_len;
    uint64_t last_used;
    int valid;
} gx_texture_cache_entry;

typedef struct {
    gx_texture_cache_entry entries[GX_TEXTURE_CACHE_ENTRIES];
    uint64_t generation_seen;
    uint64_t use_counter;
    uint64_t hits, misses, evictions, invalidations;
    int initialized;
} gx_texture_cache;

void gx_texture_cache_init(gx_texture_cache *cache);
void gx_texture_cache_free(gx_texture_cache *cache);
/* Drop every entry (pixels freed). Counts as one invalidation. */
void gx_texture_cache_invalidate_all(gx_texture_cache *cache);
/* Drop entries whose texel range [guest_address, +size) overlaps
 * [address, address+size); size 0 means the single address. */
void gx_texture_cache_invalidate_address(gx_texture_cache *cache,
                                         uint32_t address, size_t size);
/* Look up (decoding on miss) the texture bound to map in state.
 * On GX_TEX_DECODE_OK, *entry_out (if non-NULL) borrows the cache
 * entry; its pixels stay valid until the next cache mutation.
 * Failures are not cached. */
gx_texture_decode_status gx_texture_cache_get(
    gx_texture_cache *cache, const gx_fifo_state *state, unsigned map,
    const gx_texture_cache_entry **entry_out);

typedef struct {
    gx_fifo_status fifo_status;
    /* Accepted (transformed) vertices/draws: the completed
     * prefix on a FIFO TRUNCATED/NO_SPACE stop, minus any
     * isolated dropped records. Never zeroed merely because
     * one command/record in the chunk was bad. */
    size_t vertices;
    size_t draws;
    /* Bytes of the chunk consumed (gx_fifo_result.offset):
     * the chunk length when everything was consumed (drops
     * included), else the offset of the command needing more
     * bytes/space, from which the caller resumes. */
    size_t fifo_offset;
    /* This submit's counted drops (deltas of the gx_fifo_state
     * stat_dropped/stat_unrendered counters). */
    uint64_t dropped_commands;
    uint64_t dropped_bytes;
    uint64_t unrendered_primitives;
    uint64_t unknown_opcodes;
    size_t dropped_records;        /* transform-isolated draws */
    size_t dropped_record_vertices;
    gx_metal_pipeline pipeline;
    gx_metal_texture texture0;
    uint64_t efb_copy_count;        /* cumulative, after this submit */
    uint64_t efb_copies_this_submit; /* triggers seen in this chunk;
                                        counted, not performed */
    gx_efb_copy_snapshot efb_last_copy; /* metadata of last trigger */
    int xfb_present_pending; /* unacknowledged XFB presentation flag;
                                metadata only, no frame presented */
    unsigned tev_stage_count; /* BP gen-mode TEV stages, 1-16 */
} gx_metal_draw;

/* XF transform-unit matrices from gx_fifo_state.xf (word-addressed).
 * Position matrix memory is XF 0x0000-0x00FF, normal matrix memory
 * 0x0400-0x045F, projection registers 0x1020-0x1026 (WiiBrew
 * Hardware/GX/Transform Unit). A GX matrix id steps by 3
 * (GX_PNMTX0=0, GX_PNMTX1=3, ...): the position matrix (row-major
 * 3x4) lives at XF word id*4, the normal matrix (row-major 3x3) at
 * 0x400 + id*3. Return 0 on success, -1 if the id is out of range. */
int gx_xf_position_matrix(const gx_fifo_state *state, unsigned matrix_id,
                          float out[12]);
int gx_xf_normal_matrix(const gx_fifo_state *state, unsigned matrix_id,
                        float out[9]);
/* Texture matrix (row-major 3x4) for a GX texture matrix id:
 * a row selector into position matrix memory at XF word id*4
 * (SDK ids GX_TEXMTX0..9 = 30,33,...,57; GX_IDENTITY = 60
 * synthesized; other ids <= 61 read their rows, as hardware
 * does). -1 only when the 12 words leave matrix memory. */
int gx_xf_tex_matrix(const gx_fifo_state *state, unsigned matrix_id,
                     float out[12]);
/* Projection from XF 0x1020-0x1025 + mode 0x1026 (0 perspective,
 * 1 orthographic), as a row-major 4x4. Returns -1 on unknown mode. */
int gx_xf_projection(const gx_fifo_state *state, float out[16]);

/* Process a GX FIFO chunk against persistent state, transform
 * decoded vertices record by record, and report pipeline/texture
 * state. Each gx_draw_record (gx_fifo.h) transforms with its own
 * draw-time snapshot: the projection decoded from the snapshot's
 * XF 0x1020-0x1026 registers (xf_misc[0x20..0x26]) and the
 * snapshot position/normal matrices for each vertex's matrix id,
 * so register/matrix changes between draws in one chunk apply to
 * the draws after them, not retroactively to the whole chunk.
 * An explicit modelview overrides every record's snapshot
 * matrices (normals then pass through untransformed, as in
 * gx_transform_vertices); an explicit projection overrides every
 * snapshot projection. Texgen 0 (XF 0x1040, gated on the BP
 * gen-mode / XF 0x103F texgen count) is applied per record from
 * its snapshot texgen word and snapshot texture matrices,
 * independent of the modelview override: regular generation
 * from texcoord-0 / geometry / normal sources, AB11 or ABC1
 * input form, ST or STQ projection (gx_metal.c documents the
 * field layout and the unapplied modes: emboss, color, other
 * source rows, dual/post matrix leave uv raw). Without those
 * overrides, a record with a vertex whose position matrix id
 * is > 61 (matrix_invalid from the >10-distinct-id diagnostic
 * cap alone does NOT reject: the record snapshots full XF
 * matrix memory), or an unknown snapshot projection mode is
 * isolated: only that record drops (counted in
 * draw->dropped_records and state stat_dropped_records, its
 * vertices compacted out, later records rebased), its
 * neighbours still render, and fifo_status reports
 * GX_FIFO_UNSUPPORTED_LAYOUT if any record dropped. The same
 * holds for a texture matrix id > 61 whenever texgen 0
 * applies. A FIFO TRUNCATED/NO_SPACE stop likewise transforms
 * and returns the completed prefix (draw->fifo_offset is the
 * resume point), not vertices=0.
 * Record overflow surfaces as GX_FIFO_NO_SPACE from the FIFO
 * layer, with the completed prefix accepted. The summary
 * (pipeline/texture0/tev_stage_count/EFB) still describes
 * end-of-chunk state; per-draw state lives in the records.
 * A NULL records selects the legacy end-of-chunk transform
 * instead (see gx_metal_submit) and stores no records.
 * record_count_out may be NULL; when given it receives the
 * number of accepted records stored (compacted: dropped
 * records removed, vertex_start rebased), including on
 * FIFO/transform errors.
 * Returns 0 on success, -1 on bad arguments; FIFO errors are
 * reported in draw->fifo_status. */
int gx_metal_submit_draws(gx_fifo_state *state, const uint8_t *bytes,
                          size_t length, const float modelview[12],
                          const float projection[16],
                          gx_vertex *scratch, gx_metal_vertex *out,
                          size_t capacity, gx_draw_record *records,
                          size_t record_capacity,
                          size_t *record_count_out,
                          gx_metal_draw *draw);

/* Legacy wrapper: gx_metal_submit_draws with records NULL. Every
 * vertex in the chunk transforms with END-of-chunk state -- a
 * NULL modelview uses each vertex's matrix id looked up in the
 * final XF matrix memory, a NULL projection uses the final XF
 * projection registers -- so a matrix/projection/BP change
 * between draws in one chunk applies retroactively to earlier
 * draws, and the summary pipeline/texture is the final binding.
 * Kept for existing callers; new rendering paths should use
 * gx_metal_submit_draws and consume the per-draw records.
 * Explicit matrices override XF (the diagnostic path); texgen 0
 * still applies from end-of-chunk state. A triangle with an
 * out-of-range matrix id (position, or texture when texgen 0
 * applies) drops alone (counted, output compacted) and
 * fifo_status reports GX_FIFO_UNSUPPORTED_LAYOUT; the rest of
 * the chunk still renders. Returns 0 on
 * success, -1 on bad arguments; FIFO errors are reported in
 * draw->fifo_status. */
int gx_metal_submit(gx_fifo_state *state, const uint8_t *bytes,
                    size_t length, const float modelview[12],
                    const float projection[16], gx_vertex *scratch,
                    gx_metal_vertex *out, size_t capacity,
                    gx_metal_draw *draw);
#ifdef __cplusplus
}
#endif
#endif
