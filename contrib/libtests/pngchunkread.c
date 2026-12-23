/* pngchunkread.c
 *
 * Copyright (c) 2026 Anthony Reffelt
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h.
 *
 * Round-trip and malformed-input regression tests for bounded variable-length
 * ancillary chunk parsing in pngrutil.c (iCCP, sPLT, eXIf, pCAL, sCAL, tEXt,
 * zTXt, iTXt).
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

/* The configure test harness uses 77 to indicate a skipped test. */
#ifdef HAVE_CONFIG_H
#  define SKIP 77
#else
#  define SKIP 0
#endif

#if defined(PNG_READ_SUPPORTED) && defined(PNG_SETJMP_SUPPORTED) && \
    defined(PNG_BENIGN_READ_ERRORS_SUPPORTED)

#include <zlib.h>

typedef struct mem_reader
{
   const png_byte *data;
   size_t size;
   size_t pos;
} mem_reader;

typedef struct test_ctx
{
   int warnings;
   int errors;
} test_ctx;

static void PNGCBAPI
test_read_fn(png_structp png_ptr, png_bytep out, size_t count)
{
   mem_reader *r = (mem_reader *)png_get_io_ptr(png_ptr);

   if (r->pos + count > r->size)
      png_error(png_ptr, "unexpected EOF");

   memcpy(out, r->data + r->pos, count);
   r->pos += count;
}

static void PNGCBAPI
test_warning_fn(png_structp png_ptr, png_const_charp msg)
{
   test_ctx *ctx = (test_ctx *)png_get_error_ptr(png_ptr);

   (void)msg;
   if (ctx != NULL)
      ctx->warnings++;
}

static void PNGCBAPI
test_error_fn(png_structp png_ptr, png_const_charp msg)
{
   test_ctx *ctx = (test_ctx *)png_get_error_ptr(png_ptr);

   (void)msg;
   if (ctx != NULL)
      ctx->errors++;
   longjmp(png_jmpbuf(png_ptr), 1);
}

static void
put_be32(png_byte *p, png_uint_32 v)
{
   p[0] = (png_byte)((v >> 24) & 0xffU);
   p[1] = (png_byte)((v >> 16) & 0xffU);
   p[2] = (png_byte)((v >> 8) & 0xffU);
   p[3] = (png_byte)(v & 0xffU);
}

static size_t
append_chunk(png_byte *dst, const char type[4], const png_byte *data,
    size_t len)
{
   uLong crc;

   put_be32(dst, (png_uint_32)len);
   memcpy(dst + 4, type, 4);
   if (len > 0U && data != NULL)
      memcpy(dst + 8, data, len);

   crc = crc32(0UL, Z_NULL, 0U);
   crc = crc32(crc, (const Bytef *)(dst + 4), (uInt)(4U + len));
   put_be32(dst + 8U + len, (png_uint_32)crc);
   return 12U + len;
}

/* Build a minimal valid 1x1 8-bit grayscale PNG containing one custom chunk
 * between IHDR and IDAT.
 */
static size_t
build_png_with_chunk(png_byte *out, size_t out_cap, const char type[4],
    const png_byte *chunk_data, size_t chunk_len)
{
   static const png_byte png_sig[8] = {
      137, 80, 78, 71, 13, 10, 26, 10
   };
   static const png_byte ihdr[13] = {
      0, 0, 0, 1,  /* width = 1 */
      0, 0, 0, 1,  /* height = 1 */
      8,           /* bit depth = 8 */
      0,           /* color type = grayscale */
      0, 0, 0      /* compression, filter, interlace */
   };
   /* Valid zlib stream for 1x1 grayscale scanline {0x00, 0x00} */
   static const png_byte idat[10] = {
      0x78, 0x9c, 0x63, 0x60, 0x00, 0x00, 0x00, 0x02, 0x00, 0x01
   };
   size_t pos = 0;

   if (8U + (12U + 13U) + (12U + chunk_len) + (12U + 10U) + 12U > out_cap)
      return 0;

   memcpy(out + pos, png_sig, 8);
   pos += 8;
   pos += append_chunk(out + pos, "IHDR", ihdr, sizeof ihdr);
   pos += append_chunk(out + pos, type, chunk_data, chunk_len);
   pos += append_chunk(out + pos, "IDAT", idat, sizeof idat);
   pos += append_chunk(out + pos, "IEND", NULL, 0);
   return pos;
}

typedef int (*info_check_fn)(png_structp png_ptr, png_infop info_ptr);

static int
run_chunk_case(const char *label, const char type[4],
    const png_byte *payload, size_t payload_len,
    int expect_valid, info_check_fn check_fn)
{
   png_byte png_buf[4096];
   size_t png_len;
   mem_reader reader;
   test_ctx ctx;
   png_structp png_ptr;
   png_infop info_ptr;
   volatile int ok = 1;

   png_len = build_png_with_chunk(png_buf, sizeof png_buf, type,
       payload, payload_len);
   if (png_len == 0U)
   {
      fprintf(stderr, "FAIL %s: build_png_with_chunk failed\n", label);
      return 0;
   }

   ctx.warnings = 0;
   ctx.errors = 0;
   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, &ctx,
       test_error_fn, test_warning_fn);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "FAIL %s: png_create_read_struct failed\n", label);
      return 0;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      fprintf(stderr, "FAIL %s: png_create_info_struct failed\n", label);
      return 0;
   }

   png_set_benign_errors(png_ptr, 1);

   reader.data = png_buf;
   reader.size = png_len;
   reader.pos = 0;
   png_set_read_fn(png_ptr, &reader, test_read_fn);

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      if (expect_valid)
      {
         fprintf(stderr, "FAIL %s: unexpected png_error\n", label);
         ok = 0;
      }
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return ok;
   }

   png_read_info(png_ptr, info_ptr);

   if (expect_valid)
   {
      if (ctx.warnings != 0)
      {
         fprintf(stderr, "FAIL %s: expected 0 warnings, got %d\n",
             label, ctx.warnings);
         ok = 0;
      }
      else if (check_fn != NULL && check_fn(png_ptr, info_ptr) == 0)
      {
         fprintf(stderr, "FAIL %s: decoded field mismatch\n", label);
         ok = 0;
      }
   }
   else
   {
      if (ctx.warnings == 0)
      {
         fprintf(stderr, "FAIL %s: expected warning on malformed chunk\n",
             label);
         ok = 0;
      }
      else if (check_fn != NULL && check_fn(png_ptr, info_ptr) == 0)
      {
         fprintf(stderr, "FAIL %s: malformed chunk unexpectedly accepted\n",
             label);
         ok = 0;
      }
   }

   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
   return ok;
}

#ifdef PNG_READ_tEXt_SUPPORTED
static int
check_text_hello(png_structp png_ptr, png_infop info_ptr)
{
   png_textp text = NULL;
   int n = png_get_text(png_ptr, info_ptr, &text, NULL);

   return n == 1 && strcmp(text[0].key, "Title") == 0 &&
       strcmp(text[0].text, "Hello") == 0 && text[0].text_length == 5U;
}

static int
check_text_empty(png_structp png_ptr, png_infop info_ptr)
{
   png_textp text = NULL;
   int n = png_get_text(png_ptr, info_ptr, &text, NULL);

   return n == 1 && strcmp(text[0].key, "Title") == 0 &&
       strcmp(text[0].text, "") == 0 && text[0].text_length == 0U;
}

static int
check_text_nonul(png_structp png_ptr, png_infop info_ptr)
{
   png_textp text = NULL;
   int n = png_get_text(png_ptr, info_ptr, &text, NULL);

   return n == 1 && strcmp(text[0].key, "OnlyKey") == 0 &&
       strcmp(text[0].text, "") == 0 && text[0].text_length == 0U;
}

static int
check_no_text(png_structp png_ptr, png_infop info_ptr)
{
   png_textp text = NULL;

   return png_get_text(png_ptr, info_ptr, &text, NULL) == 0;
}
#endif

#ifdef PNG_READ_zTXt_SUPPORTED
static int
check_ztxt_hello(png_structp png_ptr, png_infop info_ptr)
{
   png_textp text = NULL;
   int n = png_get_text(png_ptr, info_ptr, &text, NULL);

   return n == 1 && strcmp(text[0].key, "Comment") == 0 &&
       strcmp(text[0].text, "Hello zTXt") == 0 &&
       text[0].text_length == 10U;
}
#endif

#ifdef PNG_READ_iTXt_SUPPORTED
static int
check_itxt_plain(png_structp png_ptr, png_infop info_ptr)
{
   png_textp text = NULL;
   int n = png_get_text(png_ptr, info_ptr, &text, NULL);

   return n == 1 && strcmp(text[0].key, "Desc") == 0 &&
       strcmp(text[0].lang, "en") == 0 &&
       strcmp(text[0].lang_key, "Title") == 0 &&
       strcmp(text[0].text, "Body") == 0 &&
       text[0].itxt_length == 4U;
}

static int
check_itxt_empty(png_structp png_ptr, png_infop info_ptr)
{
   png_textp text = NULL;
   int n = png_get_text(png_ptr, info_ptr, &text, NULL);

   return n == 1 && strcmp(text[0].key, "Desc") == 0 &&
       strcmp(text[0].lang, "en") == 0 &&
       strcmp(text[0].lang_key, "Title") == 0 &&
       strcmp(text[0].text, "") == 0 &&
       text[0].itxt_length == 0U;
}

static int
check_itxt_z(png_structp png_ptr, png_infop info_ptr)
{
   png_textp text = NULL;
   int n = png_get_text(png_ptr, info_ptr, &text, NULL);

   return n == 1 && strcmp(text[0].key, "Desc") == 0 &&
       strcmp(text[0].lang, "en") == 0 &&
       strcmp(text[0].lang_key, "Title") == 0 &&
       strcmp(text[0].text, "Compressed iTXt") == 0 &&
       text[0].itxt_length == 15U;
}
#endif

#ifdef PNG_READ_pCAL_SUPPORTED
static int
check_pcal_valid(png_structp png_ptr, png_infop info_ptr)
{
   png_charp purpose = NULL;
   png_int_32 x0 = 0, x1 = 0;
   int type = -1, nparams = -1;
   png_charp units = NULL;
   png_charpp params = NULL;

   if (png_get_pCAL(png_ptr, info_ptr, &purpose, &x0, &x1, &type, &nparams,
           &units, &params) == 0)
      return 0;

   return strcmp(purpose, "Cal") == 0 && x0 == 0 && x1 == 100 &&
       type == PNG_EQUATION_LINEAR && nparams == 2 &&
       strcmp(units, "m") == 0 &&
       strcmp(params[0], "0.0") == 0 && strcmp(params[1], "1.5") == 0;
}

static int
check_no_pcal(png_structp png_ptr, png_infop info_ptr)
{
   png_charp purpose = NULL;
   png_int_32 x0 = 0, x1 = 0;
   int type = -1, nparams = -1;
   png_charp units = NULL;
   png_charpp params = NULL;

   return png_get_pCAL(png_ptr, info_ptr, &purpose, &x0, &x1, &type,
       &nparams, &units, &params) == 0;
}
#endif

#ifdef PNG_READ_sCAL_SUPPORTED
static int
check_scal_valid(png_structp png_ptr, png_infop info_ptr)
{
   int unit = 0;
   png_charp w = NULL, h = NULL;

   if (png_get_sCAL_s(png_ptr, info_ptr, &unit, &w, &h) == 0)
      return 0;

   return unit == PNG_SCALE_METER &&
       strcmp(w, "1.5") == 0 && strcmp(h, "2.25") == 0;
}

static int
check_no_scal(png_structp png_ptr, png_infop info_ptr)
{
   int unit = 0;
   png_charp w = NULL, h = NULL;

   return png_get_sCAL_s(png_ptr, info_ptr, &unit, &w, &h) == 0;
}
#endif

#ifdef PNG_READ_sPLT_SUPPORTED
static int
check_splt_8(png_structp png_ptr, png_infop info_ptr)
{
   png_sPLT_tp entries = NULL;
   int n = png_get_sPLT(png_ptr, info_ptr, &entries);

   return n == 1 && strcmp(entries[0].name, "pal8") == 0 &&
       entries[0].depth == 8 && entries[0].nentries == 2 &&
       entries[0].entries[0].red == 10 &&
       entries[0].entries[0].green == 20 &&
       entries[0].entries[0].blue == 30 &&
       entries[0].entries[0].alpha == 255 &&
       entries[0].entries[0].frequency == 7 &&
       entries[0].entries[1].red == 40 &&
       entries[0].entries[1].frequency == 9;
}

static int
check_splt_16(png_structp png_ptr, png_infop info_ptr)
{
   png_sPLT_tp entries = NULL;
   int n = png_get_sPLT(png_ptr, info_ptr, &entries);

   return n == 1 && strcmp(entries[0].name, "pal16") == 0 &&
       entries[0].depth == 16 && entries[0].nentries == 1 &&
       entries[0].entries[0].red == 0x1234U &&
       entries[0].entries[0].green == 0x5678U &&
       entries[0].entries[0].blue == 0x9abcU &&
       entries[0].entries[0].alpha == 0xffffU &&
       entries[0].entries[0].frequency == 0x0042U;
}

static int
check_no_splt(png_structp png_ptr, png_infop info_ptr)
{
   png_sPLT_tp entries = NULL;

   return png_get_sPLT(png_ptr, info_ptr, &entries) == 0;
}
#endif

#ifdef PNG_READ_eXIf_SUPPORTED
static int
check_exif_le(png_structp png_ptr, png_infop info_ptr)
{
   png_uint_32 num = 0;
   png_bytep exif = NULL;

   if (png_get_eXIf_1(png_ptr, info_ptr, &num, &exif) == 0)
      return 0;

   return num == 8U && memcmp(exif, "II*\0", 4) == 0;
}

static int
check_no_exif(png_structp png_ptr, png_infop info_ptr)
{
   png_uint_32 num = 0;
   png_bytep exif = NULL;

   return png_get_eXIf_1(png_ptr, info_ptr, &num, &exif) == 0;
}
#endif

#ifdef PNG_READ_iCCP_SUPPORTED
static int
check_no_iccp(png_structp png_ptr, png_infop info_ptr)
{
   png_charp name = NULL;
   int comp = 0;
   png_bytep prof = NULL;
   png_uint_32 proflen = 0;

   return png_get_iCCP(png_ptr, info_ptr, &name, &comp, &prof, &proflen) == 0;
}
#endif

int
main(void)
{
   int fails = 0;

#ifdef PNG_READ_tEXt_SUPPORTED
   {
      static const png_byte t_ok[] = "Title\0Hello";
      static const png_byte t_empty[] = "Title\0";
      static const png_byte t_nonul[] = "OnlyKey";

      if (!run_chunk_case("tEXt valid", "tEXt", t_ok, 11, 1,
              check_text_hello))
         fails++;
      if (!run_chunk_case("tEXt empty text", "tEXt", t_empty, 6, 1,
              check_text_empty))
         fails++;
      if (!run_chunk_case("tEXt no NUL", "tEXt", t_nonul, 7, 1,
              check_text_nonul))
         fails++;
   }
#endif

#ifdef PNG_READ_zTXt_SUPPORTED
   {
      png_byte zbuf[128];
      uLongf zlen = sizeof zbuf - 9U;
      static const png_byte z_empty_kw[] = { 0, 0, 0x78, 0x9c };
      static const png_byte z_nonul[] = "key";
      static const png_byte z_trunc1[] = { 'k', 0 };
      static const png_byte z_trunc2[] = { 'k', 0, 0 };
      static const png_byte z_badcomp[] = { 'k', 0, 1, 0x78 };
      png_byte z_longkw[84];

      memcpy(zbuf, "Comment\0\0", 9);
      if (compress2(zbuf + 9, &zlen, (const Bytef *)"Hello zTXt", 10,
              Z_DEFAULT_COMPRESSION) != Z_OK)
      {
         fprintf(stderr, "FAIL zTXt compress2\n");
         fails++;
      }
      else if (!run_chunk_case("zTXt valid", "zTXt", zbuf, 9U + (size_t)zlen,
                   1, check_ztxt_hello))
         fails++;

      memset(z_longkw, 'a', 80);
      z_longkw[80] = 0;
      z_longkw[81] = 0;
      z_longkw[82] = 0x78;
      z_longkw[83] = 0x9c;

      if (!run_chunk_case("zTXt empty kw", "zTXt", z_empty_kw,
              sizeof z_empty_kw, 0, check_no_text))
         fails++;
      if (!run_chunk_case("zTXt 80-byte kw", "zTXt", z_longkw,
              sizeof z_longkw, 0, check_no_text))
         fails++;
      if (!run_chunk_case("zTXt no NUL", "zTXt", z_nonul, 3, 0,
              check_no_text))
         fails++;
      if (!run_chunk_case("zTXt trunc after NUL", "zTXt", z_trunc1,
              sizeof z_trunc1, 0, check_no_text))
         fails++;
      if (!run_chunk_case("zTXt trunc after comp", "zTXt", z_trunc2,
              sizeof z_trunc2, 0, check_no_text))
         fails++;
      if (!run_chunk_case("zTXt bad comp", "zTXt", z_badcomp,
              sizeof z_badcomp, 0, check_no_text))
         fails++;
   }
#endif

#ifdef PNG_READ_iTXt_SUPPORTED
   {
      static const png_byte it_plain[] = "Desc\0\0\0en\0Title\0Body";
      static const png_byte it_empty[] = "Desc\0\0\0en\0Title\0";
      static const png_byte it_badflag[] = "k\0\2\0\0\0";
      static const png_byte it_badmeth[] = "k\0\1\1\0\0x";
      static const png_byte it_nolangnul[] = "k\0\0\0en";
      static const png_byte it_notransnul[] = "k\0\0\0en\0tr";
      static const png_byte it_zempty[] = "k\0\1\0\0\0";
      static const png_byte it_short[] = "k\0\0";
      png_byte izbuf[128];
      uLongf izlen = sizeof izbuf - 16U;

      if (!run_chunk_case("iTXt plain", "iTXt", it_plain, 20, 1,
              check_itxt_plain))
         fails++;
      if (!run_chunk_case("iTXt empty text", "iTXt", it_empty, 16, 1,
              check_itxt_empty))
         fails++;

      memcpy(izbuf, "Desc\0\1\0en\0Title\0", 16);
      if (compress2(izbuf + 16, &izlen, (const Bytef *)"Compressed iTXt", 15,
              Z_DEFAULT_COMPRESSION) != Z_OK)
      {
         fprintf(stderr, "FAIL iTXt compress2\n");
         fails++;
      }
      else if (!run_chunk_case("iTXt compressed", "iTXt", izbuf,
                   16U + (size_t)izlen, 1, check_itxt_z))
         fails++;

      if (!run_chunk_case("iTXt bad flag", "iTXt", it_badflag, 6, 0,
              check_no_text))
         fails++;
      if (!run_chunk_case("iTXt bad method", "iTXt", it_badmeth, 7, 0,
              check_no_text))
         fails++;
      if (!run_chunk_case("iTXt missing lang NUL", "iTXt", it_nolangnul, 6, 0,
              check_no_text))
         fails++;
      if (!run_chunk_case("iTXt missing trans NUL", "iTXt", it_notransnul, 9,
              0, check_no_text))
         fails++;
      if (!run_chunk_case("iTXt compressed empty", "iTXt", it_zempty, 6, 0,
              check_no_text))
         fails++;
      if (!run_chunk_case("iTXt truncated flags", "iTXt", it_short, 3, 0,
              check_no_text))
         fails++;
   }
#endif

#ifdef PNG_READ_pCAL_SUPPORTED
   {
      static const png_byte p_ok[] = {
         'C', 'a', 'l', 0,
         0, 0, 0, 0,       /* X0 = 0 */
         0, 0, 0, 100,     /* X1 = 100 */
         0,                /* PNG_EQUATION_LINEAR */
         2,                /* nparams = 2 */
         'm', 0,           /* units */
         '0', '.', '0', 0, /* param 0 */
         '1', '.', '5'     /* param 1 (EOF-terminated) */
      };
      static const png_byte p_nonul[] = "CalNoNul";
      static const png_byte p_trunc_hdr[] = {
         'C', 0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 2, 'm'
      };
      static const png_byte p_nounitnul[] = {
         'C', 0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 2, 'm', 'm', 'm'
      };
      static const png_byte p_oneparam[] = {
         'C', 0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 2, 'm', 0, '0', '.', '0'
      };
      static const png_byte p_manyparams[] = {
         'C', 0, 0, 0, 0, 0, 0, 0, 0, 100, 99, 255, 'm', 0, '1'
      };

      if (!run_chunk_case("pCAL valid", "pCAL", p_ok, sizeof p_ok, 1,
              check_pcal_valid))
         fails++;
      if (!run_chunk_case("pCAL no NUL", "pCAL", p_nonul, 8, 0,
              check_no_pcal))
         fails++;
      if (!run_chunk_case("pCAL trunc header", "pCAL", p_trunc_hdr,
              sizeof p_trunc_hdr, 0, check_no_pcal))
         fails++;
      if (!run_chunk_case("pCAL missing units NUL", "pCAL", p_nounitnul,
              sizeof p_nounitnul, 0, check_no_pcal))
         fails++;
      if (!run_chunk_case("pCAL missing param NUL", "pCAL", p_oneparam,
              sizeof p_oneparam, 0, check_no_pcal))
         fails++;
      if (!run_chunk_case("pCAL 255 params truncated", "pCAL", p_manyparams,
              sizeof p_manyparams, 0, check_no_pcal))
         fails++;
   }
#endif

#ifdef PNG_READ_sCAL_SUPPORTED
   {
      static const png_byte s_ok[] = {
         1, '1', '.', '5', 0, '2', '.', '2', '5'
      };
      static const png_byte s_badunit[] = { 3, '1', 0, '2' };
      static const png_byte s_nonul[] = { 1, '1', '.', '5' };
      static const png_byte s_badw[] = { 1, '1', 'x', 0, '2' };
      static const png_byte s_neg[] = { 1, '1', 0, '-', '2' };
      static const png_byte s_one[] = { 1 };

      if (!run_chunk_case("sCAL valid", "sCAL", s_ok, sizeof s_ok, 1,
              check_scal_valid))
         fails++;
      if (!run_chunk_case("sCAL bad unit", "sCAL", s_badunit,
              sizeof s_badunit, 0, check_no_scal))
         fails++;
      if (!run_chunk_case("sCAL missing NUL", "sCAL", s_nonul, sizeof s_nonul,
              0, check_no_scal))
         fails++;
      if (!run_chunk_case("sCAL bad width", "sCAL", s_badw, sizeof s_badw, 0,
              check_no_scal))
         fails++;
      if (!run_chunk_case("sCAL non-positive height", "sCAL", s_neg,
              sizeof s_neg, 0, check_no_scal))
         fails++;
      if (!run_chunk_case("sCAL unit only", "sCAL", s_one, sizeof s_one, 0,
              check_no_scal))
         fails++;
   }
#endif

#ifdef PNG_READ_sPLT_SUPPORTED
   {
      static const png_byte sp8_ok[] = {
         'p', 'a', 'l', '8', 0, 8,
         10, 20, 30, 255, 0, 7,
         40, 50, 60, 128, 0, 9
      };
      static const png_byte sp16_ok[] = {
         'p', 'a', 'l', '1', '6', 0, 16,
         0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xff, 0xff, 0x00, 0x42
      };
      static const png_byte sp_nonul[] = { 'a', 'b', 'c' };
      static const png_byte sp_nodepth[] = { 'a', 0 };
      static const png_byte sp_noentries[] = { 'a', 0, 8 };
      static const png_byte sp_badlen8[] = { 'a', 0, 8, 1, 2, 3, 4, 5 };
      static const png_byte sp_badlen16[] = {
         'a', 0, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9
      };

      if (!run_chunk_case("sPLT 8-bit valid", "sPLT", sp8_ok, sizeof sp8_ok,
              1, check_splt_8))
         fails++;
      if (!run_chunk_case("sPLT 16-bit valid", "sPLT", sp16_ok,
              sizeof sp16_ok, 1, check_splt_16))
         fails++;
      if (!run_chunk_case("sPLT no NUL", "sPLT", sp_nonul, sizeof sp_nonul,
              0, check_no_splt))
         fails++;
      if (!run_chunk_case("sPLT missing depth", "sPLT", sp_nodepth,
              sizeof sp_nodepth, 0, check_no_splt))
         fails++;
      if (!run_chunk_case("sPLT zero entries", "sPLT", sp_noentries,
              sizeof sp_noentries, 0, check_no_splt))
         fails++;
      if (!run_chunk_case("sPLT bad 8-bit length", "sPLT", sp_badlen8,
              sizeof sp_badlen8, 0, check_no_splt))
         fails++;
      if (!run_chunk_case("sPLT bad 16-bit length", "sPLT", sp_badlen16,
              sizeof sp_badlen16, 0, check_no_splt))
         fails++;
   }
#endif

#ifdef PNG_READ_eXIf_SUPPORTED
   {
      static const png_byte ex_le[] = { 'I', 'I', 42, 0, 8, 0, 0, 0 };
      static const png_byte ex_short[] = { 'I', 'I', 42 };
      static const png_byte ex_bad[] = { 'A', 'B', 'C', 'D' };

      if (!run_chunk_case("eXIf valid LE", "eXIf", ex_le, sizeof ex_le, 1,
              check_exif_le))
         fails++;
      if (!run_chunk_case("eXIf 3 bytes", "eXIf", ex_short, sizeof ex_short,
              0, check_no_exif))
         fails++;
      if (!run_chunk_case("eXIf bad BOM", "eXIf", ex_bad, sizeof ex_bad, 0,
              check_no_exif))
         fails++;
   }
#endif

#ifdef PNG_READ_iCCP_SUPPORTED
   {
      png_byte ic_longkw[100];
      png_byte ic_badcomp[32];
      static const png_byte ic_short[] = { 'i', 'c', 0, 0 };

      memset(ic_longkw, 'a', sizeof ic_longkw);
      memset(ic_badcomp, 0, sizeof ic_badcomp);
      ic_badcomp[0] = 'i';
      ic_badcomp[1] = 'c';
      ic_badcomp[2] = 0;
      ic_badcomp[3] = 1; /* invalid compression method */

      if (!run_chunk_case("iCCP too short", "iCCP", ic_short,
              sizeof ic_short, 0, check_no_iccp))
         fails++;
      if (!run_chunk_case("iCCP 80+ byte kw", "iCCP", ic_longkw,
              sizeof ic_longkw, 0, check_no_iccp))
         fails++;
      if (!run_chunk_case("iCCP bad comp method", "iCCP", ic_badcomp,
              sizeof ic_badcomp, 0, check_no_iccp))
         fails++;
   }
#endif

   if (fails != 0)
   {
      fprintf(stderr, "pngchunkread: %d failure(s)\n", fails);
      return 1;
   }

   printf("pngchunkread: all tests passed\n");
   return 0;
}

#else
int
main(void)
{
   fprintf(stderr, "pngchunkread: skipped (required features disabled)\n");
   return SKIP;
}
#endif
