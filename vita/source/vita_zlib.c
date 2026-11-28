/* vita/source/vita_zlib.c -- Android libz shims backed directly by VitaSDK's real libz.a */
#include <stdint.h>
#include <stdlib.h>
#include <zlib.h>
#include <miniz/miniz.h>

#include "bionic.h"

int b_inflateInit_(z_streamp s, const char *ver, int sz) {
  return inflateInit_(s, ver, sz);
}
int b_inflateInit2_(z_streamp s, int wbits, const char *ver, int sz) {
  return inflateInit2_(s, wbits, ver, sz);
}
int b_inflate(z_streamp s, int flush) {
  return inflate(s, flush);
}
int b_inflateEnd(z_streamp s) {
  return inflateEnd(s);
}
int b_inflateReset(z_streamp s) {
  return inflateReset(s);
}
int b_deflateInit_(z_streamp s, int level, const char *ver, int sz) {
  return deflateInit_(s, level, ver, sz);
}
int b_deflateInit2_(z_streamp s, int level, int method, int wbits, int memLevel,
                    int strategy, const char *ver, int sz) {
  return deflateInit2_(s, level, method, wbits, memLevel, strategy, ver, sz);
}
int b_deflate(z_streamp s, int flush) {
  return deflate(s, flush);
}
int b_deflateEnd(z_streamp s) {
  return deflateEnd(s);
}
int b_deflateReset(z_streamp s) {
  return deflateReset(s);
}
int b_compress(Bytef *dst, uLongf *dstLen, const Bytef *src, uLong srcLen) {
  return compress(dst, dstLen, src, srcLen);
}
int b_compress2(Bytef *dst, uLongf *dstLen, const Bytef *src, uLong srcLen, int level) {
  return compress2(dst, dstLen, src, srcLen, level);
}
int b_uncompress(Bytef *dst, uLongf *dstLen, const Bytef *src, uLong srcLen) {
  return uncompress(dst, dstLen, src, srcLen);
}
uLong b_crc32(uLong crc, const Bytef *buf, uInt len) {
  return crc32(crc, buf, len);
}
uLong b_adler32(uLong adler, const Bytef *buf, uInt len) {
  return adler32(adler, buf, len);
}
const z_crc_t *b_get_crc_table(void) {
  return get_crc_table();
}
const char *b_zlibVersion(void) {
  return zlibVersion();
}
const char *b_zError(int err) {
  return zError(err);
}
unsigned long mz_crc32(unsigned long crc, const unsigned char *ptr, size_t buf_len) {
  return crc32(crc, ptr, (uInt)buf_len);
}
void *mz_zip_reader_extract_file_to_heap(mz_zip_archive *z, const char *name,
                                         size_t *out_size, mz_uint flags) {
  int idx = mz_zip_reader_locate_file(z, name, NULL, flags);
  if (idx < 0) return NULL;
  return mz_zip_reader_extract_to_heap(z, (mz_uint)idx, out_size, flags);
}
mz_bool mz_zip_reader_extract_to_callback(mz_zip_archive *z, mz_uint idx,
                                          mz_file_write_func cb, void *opaque, mz_uint flags) {
  size_t sz = 0;
  void *buf = mz_zip_reader_extract_to_heap(z, idx, &sz, flags);
  if (!buf) return MZ_FALSE;
  size_t w = cb ? cb(opaque, 0, buf, sz) : sz;
  free(buf);
  return w == sz ? MZ_TRUE : MZ_FALSE;
}
