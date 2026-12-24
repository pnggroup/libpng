/* pngchunkwrite.c
 *
 * Copyright (c) 2026 Anthony Reffelt
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 *
 * Adversarial and roundtrip tests for bounded variable-length chunk writers
 * in pngwutil.c.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Internal declarations and the png_info layout, used to drive
 * png_write_sPLT with inputs that png_set_sPLT refuses to store.
 */
#include "../../pngpriv.h"

#if defined(HAVE_CONFIG_H) && !defined(PNG_NO_CONFIG_H)
#  include <config.h>
#endif

#ifdef PNG_FREESTANDING_TESTS
#  include <png.h>
#else
#  include "../../png.h"
#endif


#if defined(PNG_WRITE_SUPPORTED) && defined(PNG_READ_SUPPORTED) && \
    defined(PNG_SETJMP_SUPPORTED)

typedef struct
{
   png_byte *data;
   size_t size;
   size_t cap;
   size_t fail_after;
   int fail_enabled;
} mem_buf;

typedef struct
{
   const png_byte *data;
   size_t size;
   size_t pos;
} mem_reader;

typedef struct
{
   size_t live_allocs;
   size_t total_allocs;
} alloc_tracker;

static png_voidp
track_malloc(png_structp png_ptr, png_alloc_size_t size)
{
   alloc_tracker *t = (alloc_tracker *)png_get_mem_ptr(png_ptr);
   void *p = malloc((size_t)size);

   if (p != NULL && t != NULL)
   {
      t->live_allocs++;
      t->total_allocs++;
   }
   return p;
}

static void
track_free(png_structp png_ptr, png_voidp ptr)
{
   alloc_tracker *t = (alloc_tracker *)png_get_mem_ptr(png_ptr);

   if (ptr != NULL && t != NULL && t->live_allocs > 0)
      t->live_allocs--;
   free(ptr);
}

static void
mem_write_fn(png_structp png_ptr, png_bytep data, size_t length)
{
   mem_buf *mb = (mem_buf *)png_get_io_ptr(png_ptr);

   if (mb->fail_enabled && mb->size + length > mb->fail_after)
      png_error(png_ptr, "simulated write I/O error");

   if (mb->size + length > mb->cap)
   {
      size_t new_cap = mb->cap == 0 ? 1024 : mb->cap * 2;
      png_byte *next;

      while (new_cap < mb->size + length)
         new_cap *= 2;
      next = (png_byte *)realloc(mb->data, new_cap);
      if (next == NULL)
         png_error(png_ptr, "OOM in mem_write_fn");
      mb->data = next;
      mb->cap = new_cap;
   }

   memcpy(mb->data + mb->size, data, length);
   mb->size += length;
}

static void
mem_flush_fn(png_structp png_ptr)
{
   (void)png_ptr;
}

static void
mem_read_fn(png_structp png_ptr, png_bytep data, size_t length)
{
   mem_reader *mr = (mem_reader *)png_get_io_ptr(png_ptr);

   if (length > mr->size - mr->pos)
      png_error(png_ptr, "unexpected EOF in mem_read_fn");
   memcpy(data, mr->data + mr->pos, length);
   mr->pos += length;
}

static void
quiet_warning(png_structp png_ptr, png_const_charp msg)
{
   (void)png_ptr;
   (void)msg;
}

static void
quiet_error(png_structp png_ptr, png_const_charp msg)
{
   (void)msg;
   longjmp(png_jmpbuf(png_ptr), 1);
}

static int warning_count;
static char last_warning[128];

static void
count_warning(png_structp png_ptr, png_const_charp msg)
{
   (void)png_ptr;
   warning_count++;
   strncpy(last_warning, msg, sizeof last_warning - 1);
   last_warning[sizeof last_warning - 1] = '\0';
}

static char *
exact_strdup(const char *s)
{
   size_t len = strlen(s) + 1;
   char *p = (char *)malloc(len);

   if (p != NULL)
      memcpy(p, s, len);
   return p;
}

static png_byte *
exact_alloc(const png_byte *src, size_t n)
{
   png_byte *p = (png_byte *)malloc(n > 0 ? n : 1);

   if (p != NULL && n > 0 && src != NULL)
      memcpy(p, src, n);
   return p;
}

static png_uint_32
read_be32(const png_byte *p)
{
   return ((png_uint_32)p[0] << 24) | ((png_uint_32)p[1] << 16) |
       ((png_uint_32)p[2] << 8) | (png_uint_32)p[3];
}

static png_uint_32
calc_crc32(const png_byte *data, size_t len)
{
   png_uint_32 crc = 0xffffffffU;
   size_t i;

   for (i = 0; i < len; i++)
   {
      int b;

      crc ^= (png_uint_32)data[i];
      for (b = 0; b < 8; b++)
      {
         if (crc & 1U)
            crc = (crc >> 1) ^ 0xedb88320U;
         else
            crc >>= 1;
      }
   }
   return crc ^ 0xffffffffU;
}

/* Verify every chunk in a written PNG buffer has valid length <= 2^31-1,
 * exact framing to EOF, valid CRC32, and locate a requested chunk type.
 */
static int
verify_png_wire(const mem_buf *mb, const char *want_type,
    size_t *out_offset, png_uint_32 *out_len)
{
   static const png_byte sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
   size_t pos = 8;
   int found = 0;
   int saw_iend = 0;

   if (mb->size < 8 || memcmp(mb->data, sig, 8) != 0)
   {
      fprintf(stderr, "pngchunkwrite: bad PNG signature\n");
      return 1;
   }

   while (pos < mb->size)
   {
      png_uint_32 clen, wire_crc, expect_crc;

      if (mb->size - pos < 12)
      {
         fprintf(stderr, "pngchunkwrite: truncated chunk header\n");
         return 1;
      }

      clen = read_be32(mb->data + pos);
      if (clen > 0x7fffffffU)
      {
         fprintf(stderr, "pngchunkwrite: chunk length exceeds 2^31-1\n");
         return 1;
      }

      if ((size_t)clen > mb->size - pos - 12)
      {
         fprintf(stderr, "pngchunkwrite: chunk length overruns buffer\n");
         return 1;
      }

      expect_crc = calc_crc32(mb->data + pos + 4, (size_t)clen + 4);
      wire_crc = read_be32(mb->data + pos + 8 + clen);
      if (wire_crc != expect_crc)
      {
         fprintf(stderr, "pngchunkwrite: CRC mismatch on %.4s\n",
             (const char *)(mb->data + pos + 4));
         return 1;
      }

      if (want_type != NULL &&
          memcmp(mb->data + pos + 4, want_type, 4) == 0 && !found)
      {
         found = 1;
         if (out_offset != NULL)
            *out_offset = pos + 8;
         if (out_len != NULL)
            *out_len = clen;
      }

      if (memcmp(mb->data + pos + 4, "IEND", 4) == 0)
         saw_iend = 1;

      pos += 12 + (size_t)clen;
   }

   if (!saw_iend)
   {
      fprintf(stderr, "pngchunkwrite: missing IEND\n");
      return 1;
   }

   if (want_type != NULL && !found)
   {
      fprintf(stderr, "pngchunkwrite: missing expected chunk %s\n", want_type);
      return 1;
   }

   return 0;
}

static int
verify_png_readback(const mem_buf *mb)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_reader mr;
   png_byte row[16];

   mr.data = mb->data;
   mr.size = mb->size;
   mr.pos = 0;

   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   png_set_read_fn(png_ptr, &mr, mem_read_fn);
   png_read_info(png_ptr, info_ptr);
   png_read_row(png_ptr, row, NULL);
   png_read_end(png_ptr, info_ptr);
   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
   return 0;
}

static int
test_plte_and_hist(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   png_color *pal;
   png_uint_16 *hist;
   png_byte row[1] = {0};
   size_t off = 0;
   png_uint_32 clen = 0;
   int i;

   memset(&mb, 0, sizeof mb);
   pal = (png_color *)malloc(4 * sizeof(png_color));
   hist = (png_uint_16 *)malloc(4 * sizeof(png_uint_16));
   if (pal == NULL || hist == NULL)
   {
      free(pal);
      free(hist);
      return 1;
   }

   for (i = 0; i < 4; i++)
   {
      pal[i].red = (png_byte)(i * 40);
      pal[i].green = (png_byte)(i * 50);
      pal[i].blue = (png_byte)(i * 60);
      hist[i] = (png_uint_16)(100 + i * 25);
   }

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      free(pal);
      free(hist);
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_PALETTE,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_PLTE(png_ptr, info_ptr, pal, 4);
#ifdef PNG_WRITE_hIST_SUPPORTED
   png_set_hIST(png_ptr, info_ptr, hist);
#endif
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   free(pal);
   free(hist);

   if (verify_png_wire(&mb, "PLTE", &off, &clen) != 0 || clen != 12)
   {
      free(mb.data);
      return 1;
   }
#ifdef PNG_WRITE_hIST_SUPPORTED
   if (verify_png_wire(&mb, "hIST", &off, &clen) != 0 || clen != 8)
   {
      free(mb.data);
      return 1;
   }
#endif
   if (verify_png_readback(&mb) != 0)
   {
      free(mb.data);
      return 1;
   }

   free(mb.data);
   return 0;
}

#ifdef PNG_WRITE_iCCP_SUPPORTED
static int
test_iccp_writer(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   png_byte *prof;
   char *name;
   png_byte row[3] = {10, 20, 30};
   png_uint_32 clen = 0;

   memset(&mb, 0, sizeof mb);
   prof = (png_byte *)calloc(132, 1);
   name = exact_strdup("TestICCProfile");
   if (prof == NULL || name == NULL)
   {
      free(prof);
      free(name);
      return 1;
   }

   /* Minimal valid ICC header: length=132, version=2.0, RGB/XYZ, acsp */
   prof[3] = 132;
   prof[8] = 2;
   memcpy(prof + 12, "mntrRGB XYZ ", 12);
   memcpy(prof + 36, "acsp", 4);
   /* D50 illuminant */
   prof[68] = 0; prof[69] = 0; prof[70] = 0xf6; prof[71] = 0xd6;
   prof[72] = 0; prof[73] = 1; prof[74] = 0; prof[75] = 0;
   prof[76] = 0; prof[77] = 0; prof[78] = 0xd3; prof[79] = 0x2d;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      free(prof);
      free(name);
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_iCCP(png_ptr, info_ptr, name, PNG_COMPRESSION_TYPE_BASE, prof, 132);
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   free(prof);
   free(name);

   if (verify_png_wire(&mb, "iCCP", NULL, &clen) != 0 || clen < 17)
   {
      free(mb.data);
      return 1;
   }
   if (verify_png_readback(&mb) != 0)
   {
      free(mb.data);
      return 1;
   }

   free(mb.data);
   return 0;
}
#endif

#ifdef PNG_WRITE_sPLT_SUPPORTED
static int
test_splt_writer(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   png_sPLT_t sp[2];
   png_sPLT_entry *e8;
   png_sPLT_entry *e16;
   png_byte row[3] = {1, 2, 3};
   size_t off = 0;
   png_uint_32 clen = 0;

   memset(&mb, 0, sizeof mb);
   e8 = (png_sPLT_entry *)malloc(2 * sizeof(png_sPLT_entry));
   e16 = (png_sPLT_entry *)malloc(2 * sizeof(png_sPLT_entry));
   if (e8 == NULL || e16 == NULL)
   {
      free(e8);
      free(e16);
      return 1;
   }

   e8[0].red = 10; e8[0].green = 20; e8[0].blue = 30;
   e8[0].alpha = 255; e8[0].frequency = 5;
   e8[1].red = 40; e8[1].green = 50; e8[1].blue = 60;
   e8[1].alpha = 128; e8[1].frequency = 12;

   e16[0].red = 1000; e16[0].green = 2000; e16[0].blue = 3000;
   e16[0].alpha = 65535; e16[0].frequency = 7;
   e16[1].red = 4000; e16[1].green = 5000; e16[1].blue = 6000;
   e16[1].alpha = 32768; e16[1].frequency = 9;

   sp[0].name = exact_strdup("pal8");
   sp[0].depth = 8;
   sp[0].entries = e8;
   sp[0].nentries = 2;

   sp[1].name = exact_strdup("pal16");
   sp[1].depth = 16;
   sp[1].entries = e16;
   sp[1].nentries = 2;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      free(sp[0].name);
      free(sp[1].name);
      free(e8);
      free(e16);
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_sPLT(png_ptr, info_ptr, sp, 2);
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   free(sp[0].name);
   free(sp[1].name);
   free(e8);
   free(e16);

   /* First sPLT: "pal8\0" (5) + depth (1) + 2 * 6 = 18 */
   if (verify_png_wire(&mb, "sPLT", &off, &clen) != 0 || clen != 18)
   {
      free(mb.data);
      return 1;
   }
   if (verify_png_readback(&mb) != 0)
   {
      free(mb.data);
      return 1;
   }

   free(mb.data);
   return 0;
}
#endif

#ifdef PNG_WRITE_eXIf_SUPPORTED
static int
test_exif_writer(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   png_byte raw[6] = {'M', 'M', 0, 42, 0, 0};
   png_byte *exif;
   png_byte row[3] = {7, 8, 9};
   size_t off = 0;
   png_uint_32 clen = 0;

   memset(&mb, 0, sizeof mb);
   exif = exact_alloc(raw, sizeof raw);
   if (exif == NULL)
      return 1;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      free(exif);
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_eXIf_1(png_ptr, info_ptr, (png_uint_32)sizeof raw, exif);
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   free(exif);

   if (verify_png_wire(&mb, "eXIf", &off, &clen) != 0 || clen != 6 ||
       memcmp(mb.data + off, raw, 6) != 0)
   {
      free(mb.data);
      return 1;
   }
   if (verify_png_readback(&mb) != 0)
   {
      free(mb.data);
      return 1;
   }

   free(mb.data);
   return 0;
}
#endif

#if defined(PNG_WRITE_tEXt_SUPPORTED) && defined(PNG_WRITE_zTXt_SUPPORTED) && \
    defined(PNG_WRITE_iTXt_SUPPORTED)
static int
test_text_chunks(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   png_text txt[4];
   png_byte row[3] = {1, 2, 3};

   memset(&mb, 0, sizeof mb);
   memset(txt, 0, sizeof txt);

   txt[0].compression = PNG_TEXT_COMPRESSION_NONE;
   txt[0].key = exact_strdup("Title");
   txt[0].text = exact_strdup("Bounded Writer Test");

   txt[1].compression = PNG_TEXT_COMPRESSION_zTXt;
   txt[1].key = exact_strdup("Comment");
   txt[1].text = exact_strdup("Compressible repeated repeated repeated text");

   txt[2].compression = PNG_ITXT_COMPRESSION_NONE;
   txt[2].key = exact_strdup("Author");
   txt[2].lang = exact_strdup("en-US");
   txt[2].lang_key = exact_strdup("Author");
   txt[2].text = exact_strdup("Unit Test");

   txt[3].compression = PNG_ITXT_COMPRESSION_zTXt;
   txt[3].key = exact_strdup("Description");
   txt[3].lang = exact_strdup("en");
   txt[3].lang_key = exact_strdup("");
   txt[3].text = exact_strdup("Compressed iTXt payload payload payload");

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      int i;

      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      for (i = 0; i < 4; i++)
      {
         free(txt[i].key);
         free(txt[i].text);
         free(txt[i].lang);
         free(txt[i].lang_key);
      }
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_text(png_ptr, info_ptr, txt, 4);
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   {
      int i;

      for (i = 0; i < 4; i++)
      {
         free(txt[i].key);
         free(txt[i].text);
         free(txt[i].lang);
         free(txt[i].lang_key);
      }
   }

   if (verify_png_wire(&mb, "tEXt", NULL, NULL) != 0 ||
       verify_png_wire(&mb, "zTXt", NULL, NULL) != 0 ||
       verify_png_wire(&mb, "iTXt", NULL, NULL) != 0 ||
       verify_png_readback(&mb) != 0)
   {
      free(mb.data);
      return 1;
   }

   free(mb.data);
   return 0;
}
#endif

#ifdef PNG_WRITE_pCAL_SUPPORTED
static int
test_pcal_and_no_longjmp_leak(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   alloc_tracker tracker;
   char *purpose;
   char *units;
   char *params[3];
   png_byte row[3] = {5, 6, 7};
   png_uint_32 clen = 0;
   volatile int caught = 0;

   /* Part 1: valid pCAL roundtrip with 3 exact-heap parameters */
   memset(&mb, 0, sizeof mb);
   purpose = exact_strdup("Calib");
   units = exact_strdup("meters");
   params[0] = exact_strdup("0.0");
   params[1] = exact_strdup("1.5");
   params[2] = exact_strdup("2.25");

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      free(purpose);
      free(units);
      free(params[0]);
      free(params[1]);
      free(params[2]);
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_pCAL(png_ptr, info_ptr, purpose, -100, 1000,
       PNG_EQUATION_BASE_E, 3, units, params);
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   if (verify_png_wire(&mb, "pCAL", NULL, &clen) != 0 || clen != 35 ||
       verify_png_readback(&mb) != 0)
   {
      free(mb.data);
      free(purpose);
      free(units);
      free(params[0]);
      free(params[1]);
      free(params[2]);
      return 1;
   }
   free(mb.data);

   /* Part 2: simulate I/O error mid-pCAL write; prove zero leaked allocs */
   memset(&mb, 0, sizeof mb);
   memset(&tracker, 0, sizeof tracker);
   mb.fail_enabled = 1;
   mb.fail_after = 40; /* fails inside pCAL write after IHDR */

   png_ptr = png_create_write_struct_2(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning,
       &tracker, track_malloc, track_free);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      caught = 1;
   }
   else
   {
      png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
      png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
          PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
      png_set_pCAL(png_ptr, info_ptr, purpose, -100, 1000,
          PNG_EQUATION_BASE_E, 3, units, params);
      png_write_info(png_ptr, info_ptr);
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   free(mb.data);
   free(purpose);
   free(units);
   free(params[0]);
   free(params[1]);
   free(params[2]);

   if (!caught || tracker.live_allocs != 0)
   {
      fprintf(stderr,
          "pngchunkwrite: pCAL leak check failed (caught=%d live=%lu)\n",
          caught, (unsigned long)tracker.live_allocs);
      return 1;
   }

   return 0;
}
#endif

#ifdef PNG_WRITE_sCAL_SUPPORTED
static int
test_scal_long_writer(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   /* > 64 bytes total: previously hit fixed stack buffer limit in sCAL */
   char *w = exact_strdup("1.23456789012345678901234567890123456789e+00");
   char *h = exact_strdup("9.87654321098765432109876543210987654321e+00");
   png_byte row[3] = {1, 2, 3};
   png_uint_32 clen = 0;

   memset(&mb, 0, sizeof mb);
   if (w == NULL || h == NULL)
   {
      free(w);
      free(h);
      return 1;
   }

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      free(w);
      free(h);
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_sCAL_s(png_ptr, info_ptr, PNG_SCALE_METER, w, h);
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   if (verify_png_wire(&mb, "sCAL", NULL, &clen) != 0 ||
       clen != (png_uint_32)(1 + strlen(w) + 1 + strlen(h)) ||
       verify_png_readback(&mb) != 0)
   {
      free(mb.data);
      free(w);
      free(h);
      return 1;
   }

   free(mb.data);
   free(w);
   free(h);
   return 0;
}
#endif


#ifdef PNG_WRITE_sPLT_SUPPORTED
/* Write a 1x1 RGB PNG whose info holds one sPLT palette assembled directly,
 * bypassing png_set_sPLT (which rejects NULL entries and errors on a zero
 * entry count).  Returns 0 on success, 2 if the write longjmp'd.
 */
static int
write_direct_splt(png_sPLT_t *sp, mem_buf *mb)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_byte row[3] = {1, 2, 3};

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, count_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 2;
   }

   png_set_write_fn(png_ptr, mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   info_ptr->splt_palettes = sp;
   info_ptr->splt_palettes_num = 1;
   info_ptr->valid |= PNG_INFO_sPLT;
   png_write_info(png_ptr, info_ptr);
   info_ptr->splt_palettes = NULL;
   info_ptr->splt_palettes_num = 0;
   info_ptr->valid &= (png_uint_32)~PNG_INFO_sPLT;
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}

static int
chunk_present(const mem_buf *mb, const char *type)
{
   size_t pos = 8;

   while (pos + 12 <= mb->size)
   {
      png_uint_32 clen = read_be32(mb->data + pos);

      if (memcmp(mb->data + pos + 4, type, 4) == 0)
         return 1;
      pos += 12 + (size_t)clen;
   }
   return 0;
}

static int
test_splt_empty_and_invalid_depth(void)
{
   mem_buf mb;
   png_sPLT_t sp;
   png_uint_32 clen = 0;
   int rc;

   /* Part 1: zero entries with a NULL entries pointer must not form
    * NULL + 0 and must write a header-only sPLT chunk.
    */
   memset(&mb, 0, sizeof mb);
   memset(&sp, 0, sizeof sp);
   sp.name = exact_strdup("empty");
   sp.depth = 8;
   sp.entries = NULL;
   sp.nentries = 0;
   warning_count = 0;
   rc = write_direct_splt(&sp, &mb);
   free(sp.name);

   /* "empty\0" (6) + depth (1) */
   if (rc != 0 || verify_png_wire(&mb, "sPLT", NULL, &clen) != 0 || clen != 7)
   {
      fprintf(stderr, "pngchunkwrite: sPLT 0-entry write failed (rc=%d)\n", rc);
      free(mb.data);
      return 1;
   }
   free(mb.data);

   /* Part 2: a depth other than 8 or 16 warns and skips the chunk without
    * aborting the write.
    */
   memset(&mb, 0, sizeof mb);
   memset(&sp, 0, sizeof sp);
   sp.name = exact_strdup("odddepth");
   sp.depth = 4;
   sp.entries = NULL;
   sp.nentries = 0;
   warning_count = 0;
   last_warning[0] = '\0';
   rc = write_direct_splt(&sp, &mb);
   free(sp.name);

   if (rc != 0 || warning_count == 0 ||
       strstr(last_warning, "sPLT") == NULL ||
       verify_png_wire(&mb, NULL, NULL, NULL) != 0 ||
       chunk_present(&mb, "sPLT") ||
       verify_png_readback(&mb) != 0)
   {
      fprintf(stderr,
          "pngchunkwrite: sPLT invalid depth not skipped (rc=%d warns=%d)\n",
          rc, warning_count);
      free(mb.data);
      return 1;
   }
   free(mb.data);
   return 0;
}
#endif

#ifdef PNG_WRITE_eXIf_SUPPORTED
static int
test_exif_oversize_rejected(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   png_byte raw[6] = {'M', 'M', 0, 42, 0, 0};
   png_byte row[3] = {7, 8, 9};
   png_uint_32 got_len = 0;
   png_bytep got = NULL;
   int stored;

   memset(&mb, 0, sizeof mb);
   warning_count = 0;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, count_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);

   /* 0x80000000 exceeds PNG_UINT_31_MAX and must be rejected before any
    * copy; the length is never used to read from raw.
    */
   png_set_eXIf_1(png_ptr, info_ptr, 0x80000000U, raw);
   stored = png_get_eXIf_1(png_ptr, info_ptr, &got_len, &got) != 0;

   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   if (stored || warning_count == 0 ||
       verify_png_wire(&mb, NULL, NULL, NULL) != 0 ||
       chunk_present(&mb, "eXIf"))
   {
      fprintf(stderr,
          "pngchunkwrite: eXIf 0x80000000 not rejected (stored=%d warns=%d)\n",
          stored, warning_count);
      free(mb.data);
      return 1;
   }
   free(mb.data);
   return 0;
}
#endif

#ifdef PNG_WRITE_pCAL_SUPPORTED
static int
test_pcal_zero_params(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   mem_buf mb;
   char *purpose = exact_strdup("Calib");
   char *units = exact_strdup("meters");
   png_byte row[3] = {5, 6, 7};
   png_uint_32 clen = 0;

   memset(&mb, 0, sizeof mb);
   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, quiet_error, quiet_warning);
   info_ptr = png_create_info_struct(png_ptr);
   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      free(mb.data);
      free(purpose);
      free(units);
      return 1;
   }

   png_set_write_fn(png_ptr, &mb, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_RGB,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_pCAL(png_ptr, info_ptr, purpose, 0, 100, PNG_EQUATION_LINEAR, 0,
       units, NULL);
   png_write_info(png_ptr, info_ptr);
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   free(purpose);
   free(units);

   /* "Calib\0" (6) + X0, X1, type, nparams (10) + "meters" (6) = 22 */
   if (verify_png_wire(&mb, "pCAL", NULL, &clen) != 0 || clen != 22 ||
       verify_png_readback(&mb) != 0)
   {
      fprintf(stderr, "pngchunkwrite: pCAL 0-params failed (len=%lu)\n",
          (unsigned long)clen);
      free(mb.data);
      return 1;
   }
   free(mb.data);
   return 0;
}
#endif

int
main(void)
{
   int failures = 0;

   if (test_plte_and_hist() != 0)
   {
      fprintf(stderr, "FAIL: test_plte_and_hist\n");
      failures++;
   }
#ifdef PNG_WRITE_iCCP_SUPPORTED
   if (test_iccp_writer() != 0)
   {
      fprintf(stderr, "FAIL: test_iccp_writer\n");
      failures++;
   }
#endif
#ifdef PNG_WRITE_sPLT_SUPPORTED
   if (test_splt_writer() != 0)
   {
      fprintf(stderr, "FAIL: test_splt_writer\n");
      failures++;
   }
   if (test_splt_empty_and_invalid_depth() != 0)
   {
      fprintf(stderr, "FAIL: test_splt_empty_and_invalid_depth\n");
      failures++;
   }
#endif
#ifdef PNG_WRITE_eXIf_SUPPORTED
   if (test_exif_writer() != 0)
   {
      fprintf(stderr, "FAIL: test_exif_writer\n");
      failures++;
   }
   if (test_exif_oversize_rejected() != 0)
   {
      fprintf(stderr, "FAIL: test_exif_oversize_rejected\n");
      failures++;
   }
#endif
#if defined(PNG_WRITE_tEXt_SUPPORTED) && defined(PNG_WRITE_zTXt_SUPPORTED) && \
    defined(PNG_WRITE_iTXt_SUPPORTED)
   if (test_text_chunks() != 0)
   {
      fprintf(stderr, "FAIL: test_text_chunks\n");
      failures++;
   }
#endif
#ifdef PNG_WRITE_pCAL_SUPPORTED
   if (test_pcal_and_no_longjmp_leak() != 0)
   {
      fprintf(stderr, "FAIL: test_pcal_and_no_longjmp_leak\n");
      failures++;
   }
   if (test_pcal_zero_params() != 0)
   {
      fprintf(stderr, "FAIL: test_pcal_zero_params\n");
      failures++;
   }
#endif
#ifdef PNG_WRITE_sCAL_SUPPORTED
   if (test_scal_long_writer() != 0)
   {
      fprintf(stderr, "FAIL: test_scal_long_writer\n");
      failures++;
   }
#endif

   if (failures != 0)
   {
      fprintf(stderr, "pngchunkwrite: %d test(s) failed\n", failures);
      return 1;
   }

   printf("pngchunkwrite: PASS\n");
   return 0;
}

#else
int
main(void)
{
   printf("pngchunkwrite: SKIP (requires read/write/setjmp)\n");
   return 77;
}
#endif
