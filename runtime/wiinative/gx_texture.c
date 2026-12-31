#include "gx_texture.h"

#include <string.h>

/* GX textures are stored in fixed tiles, row by row inside each tile,
 * tiles left-to-right then top-to-bottom. Tile geometry per format:
 *   I4, C4, CMPR : 8x8, 32 bytes     I8, IA4, C8 : 8x4, 32 bytes
 *   IA8, RGB565, RGB5A3, C14X2 : 4x4, 32 bytes
 *   RGBA8 : 4x4, 64 bytes (alpha/red plane, then green/blue plane)
 */

static uint8_t expand3(unsigned x) { return (uint8_t)((x << 5) | (x << 2) | (x >> 1)); }
static uint8_t expand4(unsigned x) { return (uint8_t)((x << 4) | x); }
static uint8_t expand5(unsigned x) { return (uint8_t)((x << 3) | (x >> 2)); }
static uint8_t expand6(unsigned x) { return (uint8_t)((x << 2) | (x >> 4)); }

static int tile_geometry(enum gx_format format, unsigned *tile_w,
                         unsigned *tile_h, size_t *tile_bytes) {
    switch (format) {
    case GX_I4: case GX_C4: case GX_CMPR:
        *tile_w = 8; *tile_h = 8; *tile_bytes = 32; return 0;
    case GX_I8: case GX_IA4: case GX_C8:
        *tile_w = 8; *tile_h = 4; *tile_bytes = 32; return 0;
    case GX_IA8: case GX_RGB565: case GX_RGB5A3: case GX_C14X2:
        *tile_w = 4; *tile_h = 4; *tile_bytes = 32; return 0;
    case GX_RGBA8:
        *tile_w = 4; *tile_h = 4; *tile_bytes = 64; return 0;
    default:
        return -1;
    }
}

size_t gx_texture_size(enum gx_format format, unsigned width, unsigned height) {
    unsigned tile_w, tile_h;
    size_t tile_bytes;
    if (!width || !height || width > 1024 || height > 1024) return 0;
    if (tile_geometry(format, &tile_w, &tile_h, &tile_bytes)) return 0;
    size_t columns = (width + tile_w - 1) / tile_w;
    size_t rows = (height + tile_h - 1) / tile_h;
    return columns * rows * tile_bytes;
}

static void decode_rgb565(unsigned v, uint8_t *p) {
    p[0] = expand5((v >> 11) & 31);
    p[1] = expand6((v >> 5) & 63);
    p[2] = expand5(v & 31);
    p[3] = 255;
}

static void decode_rgb5a3(unsigned v, uint8_t *p) {
    if (v & 0x8000) {
        p[0] = expand5((v >> 10) & 31);
        p[1] = expand5((v >> 5) & 31);
        p[2] = expand5(v & 31);
        p[3] = 255;
    } else {
        p[0] = expand4((v >> 8) & 15);
        p[1] = expand4((v >> 4) & 15);
        p[2] = expand4(v & 15);
        p[3] = expand3((v >> 12) & 7);
    }
}

static void decode_tlut_entry(enum gx_tlut_format format, unsigned v, uint8_t *p) {
    switch (format) {
    case GX_TLUT_IA8: /* memory order: intensity byte, then alpha byte */
        p[0] = p[1] = p[2] = (uint8_t)(v >> 8);
        p[3] = (uint8_t)(v & 0xff);
        break;
    case GX_TLUT_RGB565:
        decode_rgb565(v, p);
        break;
    case GX_TLUT_RGB5A3:
        decode_rgb5a3(v, p);
        break;
    }
}

/* One CMPR 8x8 tile: four 4x4 DXT1-like sub-blocks (TL, TR, BL, BR),
 * each with two big-endian RGB565 endpoints and 2-bit indices. When
 * c0 <= c1 the fourth colour is the average with alpha 0 (GX differs
 * from DXT1's transparent black here). */
static void decode_cmpr_tile(const uint8_t *tile, unsigned width, unsigned height,
                             size_t origin_x, size_t origin_y, uint8_t *output) {
    for (unsigned sub = 0; sub < 4; sub++) {
        const uint8_t *block = tile + sub * 8;
        unsigned c0 = ((unsigned)block[0] << 8) | block[1];
        unsigned c1 = ((unsigned)block[2] << 8) | block[3];
        uint8_t colors[4][4];
        decode_rgb565(c0, colors[0]);
        decode_rgb565(c1, colors[1]);
        if (c0 > c1) {
            for (unsigned ch = 0; ch < 3; ch++) {
                /* GX blends in eighths, not DXT1 thirds. */
                colors[2][ch] = (uint8_t)((5 * colors[0][ch] + 3 * colors[1][ch]) >> 3);
                colors[3][ch] = (uint8_t)((3 * colors[0][ch] + 5 * colors[1][ch]) >> 3);
            }
            colors[2][3] = colors[3][3] = 255;
        } else {
            for (unsigned ch = 0; ch < 3; ch++)
                colors[2][ch] = colors[3][ch] =
                    (uint8_t)((colors[0][ch] + colors[1][ch]) / 2);
            colors[2][3] = 255;
            colors[3][3] = 0;
        }
        unsigned sub_x = (sub & 1) * 4, sub_y = (sub >> 1) * 4;
        for (unsigned y = 0; y < 4; y++) {
            uint8_t indices = block[4 + y];
            for (unsigned x = 0; x < 4; x++) {
                size_t px = origin_x + sub_x + x;
                size_t py = origin_y + sub_y + y;
                if (px >= width || py >= height) continue;
                unsigned index = (indices >> (6 - 2 * x)) & 3;
                memcpy(output + (py * width + px) * 4, colors[index], 4);
            }
        }
    }
}

static int decode(enum gx_format format, unsigned width, unsigned height,
                  const uint8_t *source, size_t source_size,
                  enum gx_tlut_format tlut_format, const uint8_t *palette,
                  size_t palette_entries, uint8_t *output, size_t output_size) {
    unsigned tile_w, tile_h;
    size_t tile_bytes;
    if (!source || !output || tile_geometry(format, &tile_w, &tile_h, &tile_bytes))
        return -1;
    size_t needed = gx_texture_size(format, width, height);
    if (!needed || source_size < needed ||
        output_size < (size_t)width * height * 4)
        return -1;
    int paletted = format == GX_C4 || format == GX_C8 || format == GX_C14X2;
    if (paletted && (!palette || !palette_entries ||
                     (tlut_format != GX_TLUT_IA8 &&
                      tlut_format != GX_TLUT_RGB565 &&
                      tlut_format != GX_TLUT_RGB5A3)))
        return -1;

    size_t columns = (width + tile_w - 1) / tile_w;
    size_t rows = (height + tile_h - 1) / tile_h;
    for (size_t ty = 0; ty < rows; ty++) {
        for (size_t tx = 0; tx < columns; tx++) {
            const uint8_t *tile = source + (ty * columns + tx) * tile_bytes;
            if (format == GX_CMPR) {
                decode_cmpr_tile(tile, width, height, tx * 8, ty * 8, output);
                continue;
            }
            for (unsigned y = 0; y < tile_h; y++) {
                for (unsigned x = 0; x < tile_w; x++) {
                    size_t px = tx * tile_w + x, py = ty * tile_h + y;
                    if (px >= width || py >= height) continue;
                    uint8_t *p = output + (py * width + px) * 4;
                    unsigned i = y * tile_w + x; /* texel index in tile */
                    switch (format) {
                    case GX_I4: {
                        unsigned v = (tile[i / 2] >> (i % 2 ? 0 : 4)) & 15;
                        /* Intensity feeds alpha as well as RGB. */
                        p[0] = p[1] = p[2] = p[3] = expand4(v);
                        break;
                    }
                    case GX_I8:
                        p[0] = p[1] = p[2] = p[3] = tile[i];
                        break;
                    case GX_IA4:
                        p[0] = p[1] = p[2] = expand4(tile[i] & 15);
                        p[3] = expand4(tile[i] >> 4);
                        break;
                    case GX_IA8: /* intensity byte first, then alpha */
                        p[0] = p[1] = p[2] = tile[2 * i];
                        p[3] = tile[2 * i + 1];
                        break;
                    case GX_RGB565:
                        decode_rgb565(((unsigned)tile[2 * i] << 8) | tile[2 * i + 1], p);
                        break;
                    case GX_RGB5A3:
                        decode_rgb5a3(((unsigned)tile[2 * i] << 8) | tile[2 * i + 1], p);
                        break;
                    case GX_RGBA8:
                        p[0] = tile[2 * i + 1];
                        p[1] = tile[32 + 2 * i];
                        p[2] = tile[32 + 2 * i + 1];
                        p[3] = tile[2 * i];
                        break;
                    case GX_C4: case GX_C8: case GX_C14X2: {
                        unsigned index;
                        if (format == GX_C4)
                            index = (tile[i / 2] >> (i % 2 ? 0 : 4)) & 15;
                        else if (format == GX_C8)
                            index = tile[i];
                        else
                            index = (((unsigned)tile[2 * i] << 8) | tile[2 * i + 1]) & 0x3fff;
                        if (index >= palette_entries) return -1;
                        unsigned entry = ((unsigned)palette[2 * index] << 8) |
                                         palette[2 * index + 1];
                        decode_tlut_entry(tlut_format, entry, p);
                        break;
                    }
                    default:
                        return -1;
                    }
                }
            }
        }
    }
    return 0;
}

int gx_decode_rgba8(enum gx_format format, unsigned width, unsigned height,
                    const uint8_t *source, size_t source_size,
                    uint8_t *output, size_t output_size) {
    if (format == GX_C4 || format == GX_C8 || format == GX_C14X2) return -1;
    return decode(format, width, height, source, source_size, GX_TLUT_IA8,
                  NULL, 0, output, output_size);
}

int gx_decode_rgba8_tlut(enum gx_format format, unsigned width, unsigned height,
                         const uint8_t *source, size_t source_size,
                         enum gx_tlut_format tlut_format,
                         const uint8_t *palette, size_t palette_entries,
                         uint8_t *output, size_t output_size) {
    return decode(format, width, height, source, source_size, tlut_format,
                  palette, palette_entries, output, output_size);
}
