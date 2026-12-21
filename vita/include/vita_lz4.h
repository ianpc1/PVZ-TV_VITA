/* vita/include/vita_lz4.h -- Minimal standard LZ4 raw block compressor/decompressor.
 * Self-contained, bounds-checked, zero dependencies; compatible with standard LZ4 block format. */
#ifndef VITA_LZ4_H
#define VITA_LZ4_H

#include <stdint.h>
#include <string.h>

static inline uint32_t vlz4_rd32(const uint8_t *p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}

static inline uint16_t vlz4_rd16(const uint8_t *p) {
  uint16_t v;
  memcpy(&v, p, 2);
  return v;
}

static inline void vlz4_wr16(uint8_t *p, uint16_t v) {
  memcpy(p, &v, 2);
}

/* Compress `src` (src_len bytes) into `dst` (dst_cap bytes) in standard LZ4 block format.
 * `htab` must point to a caller-provided 4096-entry uint32_t scratch table (16 KB, avoids stack blowup).
 * Returns compressed byte count (> 0), or 0 if it does not fit in `dst_cap`. */
static int vita_lz4_compress(const uint8_t *src, int src_len, uint8_t *dst, int dst_cap,
                             uint32_t *htab) {
  if (!src || !dst || !htab || src_len <= 0 || dst_cap <= 0)
    return 0;

  memset(htab, 0, 4096u * sizeof(uint32_t));

  const uint8_t *ip = src;
  const uint8_t *anchor = src;
  const uint8_t *const iend = src + src_len;
  const uint8_t *const mflimit = iend - 12;
  const uint8_t *const matchlimit = iend - 5;

  uint8_t *op = dst;
  uint8_t *const oend = dst + dst_cap;

  if (src_len >= 13) {
    htab[(vlz4_rd32(ip) * 2654435761u) >> 20] = 0;
    ip++;

    while (ip <= mflimit) {
      const uint8_t *ref = NULL;
      uint32_t step = 1;
      uint32_t search = 1u << 6; /* accelerate skip on incompressible spans */

      for (;;) {
        const uint8_t *next_ip = ip + step;
        if (next_ip > mflimit)
          goto emit_last;
        uint32_t h = (vlz4_rd32(ip) * 2654435761u) >> 20;
        uint32_t idx = htab[h];
        htab[h] = (uint32_t)(ip - src);
        ref = src + idx;
        uint32_t dist = (uint32_t)(ip - ref);
        if (dist > 0 && dist <= 65535u && vlz4_rd32(ref) == vlz4_rd32(ip))
          break;
        ip = next_ip;
        step = search++ >> 6;
      }

      /* Catch up backwards */
      while (ip > anchor && ref > src && ip[-1] == ref[-1]) {
        ip--;
        ref--;
      }

      /* Emit literal run */
      size_t lit_len = (size_t)(ip - anchor);
      if (op + 1 + lit_len + (lit_len / 255u) + 8 > oend)
        return 0;
      uint8_t *tok = op++;
      if (lit_len >= 15u) {
        *tok = 0xF0u;
        size_t rem = lit_len - 15u;
        while (rem >= 255u) {
          *op++ = 255u;
          rem -= 255u;
        }
        *op++ = (uint8_t)rem;
      } else {
        *tok = (uint8_t)(lit_len << 4);
      }
      if (lit_len) {
        memcpy(op, anchor, lit_len);
        op += lit_len;
      }

      /* Emit match offset + length */
      vlz4_wr16(op, (uint16_t)(ip - ref));
      op += 2;

      ip += 4;
      ref += 4;
      const uint8_t *mstart = ip;
      while (ip + 4 <= matchlimit && vlz4_rd32(ip) == vlz4_rd32(ref)) {
        ip += 4;
        ref += 4;
      }
      while (ip < matchlimit && *ip == *ref) {
        ip++;
        ref++;
      }
      size_t mlen = (size_t)(ip - mstart); /* actual match length - 4 */
      if (op + (mlen / 255u) + 6 > oend)
        return 0;
      if (mlen >= 15u) {
        *tok |= 0x0Fu;
        size_t rem = mlen - 15u;
        while (rem >= 255u) {
          *op++ = 255u;
          rem -= 255u;
        }
        *op++ = (uint8_t)rem;
      } else {
        *tok |= (uint8_t)mlen;
      }

      anchor = ip;
      if (ip <= mflimit) {
        htab[(vlz4_rd32(ip - 2) * 2654435761u) >> 20] = (uint32_t)((ip - 2) - src);
      }
    }
  }

emit_last:;
  size_t last_lit = (size_t)(iend - anchor);
  if (op + 1 + last_lit + (last_lit / 255u) + 1 > oend)
    return 0;
  if (last_lit >= 15u) {
    *op++ = 0xF0u;
    size_t rem = last_lit - 15u;
    while (rem >= 255u) {
      *op++ = 255u;
      rem -= 255u;
    }
    *op++ = (uint8_t)rem;
  } else {
    *op++ = (uint8_t)(last_lit << 4);
  }
  if (last_lit) {
    memcpy(op, anchor, last_lit);
    op += last_lit;
  }
  return (int)(op - dst);
}

/* Decompress standard LZ4 raw block `src` (src_len bytes) into `dst` (dst_cap bytes).
 * Returns decompressed byte count on success, or -1 on malformed/overflow input. */
static int vita_lz4_decompress(const uint8_t *src, int src_len, uint8_t *dst, int dst_cap) {
  if (!src || !dst || src_len <= 0 || dst_cap <= 0)
    return -1;

  const uint8_t *ip = src;
  const uint8_t *const iend = src + src_len;
  uint8_t *op = dst;
  uint8_t *const oend = dst + dst_cap;

  while (ip < iend) {
    uint8_t tok = *ip++;
    size_t lit_len = tok >> 4;
    if (lit_len == 15u) {
      uint8_t s;
      do {
        if (ip >= iend) return -1;
        s = *ip++;
        lit_len += s;
      } while (s == 255u);
    }
    if ((size_t)(iend - ip) < lit_len || (size_t)(oend - op) < lit_len)
      return -1;
    if (lit_len) {
      memcpy(op, ip, lit_len);
      ip += lit_len;
      op += lit_len;
    }
    if (ip >= iend)
      break; /* end of block */

    if ((size_t)(iend - ip) < 2u)
      return -1;
    uint16_t off = vlz4_rd16(ip);
    ip += 2;
    if (off == 0 || (size_t)(op - dst) < (size_t)off)
      return -1;

    size_t mlen = (size_t)(tok & 0x0Fu) + 4u;
    if ((tok & 0x0Fu) == 15u) {
      uint8_t s;
      do {
        if (ip >= iend) return -1;
        s = *ip++;
        mlen += s;
      } while (s == 255u);
    }
    if ((size_t)(oend - op) < mlen)
      return -1;

    const uint8_t *ref = op - off;
    if (off >= mlen) {
      memcpy(op, ref, mlen);
      op += mlen;
    } else if (off == 4u) {
      /* Very common in RGBA32 sprites: repeating 32-bit pixel (e.g. transparent/solid) */
      uint32_t px = vlz4_rd32(ref);
      while (mlen >= 4u) {
        memcpy(op, &px, 4);
        op += 4;
        mlen -= 4;
      }
      while (mlen--)
        *op++ = *ref++;
    } else if (off == 1u) {
      memset(op, *ref, mlen);
      op += mlen;
    } else {
      while (mlen--)
        *op++ = *ref++;
    }
  }
  return (int)(op - dst);
}

#endif /* VITA_LZ4_H */
