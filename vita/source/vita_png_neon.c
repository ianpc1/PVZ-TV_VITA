/* vita/source/vita_png_neon.c -- Fast ARM NEON PNG decoder over VitaSDK libpng16.
 * Compiled with -mfloat-abi=hard (like hardfp_bridge.c) so calls into VitaSDK's
 * libpng16.a match the hardfp ABI; public API uses only integer/pointer args. */
#include <png.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const uint8_t *data;
  size_t len;
  size_t pos;
} MemPng;

static void mem_png_read(png_structp png, png_bytep out, png_size_t count) {
  MemPng *m = (MemPng *)png_get_io_ptr(png);
  if (!m || m->pos + count > m->len) {
    png_error(png, "EOF");
    return;
  }
  memcpy(out, m->data + m->pos, count);
  m->pos += count;
}

/* Decode PNG bytes into a PopCap 0xAARRGGBB (BGRA) buffer allocated via alloc_fn(w*h*4 + 16).
 * Returns 0 on success, -1 on failure. */
int vita_png_decode_bgra(const uint8_t *buf, size_t len, void *(*alloc_fn)(size_t),
                         void (*free_fn)(void *), uint32_t **out_bits, int *out_w, int *out_h) {
  if (!buf || len < 24 || !alloc_fn || !out_bits || !out_w || !out_h)
    return -1;
  if (png_sig_cmp(buf, 0, 8) != 0)
    return -1;

  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
  if (!png)
    return -1;
  png_infop info = png_create_info_struct(png);
  if (!info) {
    png_destroy_read_struct(&png, NULL, NULL);
    return -1;
  }

  uint32_t *bits = NULL;
  png_bytep *rows = NULL;
  if (setjmp(png_jmpbuf(png))) {
    free(rows);
    if (bits && free_fn)
      free_fn(bits);
    png_destroy_read_struct(&png, &info, NULL);
    return -1;
  }

  MemPng src = { buf, len, 0 };
  png_set_read_fn(png, &src, mem_png_read);
  png_read_info(png, info);

  png_uint_32 w = 0, h = 0;
  int bit_depth = 0, color_type = 0;
  png_get_IHDR(png, info, &w, &h, &bit_depth, &color_type, NULL, NULL, NULL);
  if (w == 0 || h == 0 || w > 4096 || h > 4096) {
    png_destroy_read_struct(&png, &info, NULL);
    return -1;
  }

  /* Match libGameMain.so ImageLib::GetPNGImage (0x40353e..0x40364a) exact BGRA output */
  if (bit_depth == 16)
    png_set_strip_16(png);
  if (color_type == PNG_COLOR_TYPE_PALETTE)
    png_set_palette_to_rgb(png);
  if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
    png_set_expand_gray_1_2_4_to_8(png);
  if (png_get_valid(png, info, PNG_INFO_tRNS))
    png_set_tRNS_to_alpha(png);
  if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
    png_set_gray_to_rgb(png);
  if (!(color_type & PNG_COLOR_MASK_ALPHA) && !png_get_valid(png, info, PNG_INFO_tRNS))
    png_set_filler(png, 0xff, PNG_FILLER_AFTER);
  png_set_bgr(png);
  png_read_update_info(png, info);

  size_t nbytes = (size_t)w * (size_t)h * 4u;
  bits = (uint32_t *)alloc_fn(nbytes + 16u);
  rows = (png_bytep *)malloc((size_t)h * sizeof(png_bytep));
  if (!bits || !rows) {
    free(rows);
    if (bits && free_fn)
      free_fn(bits);
    png_destroy_read_struct(&png, &info, NULL);
    return -1;
  }
  memset((uint8_t *)bits + nbytes, 0, 16u);
  for (png_uint_32 y = 0; y < h; y++)
    rows[y] = (png_bytep)((uint8_t *)bits + (size_t)y * (size_t)w * 4u);

  png_read_image(png, rows);
  png_read_end(png, NULL);
  free(rows);
  png_destroy_read_struct(&png, &info, NULL);

  *out_bits = bits;
  *out_w = (int)w;
  *out_h = (int)h;
  return 0;
}
