#ifndef VITA_MINIZ_WRAPPER_H
#define VITA_MINIZ_WRAPPER_H
#include "../../../pvz_touch_nx/tools/host/miniz/miniz.h"
unsigned long mz_crc32(unsigned long crc, const unsigned char *ptr, size_t buf_len);
void *mz_zip_reader_extract_file_to_heap(mz_zip_archive *z, const char *name,
                                         size_t *out_size, mz_uint flags);
typedef size_t (*mz_file_write_func)(void *opaque, mz_uint64 file_ofs, const void *buf, size_t n);
mz_bool mz_zip_reader_extract_to_callback(mz_zip_archive *z, mz_uint idx,
                                          mz_file_write_func cb, void *opaque, mz_uint flags);
#endif
