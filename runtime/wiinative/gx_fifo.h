#ifndef WIINATIVE_GX_FIFO_H
#define WIINATIVE_GX_FIFO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One decoded vertex, ready for the Metal backend. Positions are guest
 * coordinates (pre-transform); the renderer applies XF matrices. */
typedef struct {
    float x, y, z;
    float nx, ny, nz;
    float u, v;                 /* texcoord 0 mirror */
    float uvs[8][2];            /* per-set texcoords 0-7 (m19) */
    uint8_t rgba[4];
    uint8_t has_normal;
    uint8_t has_uv;             /* texcoord 0 present */
    uint8_t has_uv_mask;        /* bit n: texcoord n present (m19) */
    uint8_t position_matrix_index;
    /* Texture matrix id for texcoord 0 (GX_TEXMTX0=30, step 3,
     * GX_IDENTITY=60): CP matrix-index A bits 6-11 by default,
     * overridden by the per-vertex Tex0 matrix byte (VCD_LO
     * bit 1). Meaningful only when texgen 0 is enabled; the
     * transform applies it in gx_metal.c, not here. */
    uint8_t tex0_matrix_index;
    uint8_t tex_matrix_index[8]; /* per-texcoord matrix id (m19) */
} gx_vertex;

typedef enum {
    GX_FIFO_OK,
    GX_FIFO_BAD_ARGUMENT,
    GX_FIFO_TRUNCATED,
    GX_FIFO_UNSUPPORTED_COMMAND,
    GX_FIFO_UNSUPPORTED_LAYOUT,
    GX_FIFO_INVALID_VERTEX,
    GX_FIFO_INVALID_COUNT,
    GX_FIFO_NO_SPACE
} gx_fifo_status;

typedef struct {
    gx_fifo_status status;
    /* Bytes consumed: the input length on success (including any
     * counted dropped/unrendered commands skipped inside), or
     * the offset of the command that needs more bytes/space on
     * GX_FIFO_TRUNCATED / GX_FIFO_NO_SPACE. Vertices/draws are
     * the completed prefix before that command and are valid
     * for the caller to accept (partial-chunk acceptance). */
    size_t offset;
    size_t vertices;  /* Complete triangles only, as expanded vertices. */
    size_t draws;     /* Primitive commands completed. */
} gx_fifo_result;

/* Guest-memory reader for indexed vertex arrays and display lists.
 * Returns 0 on success. Addresses are guest addresses. */
typedef int (*gx_guest_read_fn)(void *user, uint32_t address, uint8_t *out,
                                size_t size);
/* Guest-memory writer for EFB->XFB copies (gx_softfb.h). Returns 0
 * on success; the whole [address, address+size) range must be
 * validated by the callback before any byte moves, so a failed
 * row write leaves that row untouched. Addresses are guest
 * physical (BP 0x4b << 5), as guest_read addresses are. */
typedef int (*gx_guest_write_fn)(void *user, uint32_t address,
                                 const uint8_t *data, size_t size);

/* One recorded TLUT load (BP 0x64 source / 0x65 execute). dest is
 * the raw TMEM TLUT offset field, matching TX_TLUT bits 0-9
 * exactly (observed real-title value 528). Hardware copies palette
 * bytes into TMEM at load time, so the first 512 bytes (full C4/C8
 * palette) are snapshotted here when guest_read is available;
 * reading guest RAM at decode time would let a guest that reuses
 * palette RAM after loading corrupt colors. Larger C14X2 palettes
 * snapshot the first 512 bytes and read the rest live. */
#define GX_TLUT_LOAD_SLOTS 32
#define GX_TLUT_SNAPSHOT_BYTES 512
typedef struct {
    uint32_t dest;          /* raw TMEM TLUT offset field */
    uint32_t guest_address; /* physical palette address (BP 0x64 << 5) */
    uint32_t byte_count;
    uint32_t snapshot_bytes;
    uint8_t palette[GX_TLUT_SNAPSHOT_BYTES];
    int valid;
} gx_tlut_load;

/* Snapshot of the most recent EFB copy trigger (BP copy-control
 * 0x52 bit14 = copy to XFB, bit11 = clear EFB after copy; the
 * canonical GX_LOAD_BP_REG(0x52004803), YAGCD 8.2.4.1. A texture
 * copy writes 0x0003 | format<<4 instead, bit14 clear, and is
 * NOT counted here). The FIFO layer owns no EFB pixels: the host
 * renderer performs the copy from this snapshot --
 * gx_softfb_efb_copy_to_guest encodes the EFB rect as YUV422
 * into guest RAM at dest_address with dest_stride_bytes row
 * pitch, then applies the bit11 clear. Until the host does so,
 * guest RAM at dest_address is NOT updated.
 * xfb_presentation is the host-facing flag that such a copy was
 * triggered and not yet acknowledged via
 * gx_fifo_ack_xfb_presentation; it does not mean a frame was
 * displayed (VI scanout selection is wii_hle_vi_scanout_info).
 * Register fields (YAGCD ch. 5 BP list; WiiBrew Hardware/GX
 * Blitting Processor): source rect 0x49 (x bits 0-9, y bits
 * 10-19), size 0x4a (width-1 / height-1 in the same fields),
 * destination 0x4b (physical address >> 5), destination row
 * stride 0x4d (low 10 bits, in 32-byte units: a 640-pixel
 * YUV422 row is 1280 bytes = stride 40), clear color 0x4f/0x50,
 * clear z 0x51. */
typedef struct {
    uint64_t sequence;      /* 1-based copy trigger number */
    uint64_t draws_before;  /* m63: primitive draws completed before
                               this trigger in stream order; host
                               must encode only those draws before
                               the copy, later draws after it */
    uint32_t control;       /* raw BP 0x52 value */
    unsigned src_x, src_y;
    unsigned width, height;
    uint32_t dest_address;  /* guest physical, BP 0x4b << 5 */
    unsigned dest_stride;   /* BP 0x4d low 10 bits, 32-byte units */
    unsigned dest_stride_bytes; /* dest_stride << 5 (0 = unset) */
    uint32_t clear_ar;      /* BP 0x4f raw */
    uint32_t clear_gb;      /* BP 0x50 raw */
    uint32_t clear_z;       /* BP 0x51 raw */
    int xfb_presentation;   /* dest_address != 0 (see above) */
    int clear_enable;       /* BP 0x52 bit11: clear EFB after copy */
    unsigned copy_mode;     /* BP 0x52 bits0-1 (progressive/intlc) */
    unsigned target_format; /* BP 0x52 bits4-7 (texture copies) */
} gx_efb_copy_snapshot;

/* One texel snapshot in the state-owned arena (see
 * gx_draw_snapshot.tex0). Entries are immutable and deduplicated
 * by address+length+content, so identical redraws share one copy
 * and a guest overwriting texture RAM at the same address gets a
 * distinct entry. Records borrow entry bytes; entries are never
 * evicted (records copied by value stay valid), instead capture
 * stops (falling back to live guest reads at decode time) once
 * GX_TEX_SNAPSHOT_ARENA_MAX total bytes are retained. */
#define GX_TEX_SNAPSHOT_MAX_BYTES (1024u * 1024u) /* per draw */
#define GX_TEX_SNAPSHOT_ARENA_MAX (64u * 1024u * 1024u)
typedef struct gx_tex_snapshot_entry {
    uint32_t guest_address;
    uint32_t byte_count;
    uint64_t hash; /* FNV-1a of bytes */
    uint8_t bytes[];
} gx_tex_snapshot_entry;

/* Persistent GX state across FIFO chunks: CP vertex descriptors/formats,
 * array bases/strides, BP registers (24-bit values) and XF registers.
 * Zero-initialize, then optionally set guest_read for indexed geometry. */
typedef struct {
    uint32_t vcd_lo, vcd_hi;
    uint32_t vat_a[8], vat_b[8], vat_c[8];
    uint32_t array_base[16];
    uint32_t array_stride[16];
    uint32_t bp[256];
    uint32_t bp_mask;       /* BP 0xFE one-shot write mask */
    int bp_mask_pending;
    uint32_t xf[0x1100];
    gx_guest_read_fn guest_read;
    void *guest_user;
    /* Optional guest writer for hosts performing the EFB->XFB
     * copy (gx_softfb_efb_copy_to_guest); gx_fifo itself never
     * writes guest RAM. NULL = copies stay metadata only. */
    gx_guest_write_fn guest_write;
    unsigned display_list_depth;
    /* CP matrix-index register A (0x30) PN field: the position/normal
     * matrix index used by vertices without a per-vertex index byte.
     * GX matrix ids step by 3 (GX_PNMTX0=0, GX_PNMTX1=3, ...). */
    uint8_t current_matrix_index;
    /* CP matrix-index A (0x30) TEX0-TEX3 fields (6 bits each at
     * shifts 6/12/18/24) and matrix-index B (0x40) TEX4-TEX7
     * (shifts 0/6/12/18): default texture matrix id per texcoord,
     * overridden per vertex by the VCD_LO matrix bytes.
     * gx_fifo_state_init sets all to GX_IDENTITY (60), matching
     * SDK init; a zeroed state that never saw a CP 0x30/0x40
     * write reads 0 instead. All 8 texcoords surfaced (m19). */
    uint8_t current_tex_matrix_index[8];
    /* Recorded TLUT loads, latest per dest (round-robin eviction
     * beyond GX_TLUT_LOAD_SLOTS distinct dests). */
    gx_tlut_load tlut_loads[GX_TLUT_LOAD_SLOTS];
    unsigned tlut_load_next;
    /* EFB copies triggered via BP copy-control (0x52 bit14 set,
     * bit11 = clear after). Detection/snapshot only here: the
     * host renderer performs the guest-RAM write from
     * efb_last_copy (see gx_efb_copy_snapshot). Source /
     * destination registers (0x49/0x4a/0x4b/0x4d) remain in bp[]. */
    uint64_t efb_copy_count;
    uint32_t efb_copy_last_control;
    /* BP write diagnostics for copy/PE regs, index order:
     * 0x45,0x47,0x48,0x49,0x4a,0x4b,0x4d,0x52. Distinguishes
     * guest never issuing EFB copy from trigger decode missing. */
    uint64_t bp_copy_write_count[8];
    uint32_t bp_copy_last_value[8];
    /* Last EFB copy trigger metadata + unacknowledged XFB
     * presentation flag (see gx_efb_copy_snapshot). */
    gx_efb_copy_snapshot efb_last_copy;
    int xfb_present_pending;
    /* m37 ordered EFB-copy ring: session executes every copy in a
     * chunk in stream order. efb_last_copy alone dropped all but
     * the final copy when a 32KiB WGP flush contained several
     * frames (clear-after-copy + partial rects applied wrongly). */
#define GX_EFB_COPY_RING 16u
    gx_efb_copy_snapshot efb_copy_ring[GX_EFB_COPY_RING];
    unsigned efb_copy_ring_head;   /* next write slot */
    uint64_t efb_copy_ring_total;  /* copies ever pushed */
    /* TEV register colors and konst colors share BP 0xE0-0xE7
     * (YAGCD BP list): bit 23 set selects konst K0-K3, clear
     * selects TEV regs prev/C0/C1/C2; each color is an RA/BG
     * register pair. bp[] alone would lose whichever was written
     * first, so both are retained here (raw 24-bit values, with
     * per-register written masks). */
    uint32_t tev_reg_raw[8];
    uint32_t tev_konst_raw[8];
    unsigned tev_reg_written;   /* bitmask over the 8 registers */
    unsigned tev_konst_written;
    /* Bumped whenever a BP texture register (0x80-0xbf), a TLUT
     * load (0x64/0x65), a texture invalidate (0x66), or an EFB
     * copy trigger changes value. Texture caches key on this to
     * invalidate decoded pixels (gx_metal.h). */
    uint64_t bp_tex_generation;
    /* PE token/finish BP events for the session to forward to
     * the HLE interrupt model: BP 0x47 sets pe_token, BP 0x48
     * increments pe_token_seq (token interrupt), BP 0x45 bit1
     * (draw-done) increments pe_finish_seq. */
    uint16_t pe_token;
    uint64_t pe_token_seq;
    uint64_t pe_finish_seq;
    /* Ordered PE event ring: token values and token/finish
     * interleaving in stream order. Seq counters alone made the
     * session forward every token with the final value, all
     * tokens before all finishes -- a draw-sync callback
     * comparing an earlier token never matched. Drained by the
     * session each GX drain; overflow counted, never silent. */
#define GX_PE_EVENT_CAPACITY 256u
    struct { uint8_t is_token; uint16_t token; }
        pe_events[GX_PE_EVENT_CAPACITY];
    unsigned pe_event_head, pe_event_count;
    uint64_t pe_event_overflow;
    /* Cumulative GX diagnostics (never reset by chunk errors;
     * a chunk the session discards on error may already have
     * counted its completed draws, matching state advancement).
     * Primitive order: 0 quads, 1 triangles, 2 strips, 3 fans. */
    uint64_t stat_draws_by_primitive[4];
    uint64_t stat_vertices_expanded; /* triangle vertices produced */
    uint64_t stat_unsupported_commands;
    unsigned stat_last_unsupported_opcode;
    /* Partial-chunk acceptance accounting: commands skipped
     * without discarding the rest of the chunk. dropped_*
     * covers every skipped command (unknown opcode = 1 byte,
     * lines/points/invalid-count/bad-layout/bad-vertex
     * primitives = 3+n*stride bytes, failed display-list call
     * = 9 bytes); unrendered_primitives and unknown_opcodes
     * are subsets. dropped_records/_vertices are counted by
     * the transform layer (gx_metal.c) when one draw record
     * is isolated (e.g. matrix id > 61) and its neighbours
     * still render. last_dropped_opcode is the most recent
     * skipped command's opcode (0 if none). */
    uint64_t stat_dropped_commands;
    uint64_t stat_dropped_bytes;
    uint64_t stat_unrendered_primitives;
    uint64_t stat_unknown_opcodes;
    uint64_t stat_dropped_records;
    uint64_t stat_dropped_record_vertices;
    unsigned stat_last_dropped_opcode;
    /* Indexed XF loads (LOAD_INDX_A-D, opcodes 0x20/0x28/
     * 0x30/0x38): completed loads per opcode class (position /
     * normal / post / light matrices) and loads whose guest
     * array read failed (XF left untouched for that load). */
    uint64_t stat_indexed_xf_loads[4];
    uint64_t stat_indexed_xf_failures;
    uint32_t stat_tex_format_mask; /* bit per enum gx_format seen
                                      in BP image0 writes, any map */
    unsigned stat_tev_stage_max;   /* max BP gen-mode stages, 1-16 */
    /* Clip-space audit of submitted vertices (gx_metal_submit,
     * after XF modelview/projection): where geometry actually
     * lands in NDC. Quadrants: 0 x<0,y<0; 1 x>=0,y<0;
     * 2 x<0,y>=0; 3 x>=0,y>=0 (screen upper-right). A capture
     * with content only in quadrant 3 means half-scale/offset
     * NDC mapping or a quarter viewport, not missing draws.
     * stat_clip_outside counts w<=0/non-finite/|ndc|>1. */
    uint64_t stat_clip_vertices;
    uint64_t stat_clip_quadrants[4];
    uint64_t stat_clip_outside;
    float stat_clip_min_x, stat_clip_max_x;
    float stat_clip_min_y, stat_clip_max_y;
    /* Texel snapshot arena (gx_tex_snapshot_entry): owned here,
     * borrowed by draw records. gx_fifo_state_init zeroes these
     * (leaking any prior arena); gx_fifo_state_free releases it.
     * tex0_snapshot_* is set only on a state reconstructed from a
     * draw record (gx_draw_snapshot_state) for the decoder. */
    gx_tex_snapshot_entry **tex_snapshots;
    size_t tex_snapshot_count, tex_snapshot_capacity;
    size_t tex_snapshot_bytes; /* retained total, arena bound */
    uint64_t tex_snapshot_captures, tex_snapshot_dedup_hits;
    uint64_t tex_snapshot_skipped; /* too big / arena full / no read */
    const uint8_t *tex0_snapshot_bytes;
    uint32_t tex0_snapshot_address, tex0_snapshot_byte_count;
    unsigned tex0_snapshot_format, tex0_snapshot_width;
    unsigned tex0_snapshot_height;
    int tex0_snapshot_valid;
} gx_fifo_state;

/* Per-draw GX state snapshot, captured at draw time (the state in
 * effect BEFORE the primitive command) so a chunk containing
 * several draws with register changes between them can be rendered
 * draw by draw instead of applying end-of-chunk state to every
 * vertex. bp[] is the full BP register file (texture bindings,
 * TEV combiners, PE/blend/depth, scissor, fog, alpha test, ...);
 * tev_reg_raw/tev_konst_raw retain both colors sharing BP
 * 0xE0-0xE7 exactly as in gx_fifo_state. xf_misc is XF
 * 0x1000-0x102F (lighting/channel control, ambient/material,
 * viewport 0x101A-0x101F, projection 0x1020-0x1026, ...);
 * xf_lights is XF 0x600-0x67F (the 8 lights, 16 words each).
 * tlut_loads copies the recorded TLUT load descriptors (palette
 * bytes still live in guest RAM; see gx_tlut_load). CP/VAT/array
 * state is NOT snapshotted: it only affects vertex decoding,
 * which has already happened when the record is produced. */
typedef struct {
    uint32_t bp[256];
    uint32_t bp_mask;       /* BP 0xFE one-shot write mask */
    int bp_mask_pending;
    uint32_t tev_reg_raw[8];
    uint32_t tev_konst_raw[8];
    unsigned tev_reg_written;
    unsigned tev_konst_written;
    uint32_t xf_misc[48];   /* XF 0x1000-0x102F */
    uint32_t xf_lights[128]; /* XF 0x600-0x67F */
    uint32_t xf_texgen[8];   /* XF 0x1040-0x1047 texgen 0..7 */
    /* Full XF matrix memory at draw time: position rows
     * XF 0x000-0x0FF and normal rows XF 0x400-0x45F, raw
     * float bits. This removes the distinct-id caps of the
     * diagnostic matrix_ids/tex_matrix_ids slots below: the
     * transform reads any id <= 61 (position/tex) directly
     * from here, so a draw using >10 PN ids or >11 tex ids
     * still renders. ~1.4 KiB beside the ~17 KiB TLUT copy. */
    uint32_t xf_pos_matrix[256];
    uint32_t xf_normal_matrix[96];
    uint32_t xf_numtex;      /* XF 0x103F: texgen count, low 4 bits
                                (BP gen-mode bits 0-3 carry the same
                                count; either enables texgen 0) */
    gx_tlut_load tlut_loads[GX_TLUT_LOAD_SLOTS];
    /* Map-0 texel bytes captured at draw-record time (borrowed
     * from the gx_fifo_state arena, <= GX_TEX_SNAPSHOT_MAX_BYTES).
     * Decoding prefers these over live guest RAM, so a guest that
     * overwrites texture RAM later in the step cannot corrupt
     * this earlier draw. tex0_valid=0 (no guest_read, unbound,
     * oversized, arena full) falls back to live reads. */
    const uint8_t *tex0_bytes;
    uint32_t tex0_address, tex0_byte_count;
    unsigned tex0_format, tex0_width, tex0_height;
    int tex0_valid;
} gx_draw_snapshot;

/* One record per completed primitive command, in stream order
 * (display-list primitives appear where the call occurs).
 * vertex_start/vertex_count address the expanded triangle
 * vertices in the caller's out array for this chunk.
 * source_vertices is the guest vertex count before expansion
 * (quad/strip/fan). raw_pos_min/raw_pos_max bound the source
 * vertices' pre-transform guest positions (gx_vertex x/y/z,
 * before the PN matrix/projection) over finite vertices;
 * raw_pos_valid is 0 when no source vertex was finite (the
 * bounds are then zero). uv_min/uv_max bound texcoord 0 over the
 * source vertices when has_uv (direct or indexed tex0 decoded);
 * they are zero when has_uv is 0. matrix_ids lists the distinct
 * position/normal matrix ids used by the source vertices, in
 * first-appearance order, with the XF position matrix (row-major
 * 3x4, XF word id*4) and normal matrix (row-major 3x3, XF
 * 0x400 + id*3) captured at draw time in the matching slots.
 * The id is a 6-bit row selector (SDK GX_PNMTX0..9 step by 3
 * below 30, but hardware reads any id <= 61 whose 12 words fit
 * matrix memory; normal rows only for id <= 29). An id > 61
 * sets matrix_invalid (its slot matrices stay zero); more than
 * 10 distinct ids also sets matrix_invalid and the excess ids
 * are not stored in these diagnostic slots -- but the full
 * matrix-memory snapshot (gx_draw_snapshot.xf_pos_matrix)
 * means the cap no longer rejects the draw in transform;
 * only an id > 61 does, and then only that record drops.
 * tex_matrix_ids/tex_matrix do the same for the texcoord-0
 * texture matrix: the id is a row selector into position
 * matrix memory (row-major 3x4 at XF word id*4; SDK ids
 * GX_TEXMTX0..9 = 30,33,...,57, GX_IDENTITY = 60 whose slot
 * holds the synthesized identity matrix). At most 11 distinct
 * ids are stored; an id > 61 (12 words would leave matrix
 * memory) or an excess id sets tex_matrix_invalid (diagnostic
 * cap only, as above: transform uses the full snapshot and
 * rejects only id > 61, dropping just that record).
 * Tex matrices are snapshotted whether or not texgen 0 is
 * enabled (diagnostics); the transform only requires them when
 * texgen 0 actually generates texcoord 0. */
typedef struct {
    uint64_t stream_index; /* m63: cumulative primitive index */
    size_t vertex_start;
    size_t vertex_count; /* expanded triangle vertices */
    unsigned primitive;  /* 0 quad, 1 triangles, 2 strip, 3 fan */
    unsigned vat_index;
    unsigned source_vertices;
    float raw_pos_min[3];
    float raw_pos_max[3];
    int raw_pos_valid;
    float uv_min[2];
    float uv_max[2];
    int has_uv;
    gx_draw_snapshot state;
    uint8_t matrix_ids[10];
    float pos_matrix[10][12];
    float normal_matrix[10][9];
    unsigned matrix_count;
    int matrix_invalid;
    uint8_t tex_matrix_ids[11];
    float tex_matrix[11][12];
    unsigned tex_matrix_count;
    int tex_matrix_invalid;
} gx_draw_record;

void gx_fifo_state_init(gx_fifo_state *state);
/* Release the texel snapshot arena (records borrowing it dangle
 * afterwards). Optional: the arena is bounded regardless. */
void gx_fifo_state_free(gx_fifo_state *state);

/* Reconstruct a temporary gx_fifo_state from a draw record's
 * snapshot: bp/tev colors restored, xf_misc placed at XF 0x1000,
 * xf_lights at XF 0x600, tlut_loads restored, everything else
 * zero (guest_read/guest_user NULL, no CP/VAT/array state, no
 * stats). Suitable for the state-based decoders (TEV config,
 * pipeline, texture binding, XF projection/lighting). A caller
 * that needs guest memory (texture/TLUT decode) assigns
 * guest_read/guest_user itself after reconstruction. A NULL
 * record yields a zero-initialized state; a NULL out is a no-op. */
void gx_draw_snapshot_state(const gx_draw_record *record,
                            gx_fifo_state *out);

/* Decode XF viewport registers 0x101A-0x101F (raw[6]) to EFB
 * pixels. The SDK (GXSetViewport) writes scale/translate pairs
 * (wd/2, -ht/2, zScale, xOrig+wd/2+342, yOrig+ht/2+342, zTrans):
 * the +342 bias keeps translates positive for off-screen origins,
 * so decoding subtracts it. Full 640x480 at (0,0) is raw
 * (320,-240,*,662,582,*) -> x=0,y=0,w=640,h=480. Any out pointer
 * may be NULL. */
void gx_decode_viewport(const float raw[6], float *x, float *y,
                        float *w, float *h);

/* Decode the XF viewport depth range from raw[2]/raw[5] (the
 * zScale/zTrans pair gx_decode_viewport ignores). The SDK writes
 * raw[2] = (far-near)*16777215 and raw[5] = far*16777215 as
 * floats (WiiBrew Hardware/GX Transform Unit, from libogc
 * GX_SetViewportJitter); the 24-bit fixed-point values represent
 * 0.0..1.0. Window depth is far + (far-near)*(z/w) over the GX
 * clip range z/w in [-1,0] (near plane -> near, far plane ->
 * far; the SDK GXProject formula sz = vp_far + zc/wc*(vp_far -
 * vp_near)), NOT always 1+z/w: that is only the near=0, far=1
 * special case. A far-plane quad under GXSetViewport(...,0,0.5)
 * has window depth 0.5 and passes LESS against a depth buffer
 * cleared to 1; mapping it to depth 1 rejects every fragment.
 * Each field is clamped to [0,1] after scaling (NaN reads as
 * 0); near = far - range is not clamped. Never-written
 * registers decode to near=far=0; callers that treat that as
 * "no viewport yet" must check raw[2]/raw[5] themselves. Any
 * out pointer may be NULL. */
void gx_decode_viewport_depth(const float raw[6], float *near_z,
                              float *far_z);

/* Decode BP scissor registers to effective EFB pixels (inclusive
 * rect). BPMEM_SCISSORTL 0x20 / SCISSORBR 0x21 hold two 12-bit
 * fields each (left<<12|top, right<<12|bottom), every value biased
 * +342 (WiiBrew Hardware/GX Blitting Processor: (0,0,640,528) ->
 * left/top 342, right 981, bottom 869). BPMEM_SCISSOROFFSET 0x59
 * holds signed 10-bit Y/2 (bits 10-19) and X/2 (bits 0-9) fields;
 * GXSetScissorBoxOffset(x,y) writes ((y+342)>>1)<<10|((x+342)>>1)
 * and hardware subtracts twice the signed field from the biased
 * scissor coords, so the effective rect is the decoded rect minus
 * the decoded offset (offset 0,0 = raw 0x02ACAB). Full-screen
 * 640x480 with offset (0,0) decodes to 0,0,639,479. Results are
 * the signed linear rect: the hardware SU test wraps this rect
 * modulo 1024 on each axis (an offset of +/-1024 is a no-op, a
 * rect crossing 1024 draws on both sides), which the rasterizer
 * applies per pixel (gx_softfb scissor_contains); the linear
 * rect itself is not pre-wrapped here. Any out pointer may be
 * NULL. */
void gx_decode_scissor(uint32_t tl, uint32_t br, uint32_t offset_raw,
                       int *x0, int *y0, int *x1, int *y1,
                       int *offset_x, int *offset_y);

/* Acknowledge a pending XFB presentation flag: clears
 * xfb_present_pending and returns the snapshot sequence it
 * referred to, or 0 when nothing was pending. The host should
 * perform the guest-RAM copy (gx_softfb_efb_copy_to_guest)
 * before acknowledging -- see gx_efb_copy_snapshot. */
uint64_t gx_fifo_ack_xfb_presentation(gx_fifo_state *state);

/* Process one FIFO chunk, expanding triangle lists/strips/fans and quads
 * into triangles. Direct and indexed (8/16-bit) attributes are supported
 * for position, normal, color 0 and texcoord 0; other attributes are
 * consumed correctly but not surfaced yet. CP/BP/XF register loads and
 * display-list calls (with guest_read) update state.
 *
 * Partial-chunk acceptance: a command that cannot render but whose
 * length is determinable is skipped and counted in the state's
 * stat_dropped/stat_unrendered counters, and decoding continues
 * with the next command -- lines/line-strips/points (0xa8/0xb0/0xb8),
 * invalid vertex counts, missing-position/bad layouts and bad
 * vertices all consume exactly 3+n*stride bytes; an unknown opcode
 * drops exactly one byte (resync); a failed display-list call
 * (no guest_read, depth/size limit, unreadable, or an inner
 * truncation/no-space after inner draws) drops the 9-byte call,
 * keeping any inner draws already completed. Only
 * GX_FIFO_TRUNCATED (command bytes not all present yet),
 * GX_FIFO_NO_SPACE (vertex/record capacity) and
 * GX_FIFO_BAD_ARGUMENT stop the chunk; on TRUNCATED/NO_SPACE the
 * result's vertices/draws/offset describe the completed prefix,
 * which the caller accepts and resumes from offset. */
gx_fifo_result gx_fifo_process(gx_fifo_state *state, const uint8_t *bytes,
                               size_t length, gx_vertex *out, size_t capacity);

/* gx_fifo_process plus one gx_draw_record per primitive command,
 * appended to records[0..record_capacity) in stream order;
 * display-list recursion appends its records at the call point
 * with vertex_start offset into this chunk's out array. Each
 * record snapshots the state in effect before its primitive (see
 * gx_draw_snapshot), so later register writes in the same chunk
 * never leak into earlier draws. Record overflow is checked
 * before expanding the primitive that would overflow: that
 * primitive is not decoded or expanded and GX_FIFO_NO_SPACE is
 * returned with the vertices/draws completed so far (the
 * accepted-prefix contract of gx_fifo_process). A NULL records
 * disables recording entirely (no overflow, record_capacity
 * ignored); gx_fifo_process is exactly that wrapper.
 * record_count_out may be NULL; when given it receives the number
 * of records stored (0 when records is NULL, and the count
 * completed before a TRUNCATED/NO_SPACE stop otherwise). */
gx_fifo_result gx_fifo_process_draws(gx_fifo_state *state,
                                     const uint8_t *bytes, size_t length,
                                     gx_vertex *out, size_t capacity,
                                     gx_draw_record *records,
                                     size_t record_capacity,
                                     size_t *record_count_out);

/* Convenience wrapper: one self-contained stream with fresh state and no
 * guest memory (direct attributes only). */
gx_fifo_result gx_read_triangles(const uint8_t *bytes, size_t length,
                                 gx_vertex *out, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
