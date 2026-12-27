/* pngiccp.c
 *
 * Copyright (c) 2026 Mike Zhang
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 *
 * Test iCCP chunk decompression, trailer handling, and roundtrip behavior:
 *
 * 1. Standard write-then-read roundtrip via png_set_iCCP / png_get_iCCP.
 * 2. Valid iCCP streams whose 4-byte Adler-32 trailer (or final empty
 *    deflate block plus Adler-32) straddles a 1024-byte read boundary must
 *    decode cleanly with no warnings in both benign-warn and strict modes
 *    (GitHub issue #945).
 * 3. Corrupted Adler-32 checksums (non-straddling and straddling) and
 *    truncated trailers must be rejected rather than silently accepted.
 * 4. Extra trailing bytes after the end of the zlib stream must be detected
 *    whether they remain unread in the chunk or sit inside the inflate read
 *    buffer.
 * 5. Over-long deflate streams producing more bytes than the declared ICC
 *    profile length must be rejected.
 * 6. Minimal 132-byte zero-tag profiles (where the final inflate step has
 *    zero remaining output bytes) must be accepted when valid and rejected
 *    when their Adler-32 is damaged.
 *
 * Synthetic streams use stored (uncompressed) deflate blocks so chunk
 * boundaries do not depend on the zlib implementation or compression level.
 */

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(HAVE_CONFIG_H) && !defined(PNG_NO_CONFIG_H)
#  include <config.h>
#endif

#ifdef PNG_FREESTANDING_TESTS
#  include <png.h>
#else
#  include "../../png.h"
#endif

/* 1.6.1 added support for the configure test harness, which uses 77 to
 * indicate a skipped test; under CMake a skipped test must return 0.
 */
#if defined(HAVE_CONFIG_H)
#  define SKIP 77
#else
#  define SKIP 0
#endif

#if defined(PNG_READ_iCCP_SUPPORTED) && \
    defined(PNG_SEQUENTIAL_READ_SUPPORTED) && \
    defined(PNG_BENIGN_ERRORS_SUPPORTED)

typedef struct
{
   png_byte *data;
   size_t len;
   size_t cap;
   size_t pos;
} mem_buf;

typedef struct
{
   mem_buf buf;
   int got_iccp;
   int ok;
   int warn_count;
   int err_count;
   char last_warn[256];
   char last_err[256];
} read_ctx;

static void
put_be32(png_byte *p, png_uint_32 v)
{
   p[0] = (png_byte)((v >> 24) & 0xffU);
   p[1] = (png_byte)((v >> 16) & 0xffU);
   p[2] = (png_byte)((v >> 8) & 0xffU);
   p[3] = (png_byte)(v & 0xffU);
}

static png_uint_32
calc_crc32(png_uint_32 crc, const png_byte *buf, size_t len)
{
   size_t i;
   int bit;

   crc ^= 0xffffffffU;
   for (i = 0; i < len; ++i)
   {
      crc ^= (png_uint_32)buf[i];
      for (bit = 0; bit < 8; ++bit)
      {
         if ((crc & 1U) != 0U)
            crc = (crc >> 1) ^ 0xedb88320U;
         else
            crc >>= 1;
      }
   }
   return crc ^ 0xffffffffU;
}

static png_uint_32
calc_adler32(const png_byte *buf, size_t len)
{
   png_uint_32 s1 = 1U;
   png_uint_32 s2 = 0U;
   size_t i;

   for (i = 0; i < len; ++i)
   {
      s1 = (s1 + (png_uint_32)buf[i]) % 65521U;
      s2 = (s2 + s1) % 65521U;
   }
   return (s2 << 16) | s1;
}

static int
buf_append(mem_buf *b, const void *src, size_t n)
{
   if (n == 0)
      return 0;

   if (n > (~(size_t)0) - b->len)
      return 1;

   if (b->len + n > b->cap)
   {
      size_t needed = b->len + n;
      size_t new_cap;
      png_byte *p;

      if (needed > ((~(size_t)0) / 2U) - 4096U)
         return 1;

      new_cap = (needed + 4096U) * 2U;
      p = (png_byte *)realloc(b->data, new_cap);

      if (p == NULL)
         return 1;

      b->data = p;
      b->cap = new_cap;
   }

   memcpy(b->data + b->len, src, n);
   b->len += n;
   return 0;
}

static int
append_chunk(mem_buf *b, const char type[4], const png_byte *data, size_t len)
{
   png_byte hdr[8];
   png_byte crcb[4];
   png_uint_32 crc;

   put_be32(hdr, (png_uint_32)len);
   memcpy(hdr + 4, type, 4);
   if (buf_append(b, hdr, 8) != 0)
      return 1;
   if (len > 0 && buf_append(b, data, len) != 0)
      return 1;

   crc = calc_crc32(0U, hdr + 4, 4);
   if (len > 0)
      crc = calc_crc32(crc, data, len);

   put_be32(crcb, crc);
   return buf_append(b, crcb, 4);
}

/* Build a valid minimal ICC v2 RGB profile of length `prof_len` (>= 132,
 * multiple of 4).  When `with_tag` is non-zero, `prof_len` must be >= 144
 * and a single valid `desc` tag covering bytes 144..prof_len is added.
 */
static png_byte *
make_valid_icc(png_uint_32 prof_len, int with_tag)
{
   static const png_byte d50[12] =
   {
      0x00, 0x00, 0xf6, 0xd6,
      0x00, 0x01, 0x00, 0x00,
      0x00, 0x00, 0xd3, 0x2d
   };
   png_byte *p = (png_byte *)calloc(1, prof_len);
   png_uint_32 i;

   if (p == NULL)
      return NULL;

   put_be32(p + 0, prof_len);
   p[8] = 2; /* ICC v2.0 */
   memcpy(p + 12, "mntr", 4);
   memcpy(p + 16, "RGB ", 4);
   memcpy(p + 20, "XYZ ", 4);
   memcpy(p + 36, "acsp", 4);
   put_be32(p + 64, 0U);
   memcpy(p + 68, d50, 12);

   if (with_tag != 0)
   {
      put_be32(p + 128, 1U);
      memcpy(p + 132, "desc", 4);
      put_be32(p + 136, 144U);
      put_be32(p + 140, prof_len - 144U);
      for (i = 144U; i < prof_len; ++i)
         p[i] = (png_byte)((i * 37U + 13U) & 0xffU);
   }
   else
      put_be32(p + 128, 0U);

   return p;
}

/* Encode `raw` (<= 65535 bytes) as a valid zlib stream using a single stored
 * deflate block (or two blocks when `append_empty_final` is non-zero, adding
 * a 5-byte empty final stored block before the 4-byte Adler-32 trailer).
 */
static int
encode_stored_zlib(mem_buf *out, const png_byte *raw, size_t raw_len,
    int append_empty_final)
{
   png_byte zhdr[2];
   png_byte bhdr[5];
   png_byte adlerb[4];
   png_uint_32 nlen = (~(png_uint_32)raw_len) & 0xffffU;

   zhdr[0] = 0x78;
   zhdr[1] = 0x01;
   if (buf_append(out, zhdr, 2) != 0)
      return 1;

   bhdr[0] = (png_byte)(append_empty_final != 0 ? 0x00 : 0x01);
   bhdr[1] = (png_byte)(raw_len & 0xffU);
   bhdr[2] = (png_byte)((raw_len >> 8) & 0xffU);
   bhdr[3] = (png_byte)(nlen & 0xffU);
   bhdr[4] = (png_byte)((nlen >> 8) & 0xffU);
   if (buf_append(out, bhdr, 5) != 0)
      return 1;

   if (buf_append(out, raw, raw_len) != 0)
      return 1;

   if (append_empty_final != 0)
   {
      static const png_byte empty_final[5] = { 0x01, 0x00, 0x00, 0xff, 0xff };
      if (buf_append(out, empty_final, 5) != 0)
         return 1;
   }

   put_be32(adlerb, calc_adler32(raw, raw_len));
   return buf_append(out, adlerb, 4);
}

static int
build_png_with_iccp(mem_buf *png_out, const char *keyword,
    const png_byte *zdata, size_t zlen)
{
   static const png_byte sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
   static const png_byte ihdr[13] =
   {
      0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0
   };
   static const png_byte raw_row[4] = { 0, 0x10, 0x20, 0x30 };
   mem_buf iccp;
   mem_buf idat;
   png_byte sep[2];
   size_t kwlen = strlen(keyword);

   memset(&iccp, 0, sizeof(iccp));
   memset(&idat, 0, sizeof(idat));
   sep[0] = 0;
   sep[1] = 0; /* deflate compression method */

   if (buf_append(&iccp, keyword, kwlen) != 0 ||
       buf_append(&iccp, sep, 2) != 0 ||
       buf_append(&iccp, zdata, zlen) != 0 ||
       encode_stored_zlib(&idat, raw_row, sizeof(raw_row), 0) != 0 ||
       buf_append(png_out, sig, sizeof(sig)) != 0 ||
       append_chunk(png_out, "IHDR", ihdr, sizeof(ihdr)) != 0 ||
       append_chunk(png_out, "iCCP", iccp.data, iccp.len) != 0 ||
       append_chunk(png_out, "IDAT", idat.data, idat.len) != 0 ||
       append_chunk(png_out, "IEND", NULL, 0) != 0)
   {
      free(iccp.data);
      free(idat.data);
      return 1;
   }

   free(iccp.data);
   free(idat.data);
   return 0;
}

static void PNGCBAPI
mem_read_cb(png_structp png_ptr, png_bytep out, size_t n)
{
   read_ctx *ctx = (read_ctx *)png_get_io_ptr(png_ptr);

   if (ctx->buf.pos + n > ctx->buf.len)
      png_error(png_ptr, "unexpected EOF");

   memcpy(out, ctx->buf.data + ctx->buf.pos, n);
   ctx->buf.pos += n;
}

static void PNGCBAPI
warn_cb(png_structp png_ptr, png_const_charp msg)
{
   read_ctx *ctx = (read_ctx *)png_get_error_ptr(png_ptr);

   ctx->warn_count++;
   strncpy(ctx->last_warn, msg, sizeof(ctx->last_warn) - 1U);
   ctx->last_warn[sizeof(ctx->last_warn) - 1U] = '\0';
}

static void PNGCBAPI
err_cb(png_structp png_ptr, png_const_charp msg)
{
   read_ctx *ctx = (read_ctx *)png_get_error_ptr(png_ptr);

   ctx->err_count++;
   strncpy(ctx->last_err, msg, sizeof(ctx->last_err) - 1U);
   ctx->last_err[sizeof(ctx->last_err) - 1U] = '\0';
   longjmp(png_jmpbuf(png_ptr), 1);
}

static int
read_and_check_iccp(const mem_buf *png_data, int strict,
    const png_byte *expect_prof, png_uint_32 expect_len,
    int expect_iccp, int expect_warns, int expect_errs,
    const char *expect_substr, const char *label)
{
   read_ctx *ctx;
   png_structp png_ptr;
   png_infop info_ptr;
   int result;

   ctx = (read_ctx *)calloc(1, sizeof(*ctx));
   if (ctx == NULL)
   {
      fprintf(stderr, "pngiccp: %s: out of memory\n", label);
      return 1;
   }

   ctx->buf.data = png_data->data;
   ctx->buf.len = png_data->len;
   ctx->ok = 1;

   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
       ctx, err_cb, warn_cb);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pngiccp: %s: png_create_read_struct failed\n", label);
      free(ctx);
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pngiccp: %s: png_create_info_struct failed\n", label);
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      free(ctx);
      return 1;
   }

   if (strict != 0)
      png_set_benign_errors(png_ptr, 0);

   if (setjmp(png_jmpbuf(png_ptr)) == 0)
   {
      png_charp got_name = NULL;
      int got_comp = -1;
      png_bytep got_prof = NULL;
      png_uint_32 got_len = 0U;
      png_byte row[3];

      png_set_read_fn(png_ptr, ctx, mem_read_cb);
      png_read_info(png_ptr, info_ptr);
      ctx->got_iccp = (png_get_iCCP(png_ptr, info_ptr, &got_name, &got_comp,
          &got_prof, &got_len) != 0);

      if (ctx->got_iccp != 0 && expect_prof != NULL)
      {
         if (got_len != expect_len ||
             memcmp(got_prof, expect_prof, expect_len) != 0)
         {
            fprintf(stderr,
                "pngiccp: %s (strict=%d): profile content mismatch\n",
                label, strict);
            ctx->ok = 0;
         }
      }

      png_read_row(png_ptr, row, NULL);
      png_read_end(png_ptr, NULL);
   }

   if (ctx->got_iccp != expect_iccp ||
       ctx->warn_count != expect_warns ||
       ctx->err_count != expect_errs)
   {
      fprintf(stderr,
          "pngiccp: %s (strict=%d): got iccp=%d warns=%d('%s') "
          "errs=%d('%s'), expected iccp=%d warns=%d errs=%d\n",
          label, strict, ctx->got_iccp, ctx->warn_count, ctx->last_warn,
          ctx->err_count, ctx->last_err, expect_iccp, expect_warns,
          expect_errs);
      ctx->ok = 0;
   }

   if (expect_substr != NULL)
   {
      const char *msg = (expect_errs > 0 ? ctx->last_err : ctx->last_warn);

      if (strstr(msg, expect_substr) == NULL)
      {
         fprintf(stderr,
             "pngiccp: %s (strict=%d): expected message containing '%s', "
             "got '%s'\n", label, strict, expect_substr, msg);
         ctx->ok = 0;
      }
   }

   result = (ctx->ok != 0 ? 0 : 1);
   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
   free(ctx);
   return result;
}

#ifdef PNG_WRITE_iCCP_SUPPORTED
static void PNGCBAPI
mem_write_cb(png_structp png_ptr, png_bytep data, size_t n)
{
   mem_buf *b = (mem_buf *)png_get_io_ptr(png_ptr);

   if (buf_append(b, data, n) != 0)
      png_error(png_ptr, "out of memory");
}

static void PNGCBAPI
mem_flush_cb(png_structp png_ptr)
{
   (void)png_ptr;
}

static int
test_iccp_roundtrip(void)
{
   png_byte *prof = make_valid_icc(1088U, 1);
   mem_buf *png_data;
   png_structp png_ptr;
   png_infop info_ptr;
   png_byte row[3];
   int result;

   if (prof == NULL)
      return 1;

   png_data = (mem_buf *)calloc(1, sizeof(*png_data));
   if (png_data == NULL)
   {
      free(prof);
      return 1;
   }

   row[0] = 0x10;
   row[1] = 0x20;
   row[2] = 0x30;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      free(png_data);
      free(prof);
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_write_struct(&png_ptr, NULL);
      free(png_data);
      free(prof);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)) != 0)
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(png_data->data);
      free(png_data);
      free(prof);
      return 1;
   }

   png_set_write_fn(png_ptr, png_data, mem_write_cb, mem_flush_cb);
   png_set_IHDR(png_ptr, info_ptr, 1U, 1U, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_iCCP(png_ptr, info_ptr, "Test ICC", PNG_COMPRESSION_TYPE_BASE,
       prof, 1088U);
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   result = read_and_check_iccp(png_data, 0, prof, 1088U, 1, 0, 0, NULL,
       "roundtrip");
   if (result == 0)
      result = read_and_check_iccp(png_data, 1, prof, 1088U, 1, 0, 0, NULL,
          "roundtrip");

   free(png_data->data);
   free(png_data);
   free(prof);
   return result;
}
#endif

static int
test_iccp_adler_straddle(void)
{
   /* With a 1088-byte profile, stored-block zlib length is 2+5+1088+4 = 1099.
    * Initial keyword read consumes 81 bytes; the first local_buffer read
    * consumes 1024 bytes (total 1105).  Keyword lengths 4..8 give chunk
    * lengths 1105..1109, leaving rem = 0, 1, 2, 3, 4 trailer bytes unread
    * at the 1024-byte boundary.
    */
   static const char *const keywords[5] =
   {
      "ICC0", "ICC01", "ICC012", "ICC0123", "ICC01234"
   };
   png_byte *prof = make_valid_icc(1088U, 1);
   mem_buf zbuf;
   int rem;
   int result = 0;

   if (prof == NULL)
      return 1;

   memset(&zbuf, 0, sizeof(zbuf));
   if (encode_stored_zlib(&zbuf, prof, 1088U, 0) != 0)
   {
      free(zbuf.data);
      free(prof);
      return 1;
   }

   for (rem = 0; rem <= 4; ++rem)
   {
      mem_buf png_data;
      char label[64];

      memset(&png_data, 0, sizeof(png_data));
      sprintf(label, "adler-straddle rem=%d", rem);

      if (build_png_with_iccp(&png_data, keywords[rem],
          zbuf.data, zbuf.len) != 0)
      {
         result = 1;
      }
      else
      {
         if (read_and_check_iccp(&png_data, 0, prof, 1088U, 1, 0, 0, NULL,
             label) != 0)
            result = 1;
         if (read_and_check_iccp(&png_data, 1, prof, 1088U, 1, 0, 0, NULL,
             label) != 0)
            result = 1;
      }
      free(png_data.data);
   }

   free(zbuf.data);

   /* Also test a 2-block stored stream where a 5-byte empty final block plus
    * 4-byte Adler-32 straddles the 1024-byte boundary (rem = 6 bytes).
    */
   memset(&zbuf, 0, sizeof(zbuf));
   if (encode_stored_zlib(&zbuf, prof, 1088U, 1) != 0)
      result = 1;
   else
   {
      mem_buf png_data;

      memset(&png_data, 0, sizeof(png_data));
      if (build_png_with_iccp(&png_data, "ICC01", zbuf.data, zbuf.len) != 0)
         result = 1;
      else
      {
         if (read_and_check_iccp(&png_data, 0, prof, 1088U, 1, 0, 0, NULL,
             "empty-final-block-straddle") != 0)
            result = 1;
         if (read_and_check_iccp(&png_data, 1, prof, 1088U, 1, 0, 0, NULL,
             "empty-final-block-straddle") != 0)
            result = 1;
      }
      free(png_data.data);
   }

   free(zbuf.data);
   free(prof);
   return result;
}

static int
test_iccp_bad_adler(void)
{
   static const char *const keywords[3] = { "ICC0", "ICC01", "ICC01234" };
   static const char *const labels[3] =
   {
      "bad-adler rem=0", "bad-adler rem=1", "bad-adler rem=4"
   };
   png_byte *prof = make_valid_icc(1088U, 1);
   mem_buf zbuf;
   int i;
   int result = 0;

   if (prof == NULL)
      return 1;

   memset(&zbuf, 0, sizeof(zbuf));
   if (encode_stored_zlib(&zbuf, prof, 1088U, 0) != 0 || zbuf.len == 0)
   {
      free(zbuf.data);
      free(prof);
      return 1;
   }

   /* Flip one bit in the final Adler-32 byte. */
   zbuf.data[zbuf.len - 1U] ^= 0x01;

   for (i = 0; i < 3; ++i)
   {
      mem_buf png_data;

      memset(&png_data, 0, sizeof(png_data));
      if (build_png_with_iccp(&png_data, keywords[i],
          zbuf.data, zbuf.len) != 0)
      {
         result = 1;
      }
      else
      {
         if (read_and_check_iccp(&png_data, 0, NULL, 0U, 0, 1, 0, NULL,
             labels[i]) != 0)
            result = 1;
         if (read_and_check_iccp(&png_data, 1, NULL, 0U, 0, 0, 1, NULL,
             labels[i]) != 0)
            result = 1;
      }
      free(png_data.data);
   }

   free(zbuf.data);
   free(prof);
   return result;
}

static int
test_iccp_truncated_adler(void)
{
   png_byte *prof = make_valid_icc(512U, 1);
   mem_buf zbuf;
   mem_buf png_data;
   int result = 0;

   if (prof == NULL)
      return 1;

   memset(&zbuf, 0, sizeof(zbuf));
   memset(&png_data, 0, sizeof(png_data));
   if (encode_stored_zlib(&zbuf, prof, 512U, 0) != 0 || zbuf.len < 2U ||
       build_png_with_iccp(&png_data, "ICC0", zbuf.data, zbuf.len - 2U) != 0)
   {
      result = 1;
   }
   else
   {
      if (read_and_check_iccp(&png_data, 0, NULL, 0U, 0, 1, 0, "truncated",
          "truncated-adler") != 0)
         result = 1;
      if (read_and_check_iccp(&png_data, 1, NULL, 0U, 0, 0, 1, "truncated",
          "truncated-adler") != 0)
         result = 1;
   }

   free(png_data.data);
   free(zbuf.data);
   free(prof);
   return result;
}

static int
test_iccp_extra_trailing_bytes(void)
{
   png_byte *prof_small = make_valid_icc(512U, 1);
   png_byte *prof_large = make_valid_icc(1088U, 1);
   mem_buf zbuf;
   png_byte pad[1030];
   int i;
   int result = 0;

   if (prof_small == NULL || prof_large == NULL)
   {
      free(prof_small);
      free(prof_large);
      return 1;
   }

   memset(pad, 0xaa, sizeof(pad));

   /* Case 0: 5 extra bytes inside local_buffer (length == 0, avail_in == 5).
    * Case 1: 5 extra bytes immediately after a straddling Adler-32.
    * Case 2: 1030 extra bytes exceeding local_buffer (length > 0).
    */
   for (i = 0; i < 3; ++i)
   {
      const png_byte *prof = (i == 0 ? prof_small : prof_large);
      png_uint_32 prof_len = (i == 0 ? 512U : 1088U);
      const char *kw = (i == 1 ? "ICC01" : "ICC0");
      size_t extra_len = (i == 2 ? sizeof(pad) : 5U);
      const char *label = (i == 0 ? "extra-5-inbuf" :
          (i == 1 ? "extra-5-after-straddle" : "extra-1030-unread"));
      mem_buf png_data;

      memset(&zbuf, 0, sizeof(zbuf));
      memset(&png_data, 0, sizeof(png_data));

      if (encode_stored_zlib(&zbuf, prof, prof_len, 0) != 0 ||
          buf_append(&zbuf, pad, extra_len) != 0 ||
          build_png_with_iccp(&png_data, kw, zbuf.data, zbuf.len) != 0)
      {
         result = 1;
      }
      else
      {
         if (read_and_check_iccp(&png_data, 0, prof, prof_len, 1, 1, 0,
             "extra compressed data", label) != 0)
            result = 1;
         if (read_and_check_iccp(&png_data, 1, NULL, 0U, 0, 0, 1,
             "extra compressed data", label) != 0)
            result = 1;
      }

      free(png_data.data);
      free(zbuf.data);
   }

   free(prof_small);
   free(prof_large);
   return result;
}

static int
test_iccp_overlong_deflate(void)
{
   png_byte *prof = make_valid_icc(512U, 1);
   png_byte *overlong = (png_byte *)calloc(1, 528U);
   mem_buf zbuf;
   mem_buf png_data;
   int result = 0;

   if (prof == NULL || overlong == NULL)
   {
      free(prof);
      free(overlong);
      return 1;
   }

   /* Header declares profile_length = 512, but deflate stream outputs 528. */
   memcpy(overlong, prof, 512U);
   memset(overlong + 512U, 0x55, 16U);

   memset(&zbuf, 0, sizeof(zbuf));
   memset(&png_data, 0, sizeof(png_data));

   if (encode_stored_zlib(&zbuf, overlong, 528U, 0) != 0 ||
       build_png_with_iccp(&png_data, "ICC0", zbuf.data, zbuf.len) != 0)
   {
      result = 1;
   }
   else
   {
      if (read_and_check_iccp(&png_data, 0, NULL, 0U, 0, 1, 0, NULL,
          "overlong-deflate") != 0)
         result = 1;
      if (read_and_check_iccp(&png_data, 1, NULL, 0U, 0, 0, 1, NULL,
          "overlong-deflate") != 0)
         result = 1;
   }

   free(png_data.data);
   free(zbuf.data);
   free(overlong);
   free(prof);
   return result;
}

static int
test_iccp_zero_tags(void)
{
   png_byte *prof = make_valid_icc(132U, 0);
   mem_buf zbuf;
   mem_buf png_data;
   int result = 0;

   if (prof == NULL)
      return 1;

   memset(&zbuf, 0, sizeof(zbuf));
   if (encode_stored_zlib(&zbuf, prof, 132U, 0) != 0 || zbuf.len == 0)
   {
      free(zbuf.data);
      free(prof);
      return 1;
   }

   memset(&png_data, 0, sizeof(png_data));
   if (build_png_with_iccp(&png_data, "ICC0", zbuf.data, zbuf.len) != 0)
      result = 1;
   else
   {
      if (read_and_check_iccp(&png_data, 0, prof, 132U, 1, 0, 0, NULL,
          "zero-tags-valid") != 0)
         result = 1;
      if (read_and_check_iccp(&png_data, 1, prof, 132U, 1, 0, 0, NULL,
          "zero-tags-valid") != 0)
         result = 1;
   }
   free(png_data.data);

   /* Corrupt Adler-32 on the minimal zero-tag profile. */
   zbuf.data[zbuf.len - 1U] ^= 0x01;
   memset(&png_data, 0, sizeof(png_data));
   if (build_png_with_iccp(&png_data, "ICC0", zbuf.data, zbuf.len) != 0)
      result = 1;
   else
   {
      if (read_and_check_iccp(&png_data, 0, NULL, 0U, 0, 1, 0, NULL,
          "zero-tags-bad-adler") != 0)
         result = 1;
      if (read_and_check_iccp(&png_data, 1, NULL, 0U, 0, 0, 1, NULL,
          "zero-tags-bad-adler") != 0)
         result = 1;
   }

   free(png_data.data);
   free(zbuf.data);
   free(prof);
   return result;
}

int
main(void)
{
   int result = 0;

#ifdef PNG_WRITE_iCCP_SUPPORTED
   printf("Testing iCCP write/read roundtrip... ");
   fflush(stdout);
   if (test_iccp_roundtrip() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

   printf("Testing iCCP Adler-32 straddling read boundary... ");
   fflush(stdout);
   if (test_iccp_adler_straddle() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");

   printf("Testing iCCP corrupted Adler-32 rejection... ");
   fflush(stdout);
   if (test_iccp_bad_adler() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");

   printf("Testing iCCP truncated Adler-32 rejection... ");
   fflush(stdout);
   if (test_iccp_truncated_adler() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");

   printf("Testing iCCP extra trailing bytes detection... ");
   fflush(stdout);
   if (test_iccp_extra_trailing_bytes() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");

   printf("Testing iCCP over-long deflate stream rejection... ");
   fflush(stdout);
   if (test_iccp_overlong_deflate() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");

   printf("Testing iCCP minimal zero-tag profile... ");
   fflush(stdout);
   if (test_iccp_zero_tags() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");

   return result;
}

#else /* !READ_iCCP || !SEQUENTIAL_READ || !BENIGN_ERRORS */
int
main(void)
{
   fprintf(stderr, "pngiccp: required iCCP read support not enabled\n");
   return SKIP;
}
#endif
