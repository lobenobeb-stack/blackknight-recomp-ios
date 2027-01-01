#include "gx_fifo.h"

static void gx_pe_event_push(gx_fifo_state *state, int is_token,
                             uint16_t token) {
    if (state->pe_event_count >= GX_PE_EVENT_CAPACITY) {
        state->pe_event_overflow++;
        return;
    }
    unsigned slot = (state->pe_event_head + state->pe_event_count) %
                    GX_PE_EVENT_CAPACITY;
    state->pe_events[slot].is_token = (uint8_t)is_token;
    state->pe_events[slot].token = token;
    state->pe_event_count++;
}


#include <math.h>
#include <stdlib.h>
#include <string.h>

/* GX FIFO command opcodes:
 *   0x00 NOP            0x08 load CP register   0x10 load XF registers
 *   0x40 display list   0x48 invalidate vtx cache
 *   0x61 load BP register
 *   0x80 quads  0x90 triangles  0x98 triangle strip  0xa0 triangle fan
 *   0xa8 lines  0xb0 line strip 0xb8 points   (low 3 bits: VAT index)
 */

void gx_fifo_state_init(gx_fifo_state *state) {
    memset(state, 0, sizeof *state);
    /* SDK init leaves every texcoord on GX_IDENTITY (60); the
     * guest's CP matrix-index writes replace these per texcoord. */
    for (unsigned i = 0; i < 8; i++)
        state->current_tex_matrix_index[i] = 60;
}

void gx_fifo_state_free(gx_fifo_state *state) {
    if (!state) return;
    for (size_t i = 0; i < state->tex_snapshot_count; i++)
        free(state->tex_snapshots[i]);
    free(state->tex_snapshots);
    state->tex_snapshots = NULL;
    state->tex_snapshot_count = state->tex_snapshot_capacity = 0;
    state->tex_snapshot_bytes = 0;
}

/* Tiled source size for a texture binding; mirrors
 * gx_texture_size (gx_texture.c) so gx_fifo stays linkable
 * alone. Format ids are enum gx_format (gx_texture.h). */
static size_t tex_source_size(unsigned format, unsigned width,
                              unsigned height) {
    unsigned tile_w, tile_h;
    size_t tile_bytes;
    if (!width || !height || width > 1024 || height > 1024) return 0;
    switch (format) {
    case 0: case 8: case 14: tile_w = 8; tile_h = 8; tile_bytes = 32; break;
    case 1: case 2: case 9:  tile_w = 8; tile_h = 4; tile_bytes = 32; break;
    case 3: case 4: case 5: case 10:
        tile_w = 4; tile_h = 4; tile_bytes = 32; break;
    case 6: tile_w = 4; tile_h = 4; tile_bytes = 64; break;
    default: return 0;
    }
    return ((width + tile_w - 1) / tile_w) *
           ((height + tile_h - 1) / tile_h) * tile_bytes;
}

/* Capture map-0 texels into the arena (see gx_fifo.h). BP map-0
 * regs: image0 0x88 (w-1/h-1/format), image3 0x94 (addr >> 5). */
static void capture_tex0_snapshot(gx_fifo_state *state,
                                  gx_draw_snapshot *snapshot) {
    uint32_t image0 = state->bp[0x88], image3 = state->bp[0x94];
    unsigned width = (image0 & 0x3ffu) + 1;
    unsigned height = ((image0 >> 10) & 0x3ffu) + 1;
    unsigned format = (image0 >> 20) & 0xfu;
    uint32_t address = (image3 & 0x1fffffu) << 5;
    size_t size = image3 ? tex_source_size(format, width, height) : 0;
    if (!size || !state->guest_read ||
        size > GX_TEX_SNAPSHOT_MAX_BYTES) {
        if (size) state->tex_snapshot_skipped++;
        return;
    }
    uint8_t *bytes = malloc(size);
    if (!bytes) { state->tex_snapshot_skipped++; return; }
    if (state->guest_read(state->guest_user, address, bytes, size) != 0) {
        free(bytes);
        state->tex_snapshot_skipped++;
        return;
    }
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    for (size_t i = 0; i < state->tex_snapshot_count; i++) {
        gx_tex_snapshot_entry *entry = state->tex_snapshots[i];
        if (entry->guest_address == address &&
            entry->byte_count == size && entry->hash == hash &&
            memcmp(entry->bytes, bytes, size) == 0) {
            free(bytes);
            state->tex_snapshot_dedup_hits++;
            snapshot->tex0_bytes = entry->bytes;
            snapshot->tex0_address = address;
            snapshot->tex0_byte_count = (uint32_t)size;
            snapshot->tex0_format = format;
            snapshot->tex0_width = width;
            snapshot->tex0_height = height;
            snapshot->tex0_valid = 1;
            return;
        }
    }
    if (state->tex_snapshot_bytes + size > GX_TEX_SNAPSHOT_ARENA_MAX) {
        free(bytes);
        state->tex_snapshot_skipped++;
        return;
    }
    if (state->tex_snapshot_count == state->tex_snapshot_capacity) {
        size_t grown = state->tex_snapshot_capacity
                           ? state->tex_snapshot_capacity * 2 : 16;
        gx_tex_snapshot_entry **entries =
            realloc(state->tex_snapshots, grown * sizeof *entries);
        if (!entries) { free(bytes); state->tex_snapshot_skipped++; return; }
        state->tex_snapshots = entries;
        state->tex_snapshot_capacity = grown;
    }
    gx_tex_snapshot_entry *entry = malloc(sizeof *entry + size);
    if (!entry) { free(bytes); state->tex_snapshot_skipped++; return; }
    entry->guest_address = address;
    entry->byte_count = (uint32_t)size;
    entry->hash = hash;
    memcpy(entry->bytes, bytes, size);
    free(bytes);
    state->tex_snapshots[state->tex_snapshot_count++] = entry;
    state->tex_snapshot_bytes += size;
    state->tex_snapshot_captures++;
    snapshot->tex0_bytes = entry->bytes;
    snapshot->tex0_address = address;
    snapshot->tex0_byte_count = (uint32_t)size;
    snapshot->tex0_format = format;
    snapshot->tex0_width = width;
    snapshot->tex0_height = height;
    snapshot->tex0_valid = 1;
}

/* Snapshot the draw-relevant state (gx_fifo.h). CP/VAT/array
 * state, stats and guest callbacks are deliberately excluded. */
static void capture_draw_snapshot(gx_fifo_state *state,
                                  gx_draw_snapshot *snapshot) {
    memcpy(snapshot->bp, state->bp, sizeof snapshot->bp);
    memcpy(snapshot->tev_reg_raw, state->tev_reg_raw,
           sizeof snapshot->tev_reg_raw);
    memcpy(snapshot->tev_konst_raw, state->tev_konst_raw,
           sizeof snapshot->tev_konst_raw);
    snapshot->tev_reg_written = state->tev_reg_written;
    snapshot->tev_konst_written = state->tev_konst_written;
    memcpy(snapshot->xf_misc, &state->xf[0x1000],
           sizeof snapshot->xf_misc);
    memcpy(snapshot->xf_lights, &state->xf[0x600],
           sizeof snapshot->xf_lights);
    memcpy(snapshot->xf_texgen, &state->xf[0x1040],
           sizeof snapshot->xf_texgen);
    memcpy(snapshot->xf_pos_matrix, &state->xf[0x000],
           sizeof snapshot->xf_pos_matrix);
    memcpy(snapshot->xf_normal_matrix, &state->xf[0x400],
           sizeof snapshot->xf_normal_matrix);
    snapshot->xf_numtex = state->xf[0x103f];
    memcpy(snapshot->tlut_loads, state->tlut_loads,
           sizeof snapshot->tlut_loads);
    snapshot->tex0_bytes = NULL;
    snapshot->tex0_valid = 0;
    capture_tex0_snapshot(state, snapshot);
}

void gx_draw_snapshot_state(const gx_draw_record *record,
                            gx_fifo_state *out) {
    if (!out) return;
    gx_fifo_state_init(out);
    if (!record) return;
    const gx_draw_snapshot *snapshot = &record->state;
    memcpy(out->bp, snapshot->bp, sizeof out->bp);
    memcpy(out->tev_reg_raw, snapshot->tev_reg_raw,
           sizeof out->tev_reg_raw);
    memcpy(out->tev_konst_raw, snapshot->tev_konst_raw,
           sizeof out->tev_konst_raw);
    out->tev_reg_written = snapshot->tev_reg_written;
    out->tev_konst_written = snapshot->tev_konst_written;
    memcpy(&out->xf[0x1000], snapshot->xf_misc,
           sizeof snapshot->xf_misc);
    memcpy(&out->xf[0x600], snapshot->xf_lights,
           sizeof snapshot->xf_lights);
    memcpy(&out->xf[0x1040], snapshot->xf_texgen,
           sizeof snapshot->xf_texgen);
    memcpy(&out->xf[0x000], snapshot->xf_pos_matrix,
           sizeof snapshot->xf_pos_matrix);
    memcpy(&out->xf[0x400], snapshot->xf_normal_matrix,
           sizeof snapshot->xf_normal_matrix);
    out->xf[0x103f] = snapshot->xf_numtex;
    memcpy(out->tlut_loads, snapshot->tlut_loads,
           sizeof out->tlut_loads);
    out->tex0_snapshot_bytes = snapshot->tex0_bytes;
    out->tex0_snapshot_address = snapshot->tex0_address;
    out->tex0_snapshot_byte_count = snapshot->tex0_byte_count;
    out->tex0_snapshot_format = snapshot->tex0_format;
    out->tex0_snapshot_width = snapshot->tex0_width;
    out->tex0_snapshot_height = snapshot->tex0_height;
    out->tex0_snapshot_valid = snapshot->tex0_valid;
    /* guest_read/guest_user stay NULL (gx_fifo_state_init): the
     * snapshot carries no guest memory. */
}

void gx_decode_viewport(const float raw[6], float *x, float *y,
                        float *w, float *h) {
    if (!raw) return;
    if (w) *w = 2.0f * raw[0];
    if (h) *h = -2.0f * raw[1];
    if (x) *x = raw[3] - raw[0] - 342.0f;
    /* raw[1] is -ht/2, so yOrig = yTrans + raw[1] - 342. */
    if (y) *y = raw[4] + raw[1] - 342.0f;
}

static float gx_viewport_depth_field(float raw) {
    float value = raw / 16777215.0f;
    if (!(value > 0.0f)) return 0.0f; /* negative, zero, NaN */
    return value > 1.0f ? 1.0f : value;
}

void gx_decode_viewport_depth(const float raw[6], float *near_z,
                              float *far_z) {
    if (!raw) return;
    float far_value = gx_viewport_depth_field(raw[5]);
    float range = gx_viewport_depth_field(raw[2]);
    if (far_z) *far_z = far_value;
    if (near_z) *near_z = far_value - range;
}

static int gx_sign_extend10(uint32_t field) {
    return field & 0x200u ? (int)field - 0x400 : (int)field;
}

void gx_decode_scissor(uint32_t tl, uint32_t br, uint32_t offset_raw,
                       int *x0, int *y0, int *x1, int *y1,
                       int *offset_x, int *offset_y) {
    int off_x = gx_sign_extend10(offset_raw & 0x3ffu) * 2 - 342;
    int off_y = gx_sign_extend10((offset_raw >> 10) & 0x3ffu) * 2 - 342;
    if (offset_x) *offset_x = off_x;
    if (offset_y) *offset_y = off_y;
    if (x0) *x0 = (int)((tl >> 12) & 0xfffu) - 342 - off_x;
    if (y0) *y0 = (int)(tl & 0xfffu) - 342 - off_y;
    if (x1) *x1 = (int)((br >> 12) & 0xfffu) - 342 - off_x;
    if (y1) *y1 = (int)(br & 0xfffu) - 342 - off_y;
}

uint64_t gx_fifo_ack_xfb_presentation(gx_fifo_state *state) {
    if (!state || !state->xfb_present_pending) return 0;
    state->xfb_present_pending = 0;
    return state->efb_last_copy.sequence;
}

static uint32_t read_word(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static unsigned field(uint32_t v, unsigned shift, unsigned bits) {
    return (v >> shift) & ((1u << bits) - 1u);
}

static unsigned component_bytes(unsigned type) {
    /* GX component types: 0=U8, 1=S8, 2=U16, 3=S16, 4=F32. */
    return type <= 1 ? 1 : type <= 3 ? 2 : 4;
}

static unsigned color_bytes(unsigned type) {
    /* GX color types: 0=RGB565, 1=RGB8, 2=RGBX8, 3=RGBA4, 4=RGBA6, 5=RGBA8. */
    static const unsigned sizes[6] = {2, 3, 4, 2, 3, 4};
    return type < 6 ? sizes[type] : 0;
}

static float read_component(const uint8_t *p, unsigned type, unsigned shift) {
    float value;
    switch (type) {
    case 0: value = p[0]; break;
    case 1: value = (int8_t)p[0]; break;
    case 2: value = (p[0] << 8) | p[1]; break;
    case 3: value = (int16_t)((p[0] << 8) | p[1]); break;
    default: {
        uint32_t bits = read_word(p);
        memcpy(&value, &bits, sizeof value);
        return value;
    }
    }
    return value / (float)(1u << shift);
}

static uint8_t expand4(unsigned x) { return (uint8_t)((x << 4) | x); }
static uint8_t expand5(unsigned x) { return (uint8_t)((x << 3) | (x >> 2)); }
static uint8_t expand6(unsigned x) { return (uint8_t)((x << 2) | (x >> 4)); }

static void read_color(const uint8_t *p, unsigned type, int has_alpha,
                       uint8_t rgba[4]) {
    rgba[3] = 255;
    switch (type) {
    case 0: { /* RGB565 */
        unsigned v = (p[0] << 8) | p[1];
        rgba[0] = expand5(v >> 11);
        rgba[1] = expand6((v >> 5) & 63);
        rgba[2] = expand5(v & 31);
        break;
    }
    case 1: /* RGB8 */
    case 2: /* RGBX8 */
        rgba[0] = p[0]; rgba[1] = p[1]; rgba[2] = p[2];
        break;
    case 3: { /* RGBA4: AAAA RRRR GGGG BBBB */
        unsigned v = (p[0] << 8) | p[1];
        rgba[0] = expand4((v >> 8) & 15);
        rgba[1] = expand4((v >> 4) & 15);
        rgba[2] = expand4(v & 15);
        if (has_alpha) rgba[3] = expand4(v >> 12);
        break;
    }
    case 4: { /* RGBA6: 6 bits per channel, R first */
        unsigned v = (p[0] << 16) | (p[1] << 8) | p[2];
        rgba[0] = expand6(v >> 18);
        rgba[1] = expand6((v >> 12) & 63);
        rgba[2] = expand6((v >> 6) & 63);
        if (has_alpha) rgba[3] = expand6(v & 63);
        break;
    }
    default: /* RGBA8 */
        rgba[0] = p[0]; rgba[1] = p[1]; rgba[2] = p[2];
        if (has_alpha) rgba[3] = p[3];
        break;
    }
}

/* Attribute descriptor for one VAT slot. attr: 0 pos, 1 normal, 2/3 color,
 * 4..11 texcoord 0..7. Fills type (VCD), direct byte size, and the
 * format details needed to decode a direct element. */
typedef struct {
    unsigned vcd_type; /* 0 none, 1 direct, 2 index8, 3 index16 */
    unsigned direct_size;
    unsigned components;
    unsigned comp_type;
    unsigned shift;
    int has_alpha;
    unsigned index_count; /* NormalIndex3: 3 normal indices */
} attr_desc;

static void describe_attr(const gx_fifo_state *state, unsigned vat_index,
                          unsigned attr, attr_desc *desc) {
    uint32_t a = state->vat_a[vat_index];
    uint32_t b = state->vat_b[vat_index];
    uint32_t c = state->vat_c[vat_index];
    memset(desc, 0, sizeof *desc);
    if (attr < 4)
        desc->vcd_type = field(state->vcd_lo, 9 + 2 * attr, 2);
    else
        desc->vcd_type = field(state->vcd_hi, 2 * (attr - 4), 2);
    if (!desc->vcd_type) return;

    switch (attr) {
    case 0: /* position */
        desc->components = field(a, 0, 1) ? 3 : 2;
        desc->comp_type = field(a, 1, 3);
        desc->shift = field(a, 4, 5);
        /* ByteDequant (VAT A bit 30): shift applies to U8/S8
         * components only when set. */
        if (desc->comp_type <= 1 && !field(a, 30, 1))
            desc->shift = 0;
        desc->direct_size = desc->components * component_bytes(desc->comp_type);
        break;
    case 1: /* normal: XYZ, or NBT (9 components) when bit 9 is set */
        desc->components = field(a, 9, 1) ? 9 : 3;
        desc->comp_type = field(a, 10, 3);
        /* Implicit normal dequant shift: S8 /2^6, S16 /2^14. */
        desc->shift = desc->comp_type == 1 ? 6
                      : desc->comp_type == 3 ? 14 : 0;
        /* NormalIndex3 (VAT A bit 31): NBT indexed normals carry
         * three indices (normal/binormal/tangent) in the stream. */
        desc->index_count =
            (field(a, 9, 1) && field(a, 31, 1) && desc->vcd_type > 1)
                ? 3 : 1;
        desc->direct_size = desc->components * component_bytes(desc->comp_type);
        break;
    case 2: case 3: { /* colors */
        unsigned shift = attr == 2 ? 13 : 17;
        desc->has_alpha = field(a, shift, 1);
        desc->comp_type = field(a, shift + 1, 3);
        desc->components = desc->has_alpha ? 4 : 3;
        desc->direct_size = color_bytes(desc->comp_type);
        break;
    }
    default: { /* texcoords: 9-bit format fields spread over VAT A/B/C */
        unsigned n = attr - 4;
        uint32_t format;
        switch (n) {
        case 0: format = field(a, 21, 9); break;
        case 1: format = field(b, 0, 9); break;
        case 2: format = field(b, 9, 9); break;
        case 3: format = field(b, 18, 9); break;
        case 4: format = field(b, 27, 4) | (field(c, 0, 5) << 4); break;
        case 5: format = field(c, 5, 9); break;
        case 6: format = field(c, 14, 9); break;
        default: format = field(c, 23, 9); break;
        }
        desc->components = field(format, 0, 1) ? 2 : 1;
        desc->comp_type = field(format, 1, 3);
        desc->shift = field(format, 4, 5);
        if (desc->comp_type <= 1 && !field(a, 30, 1))
            desc->shift = 0; /* ByteDequant, as position */
        desc->direct_size = desc->components * component_bytes(desc->comp_type);
        break;
    }
    }
}

static size_t stream_size(const attr_desc *desc) {
    if (!desc->vcd_type) return 0;
    return desc->vcd_type == 1
               ? desc->direct_size
               : (desc->vcd_type == 2 ? 1 : 2) *
                     (desc->index_count ? desc->index_count : 1);
}

/* Fetch one attribute element: inline for direct, guest array for indexed.
 * Returns NULL on failure. buf must hold at least 36 bytes. */
static const uint8_t *fetch_attr(const gx_fifo_state *state, unsigned attr,
                                 const attr_desc *desc, const uint8_t *p,
                                 uint8_t *buf) {
    if (desc->vcd_type == 1) return p;
    if (!state->guest_read) return NULL;
    unsigned count = desc->index_count ? desc->index_count : 1;
    size_t each = desc->direct_size / count;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *ip = p + i * (desc->vcd_type == 2 ? 1 : 2);
        unsigned index = desc->vcd_type == 2 ? ip[0]
                                             : (ip[0] << 8) | ip[1];
        uint32_t address = state->array_base[attr] +
                           index * state->array_stride[attr];
        if (state->guest_read(state->guest_user, address,
                              buf + i * each, each))
            return NULL;
    }
    return buf;
}

static int parse_vertex(const gx_fifo_state *state, unsigned vat_index,
                        const attr_desc descs[12], const uint8_t *p,
                        gx_vertex *vertex) {
    memset(vertex, 0, sizeof *vertex);
    vertex->rgba[3] = 255;
    vertex->position_matrix_index = state->current_matrix_index;
    vertex->tex0_matrix_index = state->current_tex_matrix_index[0];
    for (unsigned i = 0; i < 8; i++)
        vertex->tex_matrix_index[i] = state->current_tex_matrix_index[i];
    /* Matrix indices come first, one byte each: VCD_LO bit 0 is
     * the position/normal index, bits 1-8 the Tex0-Tex7 texture
     * matrix indices, surfaced per texcoord (m19). */
    for (unsigned i = 0; i < 9; i++) {
        if (state->vcd_lo & (1u << i)) {
            /* Matrix index byte: low 6 bits select the row. */
            if (i == 0) vertex->position_matrix_index = *p & 0x3fu;
            else {
                vertex->tex_matrix_index[i - 1] = *p & 0x3fu;
                if (i == 1) vertex->tex0_matrix_index = *p & 0x3fu;
            }
            p++;
        }
    }
    uint8_t buf[36];
    for (unsigned attr = 0; attr < 12; attr++) {
        const attr_desc *desc = &descs[attr];
        if (!desc->vcd_type) continue;
        if ((attr == 2 || attr == 3) && !desc->direct_size) return -1;
        if (attr != 2 && attr != 3 && desc->comp_type > 4) return -1;
        const uint8_t *element = fetch_attr(state, attr, desc, p, buf);
        if (!element) return -1;
        unsigned comp_size = component_bytes(desc->comp_type);
        switch (attr) {
        case 0:
            vertex->x = read_component(element, desc->comp_type, desc->shift);
            vertex->y = read_component(element + comp_size, desc->comp_type,
                                       desc->shift);
            vertex->z = desc->components == 3
                ? read_component(element + 2 * comp_size, desc->comp_type,
                                 desc->shift)
                : 0.0f;
            break;
        case 1:
            vertex->nx = read_component(element, desc->comp_type,
                                        desc->shift);
            vertex->ny = read_component(element + comp_size,
                                        desc->comp_type, desc->shift);
            vertex->nz = read_component(element + 2 * comp_size,
                                        desc->comp_type, desc->shift);
            vertex->has_normal = 1;
            break;
        case 2:
            read_color(element, desc->comp_type, desc->has_alpha, vertex->rgba);
            break;
        default: /* texcoords 0-7 (m19: tex1-7 surfaced, not dropped) */
            if (attr >= 4) {
                unsigned n = attr - 4;
                vertex->uvs[n][0] =
                    read_component(element, desc->comp_type, desc->shift);
                vertex->uvs[n][1] = desc->components == 2
                    ? read_component(element + comp_size, desc->comp_type,
                                     desc->shift)
                    : 0.0f;
                vertex->has_uv_mask |= (uint8_t)(1u << n);
                if (n == 0) {
                    vertex->u = vertex->uvs[0][0];
                    vertex->v = vertex->uvs[0][1];
                    vertex->has_uv = 1;
                }
            }
            break; /* color1 consumed, not surfaced */
        }
        p += stream_size(desc);
    }
    (void)vat_index;
    if (!isfinite(vertex->x) || !isfinite(vertex->y) ||
        !isfinite(vertex->z))
        return -2;
    for (unsigned n = 0; n < 8; n++)
        if ((vertex->has_uv_mask & (1u << n)) &&
            (!isfinite(vertex->uvs[n][0]) || !isfinite(vertex->uvs[n][1])))
            return -2;
    return 0;
}

/* MatrixIndexA/B word decode, shared by CP 0x30/0x40 and the
 * XF mirrors 0x1018/0x1019 (GX_XF_REG_MATRIXINDEX0/1): the SDK
 * and J3D write both copies, but a guest may write only one --
 * honoring only CP left tex0 at whatever a PN-only CP write
 * carried (0) when identity was set via XF. Last writer wins,
 * as with any register. A: PN bits 0-5, TEX0-TEX3 at shifts
 * 6/12/18/24. B: TEX4-TEX7 at shifts 0/6/12/18. */
static void apply_matrix_index(gx_fifo_state *state, int is_b,
                               uint32_t value) {
    if (!is_b) {
        state->current_matrix_index = (uint8_t)(value & 0x3fu);
        for (unsigned i = 0; i < 4; i++)
            state->current_tex_matrix_index[i] =
                (uint8_t)((value >> (6 + 6 * i)) & 0x3fu);
    } else {
        for (unsigned i = 0; i < 4; i++)
            state->current_tex_matrix_index[4 + i] =
                (uint8_t)((value >> (6 * i)) & 0x3fu);
    }
}

static gx_fifo_result result(gx_fifo_status status, size_t offset,
                             size_t vertices, size_t draws) {
    return (gx_fifo_result){status, offset, vertices, draws};
}

/* Count one skipped command (partial-chunk acceptance, see
 * gx_fifo.h): the caller advances past exactly `bytes` and
 * keeps decoding, so one bad command never discards its
 * neighbours. `unsupported` also feeds the legacy
 * unsupported-command counter (unknown opcodes, lines/points,
 * failed display lists); `unrendered` marks a primitive that
 * was consumed without producing triangles. */
static void drop_command(gx_fifo_state *state, unsigned op, size_t bytes,
                         int unsupported, int unrendered) {
    state->stat_dropped_commands++;
    state->stat_dropped_bytes += bytes;
    state->stat_last_dropped_opcode = op;
    if (unsupported) {
        state->stat_unsupported_commands++;
        state->stat_last_unsupported_opcode = op;
    }
    if (unrendered)
        state->stat_unrendered_primitives++;
}

/* Draw-record sink shared across display-list recursion: records
 * append in stream order into one caller array. A NULL records
 * disables recording (and its overflow check) entirely. */
typedef struct {
    gx_draw_record *records;
    size_t capacity;
    size_t count; /* records stored so far */
} gx_record_sink;

static float xf_word_float(uint32_t bits) {
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

/* Begin a record before its primitive is decoded: zero it and
 * snapshot the state in effect before the primitive. The slot is
 * only counted (sink->count++) once the primitive completes, so
 * a failed primitive leaves no record behind. */
static void begin_draw_record(gx_draw_record *record,
                              gx_fifo_state *state) {
    memset(record, 0, sizeof *record);
    capture_draw_snapshot(state, &record->state);
}

/* Fill the geometry/matrix fields after successful decoding.
 * Primitive decoding itself never mutates BP/XF state, so the XF
 * matrices read here are still the draw-time matrices matching
 * the snapshot taken in begin_draw_record. */
static void finish_draw_record(gx_draw_record *record,
                               const gx_fifo_state *state,
                               unsigned primitive, unsigned vat_index,
                               size_t source_vertices,
                               size_t vertex_start, size_t vertex_count,
                               const gx_vertex *parsed) {
    record->stream_index =
        state->stat_draws_by_primitive[0] +
        state->stat_draws_by_primitive[1] +
        state->stat_draws_by_primitive[2] +
        state->stat_draws_by_primitive[3];
    record->vertex_start = vertex_start;
    record->vertex_count = vertex_count;
    record->primitive = primitive == 0x80 ? 0 :
                        primitive == 0x90 ? 1 :
                        primitive == 0x98 ? 2 : 3;
    record->vat_index = vat_index;
    record->source_vertices = (unsigned)source_vertices;
    for (size_t i = 0; i < source_vertices; i++) {
        const gx_vertex *vertex = &parsed[i];
        /* Raw (pre-transform) position bbox for diagnostics:
         * distinguishes guest geometry scale/placement from a
         * PN-matrix/projection/viewport error downstream. */
        if (isfinite(vertex->x) && isfinite(vertex->y) &&
            isfinite(vertex->z)) {
            const float pos[3] = {vertex->x, vertex->y, vertex->z};
            if (!record->raw_pos_valid) {
                for (int c = 0; c < 3; c++)
                    record->raw_pos_min[c] =
                        record->raw_pos_max[c] = pos[c];
                record->raw_pos_valid = 1;
            } else {
                for (int c = 0; c < 3; c++) {
                    if (pos[c] < record->raw_pos_min[c])
                        record->raw_pos_min[c] = pos[c];
                    if (pos[c] > record->raw_pos_max[c])
                        record->raw_pos_max[c] = pos[c];
                }
            }
        }
        if (vertex->has_uv) {
            if (!record->has_uv) {
                record->uv_min[0] = record->uv_max[0] = vertex->u;
                record->uv_min[1] = record->uv_max[1] = vertex->v;
                record->has_uv = 1;
            } else {
                if (vertex->u < record->uv_min[0])
                    record->uv_min[0] = vertex->u;
                if (vertex->u > record->uv_max[0])
                    record->uv_max[0] = vertex->u;
                if (vertex->v < record->uv_min[1])
                    record->uv_min[1] = vertex->v;
                if (vertex->v > record->uv_max[1])
                    record->uv_max[1] = vertex->v;
            }
        }
        unsigned id = vertex->position_matrix_index;
        unsigned slot;
        for (slot = 0; slot < record->matrix_count; slot++)
            if (record->matrix_ids[slot] == id) break;
        if (slot == record->matrix_count) {
            if (record->matrix_count >= 10) {
                /* 11th distinct id: snapshot capacity, flag and
                 * store nothing (transform then rejects). */
                record->matrix_invalid = 1;
            } else {
                slot = record->matrix_count++;
                record->matrix_ids[slot] = (uint8_t)id;
                /* The 6-bit id is a row selector into position
                 * matrix memory (12 words at XF id*4), like the
                 * tex id below: SDK PN ids step by 3 below 30,
                 * but hardware reads any id whose words fit
                 * (id <= 61). Rejecting non-SDK ids dropped the
                 * whole chunk in transform_records. Normal rows
                 * exist only for id <= 29 (0x400..0x45F); beyond
                 * that the normal slot stays zero (lighting is
                 * not modelled from it yet). */
                if (id > 61) {
                    record->matrix_invalid = 1;
                    /* slot matrices stay zero */
                } else {
                    for (unsigned k = 0; k < 12; k++)
                        record->pos_matrix[slot][k] =
                            xf_word_float(state->xf[id * 4 + k]);
                    if (id <= 29)
                        for (unsigned k = 0; k < 9; k++)
                            record->normal_matrix[slot][k] =
                                xf_word_float(
                                    state->xf[0x400 + id * 3 + k]);
                }
            }
        }
        /* Texcoord-0 texture matrix, same distinct-id snapshot.
         * The index is a matrix-memory row selector (Dolphin
         * reads posMatrices[id*4] unchecked): GX_TEXMTX0..9 =
         * 30,33,...,57 and GX_IDENTITY = 60 are the SDK values,
         * but a guest that leaves the field at 0 (CP PN-only
         * write, identity carried only in XF 0x1018) selects
         * rows 0-2, not an error. Rejecting non-SDK ids here
         * dropped the whole chunk (vertices=0) and blanked the
         * frame. Only ids whose 12 words leave position matrix
         * memory (id > 61) are invalid; 60 stays synthesized
         * identity (the IPL/GXInit-loaded rows). */
        unsigned tex_id = vertex->tex0_matrix_index;
        for (slot = 0; slot < record->tex_matrix_count; slot++)
            if (record->tex_matrix_ids[slot] == tex_id) break;
        if (slot < record->tex_matrix_count) continue;
        if (record->tex_matrix_count >= 11) {
            record->tex_matrix_invalid = 1;
            continue;
        }
        slot = record->tex_matrix_count++;
        record->tex_matrix_ids[slot] = (uint8_t)tex_id;
        if (tex_id == 60) {
            record->tex_matrix[slot][0] = 1.0f;
            record->tex_matrix[slot][5] = 1.0f;
            record->tex_matrix[slot][10] = 1.0f;
        } else if (tex_id > 61) {
            record->tex_matrix_invalid = 1;
            /* slot matrix stays zero */
        } else {
            for (unsigned k = 0; k < 12; k++)
                record->tex_matrix[slot][k] =
                    xf_word_float(state->xf[tex_id * 4 + k]);
        }
    }
}

/* vertex_base is this (sub)stream's offset into the top-level
 * chunk's out array, for record vertex_start across display
 * lists; count/draws in the result stay relative to this level. */
static gx_fifo_result gx_fifo_process_internal(
        gx_fifo_state *state, const uint8_t *bytes, size_t length,
        gx_vertex *out, size_t capacity, gx_record_sink *sink,
        size_t vertex_base) {
    if (!state || (!bytes && length) || (!out && capacity))
        return result(GX_FIFO_BAD_ARGUMENT, 0, 0, 0);
    size_t count = 0, draws = 0, pos = 0;
    while (pos < length) {
        size_t start = pos;
        uint8_t op = bytes[pos++];
        if (op == 0x00 || op == 0x48) continue; /* NOP / invalidate cache */
        if (op == 0x08) { /* CP register load */
            if (length - pos < 5)
                return result(GX_FIFO_TRUNCATED, start, count, draws);
            uint8_t reg = bytes[pos++];
            uint32_t value = read_word(bytes + pos);
            pos += 4;
            if (reg == 0x30 || reg == 0x40)
                apply_matrix_index(state, reg == 0x40, value);
            else if (reg == 0x50) state->vcd_lo = value;
            else if (reg == 0x60) state->vcd_hi = value;
            else if ((reg & 0xf8) == 0x70) state->vat_a[reg & 7] = value;
            else if ((reg & 0xf8) == 0x80) state->vat_b[reg & 7] = value;
            else if ((reg & 0xf8) == 0x90) state->vat_c[reg & 7] = value;
            else if (reg >= 0xa0 && reg <= 0xaf)
                state->array_base[reg - 0xa0] = value;
            else if (reg >= 0xb0 && reg <= 0xbf)
                state->array_stride[reg - 0xb0] = value & 0xff;
            /* Other CP registers (status/control) are accepted as
             * hardware writes; they do not affect decoding yet. */
            continue;
        }
        if (op == 0x61) { /* BP register load */
            if (length - pos < 4)
                return result(GX_FIFO_TRUNCATED, start, count, draws);
            uint32_t value = read_word(bytes + pos);
            pos += 4;
            unsigned reg = value >> 24;
            uint32_t bp_value = value & 0xffffffu;
            if (reg == 0xfe) { /* BP write mask: one-shot, applies
                                * to the next BP write only. */
                state->bp_mask = bp_value;
                state->bp_mask_pending = 1;
                continue;
            }
            if (state->bp_mask_pending) {
                bp_value = (state->bp[reg] & ~state->bp_mask) |
                           (bp_value & state->bp_mask);
                state->bp_mask_pending = 0;
                state->bp_mask = 0xffffffu;
            }
            int bp_changed = state->bp[reg] != bp_value;
            state->bp[reg] = bp_value;
            { static const uint8_t diag_regs[8] =
                  {0x45,0x47,0x48,0x49,0x4a,0x4b,0x4d,0x52};
              for (int i=0;i<8;i++) if (reg==diag_regs[i]) {
                  state->bp_copy_write_count[i]++;
                  state->bp_copy_last_value[i]=bp_value; } }
            if (reg == 0x00) { /* gen-mode: TEV stages bits 10-13 */
                unsigned stages = ((bp_value >> 10) & 0xfu) + 1;
                if (stages > state->stat_tev_stage_max)
                    state->stat_tev_stage_max = stages;
            }
            if ((reg >= 0x88 && reg <= 0x8f) ||
                (reg >= 0xa8 && reg <= 0xaf))
                /* TX image0: format bits 20-23, any map. */
                state->stat_tex_format_mask |=
                    1u << ((bp_value >> 20) & 0xfu);
            /* Texture-affecting writes invalidate decoded-texture
             * caches keyed on bp_tex_generation. */
            if (bp_changed &&
                ((reg >= 0x80 && reg <= 0xbf) || reg == 0x64 ||
                 reg == 0x66))
                state->bp_tex_generation++;
            if (reg == 0x45 && (bp_value & 2u)) {
                state->pe_finish_seq++; /* BP draw-done */
                gx_pe_event_push(state, 0, 0);
            }
            else if (reg == 0x47)
                state->pe_token = (uint16_t)bp_value;
            else if (reg == 0x48) {
                state->pe_token = (uint16_t)bp_value;
                state->pe_token_seq++; /* token interrupt */
                gx_pe_event_push(state, 1, state->pe_token);
            }
            if (reg >= 0xe0 && reg <= 0xe7) {
                /* TEV reg / konst colors share these registers;
                 * bit 23 selects konst (see gx_fifo_state). */
                if (bp_value & 0x800000u) {
                    state->tev_konst_raw[reg - 0xe0] = bp_value;
                    state->tev_konst_written |= 1u << (reg - 0xe0);
                } else {
                    state->tev_reg_raw[reg - 0xe0] = bp_value;
                    state->tev_reg_written |= 1u << (reg - 0xe0);
                }
            }
            if (reg == 0x52 && (bp_value & 0x4000u)) {
                /* Bit14 = execute/copy-to-XFB, bit11 = clear
                 * enable, bits0-1 copy mode (YAGCD 8.2.4.1
                 * canonical GX_LOAD_BP_REG(0x52004803); WiiBrew
                 * bit11 clear). Earlier bits14+15 / bit10 decode
                 * dropped every real-title copy (861 writes of
                 * 0x4803, zero copies). */
                /* EFB copy trigger: counted and snapshotted; the
                 * host renderer performs the YUV422 guest-RAM
                 * write + bit11 clear from the snapshot (see
                 * gx_efb_copy_snapshot). The copy may overwrite
                 * texture RAM on hardware, so caches invalidate. */
                state->efb_copy_count++;
                state->efb_copy_last_control = bp_value;
                state->bp_tex_generation++;
                gx_efb_copy_snapshot *snap = &state->efb_last_copy;
                memset(snap, 0, sizeof *snap);
                snap->sequence = state->efb_copy_count;
                snap->draws_before =
                    state->stat_draws_by_primitive[0] +
                    state->stat_draws_by_primitive[1] +
                    state->stat_draws_by_primitive[2] +
                    state->stat_draws_by_primitive[3];
                snap->control = bp_value;
                snap->src_x = state->bp[0x49] & 0x3ffu;
                snap->src_y = (state->bp[0x49] >> 10) & 0x3ffu;
                snap->width = (state->bp[0x4a] & 0x3ffu) + 1;
                snap->height = ((state->bp[0x4a] >> 10) & 0x3ffu) + 1;
                snap->dest_address = state->bp[0x4b] << 5;
                snap->dest_stride = state->bp[0x4d] & 0x3ffu;
                snap->dest_stride_bytes = snap->dest_stride << 5;
                snap->clear_ar = state->bp[0x4f];
                snap->clear_gb = state->bp[0x50];
                snap->clear_z = state->bp[0x51];
                snap->xfb_presentation = snap->dest_address != 0;
                snap->clear_enable = (bp_value >> 11) & 1u;
                snap->copy_mode = bp_value & 3u;
                snap->target_format = (bp_value >> 4) & 0xfu;
                if (snap->xfb_presentation)
                    state->xfb_present_pending = 1;
                /* m37 ordered copy ring for the session. */
                state->efb_copy_ring[state->efb_copy_ring_head %
                                     GX_EFB_COPY_RING] = *snap;
                state->efb_copy_ring_head++;
                state->efb_copy_ring_total++;
            } else if (reg == 0x65) {
                state->bp_tex_generation++;
                /* TLUT load execute: dest TMEM offset (512-byte
                 * units) in bits 0-9, transfer size in 32-byte
                 * units in bits 10-20, source from BP 0x64 << 5. */
                uint32_t dest = bp_value & 0x3ffu;
                uint32_t byte_count = ((bp_value >> 10) & 0x7ffu) << 5;
                gx_tlut_load *slot = NULL;
                for (unsigned i = 0; i < GX_TLUT_LOAD_SLOTS; i++) {
                    if (state->tlut_loads[i].valid &&
                        state->tlut_loads[i].dest == dest) {
                        slot = &state->tlut_loads[i];
                        break;
                    }
                    if (!state->tlut_loads[i].valid && !slot)
                        slot = &state->tlut_loads[i];
                }
                if (!slot) {
                    slot = &state->tlut_loads[state->tlut_load_next %
                                              GX_TLUT_LOAD_SLOTS];
                    state->tlut_load_next++;
                }
                slot->dest = dest;
                slot->guest_address = state->bp[0x64] << 5;
                slot->byte_count = byte_count;
                slot->valid = byte_count != 0;
                slot->snapshot_bytes = 0;
                if (slot->valid && state->guest_read) {
                    uint32_t snap = byte_count < GX_TLUT_SNAPSHOT_BYTES
                        ? byte_count : GX_TLUT_SNAPSHOT_BYTES;
                    if (state->guest_read(state->guest_user,
                                          slot->guest_address,
                                          slot->palette, snap) == 0)
                        slot->snapshot_bytes = snap;
                }
            }
            continue;
        }
        if (op == 0x10) { /* XF register load */
            if (length - pos < 4)
                return result(GX_FIFO_TRUNCATED, start, count, draws);
            uint32_t header = read_word(bytes + pos);
            pos += 4;
            size_t words = (header >> 16) + 1;
            unsigned address = header & 0xffff;
            if (words > (length - pos) / 4)
                return result(GX_FIFO_TRUNCATED, start, count, draws);
            /* XF loads past the modelled register file (matrix
             * uploads straddling the end, reserved ranges) store
             * the in-range prefix and skip the rest, consuming
             * the whole command: erroring here would make the
             * session drop the entire init chunk. */
            for (size_t i = 0; i < words; i++) {
                if (address + i < sizeof state->xf / sizeof state->xf[0])
                    state->xf[address + i] =
                        read_word(bytes + pos + 4 * i);
                if (address + i == 0x1018 || address + i == 0x1019)
                    apply_matrix_index(state, address + i == 0x1019,
                                       read_word(bytes + pos + 4 * i));
            }
            pos += 4 * words;
            continue;
        }
        if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) {
            /* Indexed XF load (LOAD_INDX_A-D): position / normal /
             * post / light matrices copied from a guest array into
             * XF memory. Operand word: index bits 16-31, word
             * count-1 bits 12-15, XF destination address bits
             * 0-11. The source array is CP array 0xC-0xF (base
             * regs 0xAC-0xAF, stride regs 0xBC-0xBF) selected by
             * the opcode; element address is base + index*stride
             * and count consecutive big-endian words follow.
             * Missing this command made the whole chunk report
             * UNSUPPORTED_COMMAND and be dropped by the session,
             * so matrices loaded this way (the SDK/J3D
             * GX_LoadPosMtxIndx path) never reached XF and the
             * draws using them transformed outside the clip
             * volume. A failed guest read leaves XF untouched
             * for this load and is counted, not fatal: hardware
             * would read whatever is in RAM. */
            if (length - pos < 4)
                return result(GX_FIFO_TRUNCATED, start, count, draws);
            uint32_t operand = read_word(bytes + pos);
            pos += 4;
            unsigned which = (op - 0x20) / 8;
            unsigned index = operand >> 16;
            unsigned words = ((operand >> 12) & 0xfu) + 1;
            unsigned address = operand & 0xfffu;
            unsigned array = 0xc + which;
            uint32_t source = state->array_base[array] +
                              index * state->array_stride[array];
            uint8_t raw[16 * 4];
            if (state->guest_read &&
                state->guest_read(state->guest_user, source, raw,
                                  words * 4) == 0) {
                for (unsigned i = 0; i < words; i++) {
                    if (address + i <
                        sizeof state->xf / sizeof state->xf[0])
                        state->xf[address + i] =
                            read_word(raw + 4 * i);
                    if (address + i == 0x1018 ||
                        address + i == 0x1019)
                        apply_matrix_index(
                            state, address + i == 0x1019,
                            read_word(raw + 4 * i));
                }
                state->stat_indexed_xf_loads[which]++;
            } else {
                state->stat_indexed_xf_failures++;
            }
            continue;
        }
        if (op == 0x40) { /* Display list call */
            if (length - pos < 8)
                return result(GX_FIFO_TRUNCATED, start, count, draws);
            uint32_t address = read_word(bytes + pos);
            uint32_t size = read_word(bytes + pos + 4);
            pos += 8;
            if (!state->guest_read || state->display_list_depth >= 8 ||
                size > 1024 * 1024) {
                /* Drop only the 9-byte call; outer neighbours
                 * before and after it still decode. */
                drop_command(state, op, 9, 1, 0);
                continue;
            }
            uint8_t *list = malloc(size ? size : 1);
            if (!list) {
                drop_command(state, op, 9, 1, 0);
                continue;
            }
            if (state->guest_read(state->guest_user, address, list, size)) {
                free(list);
                drop_command(state, op, 9, 1, 0);
                continue;
            }
            state->display_list_depth++;
            /* Records append into the shared sink; the inner
             * vertex_base offsets their vertex_start past the
             * vertices this level already expanded. */
            gx_fifo_result inner = gx_fifo_process_internal(
                state, list, size, out ? out + count : NULL,
                capacity - count, sink, vertex_base + count);
            state->display_list_depth--;
            free(list);
            count += inner.vertices;
            draws += inner.draws;
            if (inner.status != GX_FIFO_OK) {
                /* Inner truncation is permanent (the list size
                 * is fixed) and inner no-space cannot be
                 * resumed mid-list without re-executing the
                 * inner draws already accepted, so the list
                 * remainder is dropped (counted) and the outer
                 * stream continues. The unexecuted inner byte
                 * count is charged to dropped_bytes. */
                size_t inner_left = inner.offset < size
                                        ? size - inner.offset : 0;
                drop_command(state, op, 9 + inner_left, 1, 0);
            }
            continue;
        }

        unsigned primitive = op & 0xf8;
        if (primitive != 0x80 && primitive != 0x90 && primitive != 0x98 &&
            primitive != 0xa0 && primitive != 0xa8 &&
            primitive != 0xb0 && primitive != 0xb8) {
            /* Unknown opcode: drop exactly one byte and resync
             * on the next, counted. Dropping the whole pending
             * buffer here lost every valid command after one
             * stray/misaligned byte. */
            state->stat_unknown_opcodes++;
            drop_command(state, op, 1, 1, 0);
            continue;
        }
        if (length - pos < 2)
            return result(GX_FIFO_TRUNCATED, start, count, draws);
        size_t n = ((size_t)bytes[pos] << 8) | bytes[pos + 1];
        pos += 2;
        /* Lines/line-strips/points are valid GX commands this
         * renderer does not draw; invalid counts (triangles
         * n%3, quads n%4, strip/fan n<3) likewise cannot
         * expand. Both consume exactly 3+n*stride bytes as
         * counted-unrendered (below), never the whole chunk. */
        int unrendered = primitive >= 0xa8;
        size_t expanded = 0;
        if (primitive == 0x90) {
            if (n % 3) unrendered = 1;
            expanded = n;
        } else if (primitive == 0x80) {
            if (n % 4) unrendered = 1;
            expanded = n / 4 * 6;
        } else if (primitive == 0x98 || primitive == 0xa0) {
            if (n < 3) unrendered = 1;
            expanded = n >= 2 ? (n - 2) * 3 : 0;
        }

        unsigned vat_index = op & 7;
        attr_desc descs[12];
        size_t stride = 0;
        for (unsigned i = 0; i < 9; i++)
            if (state->vcd_lo & (1u << i)) stride++;
        for (unsigned attr = 0; attr < 12; attr++) {
            describe_attr(state, vat_index, attr, &descs[attr]);
            stride += stream_size(&descs[attr]);
        }
        if (!descs[0].vcd_type || !stride)
            unrendered = 1; /* bad layout: length still known */
        if (stride && n > (length - pos) / stride)
            return result(GX_FIFO_TRUNCATED, start, count, draws);
        if (unrendered) {
            drop_command(state, op, 3 + n * stride,
                         primitive >= 0xa8, 1);
            pos += n * stride;
            continue;
        }
        if (expanded > capacity - count)
            return result(GX_FIFO_NO_SPACE, start, count, draws);
        /* Record overflow is checked before decoding/expanding
         * this primitive, so an overflowing draw leaves the
         * vertex output and the record array untouched. */
        gx_draw_record *record = NULL;
        if (sink->records) {
            if (sink->count >= sink->capacity)
                return result(GX_FIFO_NO_SPACE, start, count, draws);
            record = &sink->records[sink->count];
            begin_draw_record(record, state);
        }

        gx_vertex *parsed = calloc(n ? n : 1, sizeof *parsed);
        if (!parsed) return result(GX_FIFO_NO_SPACE, start, count, draws);
        int parse_status = 0;
        for (size_t i = 0; i < n; i++) {
            parse_status = parse_vertex(state, vat_index, descs,
                                        bytes + pos + i * stride, &parsed[i]);
            if (parse_status) break;
        }
        if (parse_status) {
            /* Bad vertex (non-finite, unreadable indexed
             * element, invalid attribute type): skip this
             * primitive's 3+n*stride bytes, counted, and keep
             * decoding its neighbours. The record slot (if
             * any) was never counted and is reused. */
            free(parsed);
            drop_command(state, op, 3 + n * stride, 0, 1);
            pos += n * stride;
            continue;
        }
        gx_vertex *dst = out + count;
        if (primitive == 0x90) {
            memcpy(dst, parsed, n * sizeof *dst);
        } else if (primitive == 0x80) {
            size_t o = 0;
            for (size_t i = 0; i < n; i += 4) {
                dst[o++] = parsed[i];
                dst[o++] = parsed[i + 1];
                dst[o++] = parsed[i + 2];
                dst[o++] = parsed[i];
                dst[o++] = parsed[i + 2];
                dst[o++] = parsed[i + 3];
            }
        } else if (primitive == 0x98) { /* strip, alternating winding */
            size_t o = 0;
            for (size_t i = 2; i < n; i++) {
                if (i % 2 == 0) {
                    dst[o++] = parsed[i - 2];
                    dst[o++] = parsed[i - 1];
                    dst[o++] = parsed[i];
                } else {
                    dst[o++] = parsed[i - 1];
                    dst[o++] = parsed[i - 2];
                    dst[o++] = parsed[i];
                }
            }
        } else { /* fan */
            size_t o = 0;
            for (size_t i = 2; i < n; i++) {
                dst[o++] = parsed[0];
                dst[o++] = parsed[i - 1];
                dst[o++] = parsed[i];
            }
        }
        if (record) {
            finish_draw_record(record, state, primitive, vat_index, n,
                               vertex_base + count, expanded, parsed);
            sink->count++;
        }
        free(parsed);
        pos += n * stride;
        count += expanded;
        draws++;
        state->stat_draws_by_primitive[primitive == 0x80 ? 0 :
                                       primitive == 0x90 ? 1 :
                                       primitive == 0x98 ? 2 : 3]++;
        state->stat_vertices_expanded += expanded;
    }
    return result(GX_FIFO_OK, pos, count, draws);
}

gx_fifo_result gx_fifo_process_draws(gx_fifo_state *state,
                                     const uint8_t *bytes, size_t length,
                                     gx_vertex *out, size_t capacity,
                                     gx_draw_record *records,
                                     size_t record_capacity,
                                     size_t *record_count_out) {
    if (record_count_out) *record_count_out = 0;
    gx_record_sink sink = {records, record_capacity, 0};
    gx_fifo_result result = gx_fifo_process_internal(
        state, bytes, length, out, capacity, &sink, 0);
    if (record_count_out) *record_count_out = sink.count;
    return result;
}

gx_fifo_result gx_fifo_process(gx_fifo_state *state, const uint8_t *bytes,
                               size_t length, gx_vertex *out,
                               size_t capacity) {
    /* No recording: records NULL disables records and their
     * overflow check (gx_fifo.h). */
    return gx_fifo_process_draws(state, bytes, length, out, capacity,
                                 NULL, 0, NULL);
}

gx_fifo_result gx_read_triangles(const uint8_t *bytes, size_t length,
                                 gx_vertex *out, size_t capacity) {
    gx_fifo_state state;
    gx_fifo_state_init(&state);
    return gx_fifo_process(&state, bytes, length, out, capacity);
}
