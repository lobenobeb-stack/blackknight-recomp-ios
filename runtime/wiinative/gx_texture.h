#ifndef WIINATIVE_GX_TEXTURE_H
#define WIINATIVE_GX_TEXTURE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" { /* milestone 6: C++ linkage guard, WiiNative original was C-only */
#endif

/* GX texture format ids, as stored in BP texture registers. */
enum gx_format {
    GX_I4 = 0,
    GX_I8 = 1,
    GX_IA4 = 2,
    GX_IA8 = 3,
    GX_RGB565 = 4,
    GX_RGB5A3 = 5,
    GX_RGBA8 = 6,
    GX_C4 = 8,
    GX_C8 = 9,
    GX_C14X2 = 10,
    GX_CMPR = 14
};

/* Palette (TLUT) entry formats for GX_C4 / GX_C8 / GX_C14X2. */
enum gx_tlut_format {
    GX_TLUT_IA8 = 0,
    GX_TLUT_RGB565 = 1,
    GX_TLUT_RGB5A3 = 2
};

/* Bytes needed for one tiled mip level, or 0 for an invalid format/size.
 * Dimensions are limited to 1024, matching the decoder. */
size_t gx_texture_size(enum gx_format format, unsigned width, unsigned height);

/* One tiled mip level to row-major RGBA8. Returns 0 on success; -1 on
 * invalid input. Source and destination must not overlap. Paletted
 * formats need gx_decode_rgba8_tlut; calling this with one returns -1. */
int gx_decode_rgba8(enum gx_format format, unsigned width, unsigned height,
                    const uint8_t *source, size_t source_size,
                    uint8_t *output, size_t output_size);

/* Paletted variant. palette holds big-endian 16-bit entries in the given
 * TLUT format; palette_entries is its entry count (16 / 256 / 16384 for
 * C4 / C8 / C14X2). An index outside the palette is an error. */
int gx_decode_rgba8_tlut(enum gx_format format, unsigned width, unsigned height,
                         const uint8_t *source, size_t source_size,
                         enum gx_tlut_format tlut_format,
                         const uint8_t *palette, size_t palette_entries,
                         uint8_t *output, size_t output_size);
#ifdef __cplusplus
}
#endif
#endif
