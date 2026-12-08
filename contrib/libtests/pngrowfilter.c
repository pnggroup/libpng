/* pngrowfilter.c
 *
 * Copyright (c) 2026 Omar Habra of Apex Security Research
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 *
 * Regression test for PNG row unfiltering across pixel strides (bpp 1, 2, 3,
 * 4, 6, 8), all five PNG filter methods (None, Sub, Up, Avg, Paeth, plus
 * adaptive mixed filters), non-interlaced and Adam7 interlaced images, and
 * both sequential and progressive readers.
 *
 * Specifically exercises unaligned width/stride boundaries (including bpp = 3
 * and bpp = 4 rows across 1..65 pixel widths) so SIMD filter backends (such
 * as arm/filter_neon_intrinsics.c) are verified for exact byte-for-byte
 * reconstruction and absence of undefined behavior under UBSan/ASan.
 */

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

#if defined(PNG_SEQUENTIAL_READ_SUPPORTED) && defined(PNG_WRITE_SUPPORTED) && \
    defined(PNG_WRITE_FILTER_SUPPORTED)

typedef struct
{
   png_byte *data;
   size_t size;
   size_t capacity;
   size_t read_pos;
} mem_stream;

static void
mem_write_fn(png_struct *png_ptr, png_byte *data, size_t length)
{
   mem_stream *s = (mem_stream *)png_get_io_ptr(png_ptr);

   if (length > s->capacity - s->size)
   {
      size_t next_cap = s->capacity == 0 ? 4096U : s->capacity;
      png_byte *next_buf;

      while (next_cap - s->size < length)
      {
         if (next_cap > ((size_t)-1) / 2U)
            png_error(png_ptr, "pngrowfilter: buffer overflow");
         next_cap *= 2U;
      }

      next_buf = (png_byte *)realloc(s->data, next_cap);
      if (next_buf == NULL)
         png_error(png_ptr, "pngrowfilter: out of memory");

      s->data = next_buf;
      s->capacity = next_cap;
   }

   memcpy(s->data + s->size, data, length);
   s->size += length;
}

static void
mem_flush_fn(png_struct *png_ptr)
{
   (void)png_ptr;
}

static void
mem_read_fn(png_struct *png_ptr, png_byte *data, size_t length)
{
   mem_stream *s = (mem_stream *)png_get_io_ptr(png_ptr);

   if (length > s->size - s->read_pos)
      png_error(png_ptr, "pngrowfilter: unexpected EOF");

   memcpy(data, s->data + s->read_pos, length);
   s->read_pos += length;
}

/* Fill an image buffer with deterministic high-entropy bytes and boundary
 * values (0x00, 0x01, 0x7f, 0x80, 0xfe, 0xff) that exercise Paeth predictor
 * ties, Avg half-sum rounding, and modular 8-bit wraparound.
 */
static void
fill_pattern(png_byte *buf, png_uint_32 width, png_uint_32 height,
    size_t rowbytes, png_uint_32 seed)
{
   static const png_byte edge_vals[8] = {
      0x00U, 0x01U, 0x7fU, 0x80U, 0xfeU, 0xffU, 0x55U, 0xaaU
   };
   png_uint_32 y;
   size_t x;
   png_uint_32 state = (png_uint_32)(seed ^ 0x9e3779b9UL);

   for (y = 0; y < height; ++y)
   {
      png_byte *row = buf + (size_t)y * rowbytes;

      for (x = 0; x < rowbytes; ++x)
      {
         state = (png_uint_32)(state * 1664525UL + 1013904223UL);
         if ((y == 0 || y == 1) && (x & 3U) == 0)
            row[x] = edge_vals[(x + y + seed) & 7U];
         else if (y == 2 && (x & 1U) == 0)
            row[x] = (png_byte)((x * 37U + width * 13U) & 0xffU);
         else
            row[x] = (png_byte)((state >> 24) & 0xffU);
      }
   }
}

static int
encode_png(mem_stream *out, const png_byte *pixels, png_uint_32 width,
    png_uint_32 height, int bit_depth, int color_type, int interlace_type,
    int filter_mask, size_t rowbytes)
{
   png_struct *png_ptr;
   png_info *info_ptr;
   png_byte **rows = NULL;
   png_uint_32 y;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   rows = (png_byte **)malloc((size_t)height * sizeof(png_byte *));
   if (rows == NULL)
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   for (y = 0; y < height; ++y)
      rows[y] = (png_byte *)(pixels + (size_t)y * rowbytes);

   if (setjmp(png_jmpbuf(png_ptr)) != 0)
   {
      free(rows);
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   png_set_write_fn(png_ptr, out, mem_write_fn, mem_flush_fn);
   png_set_IHDR(png_ptr, info_ptr, width, height, bit_depth, color_type,
       interlace_type, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
   png_set_filter(png_ptr, PNG_FILTER_TYPE_BASE, filter_mask);
   png_write_info(png_ptr, info_ptr);
   png_write_image(png_ptr, rows);
   png_write_end(png_ptr, NULL);

   free(rows);
   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}

static int
decode_sequential(mem_stream *in, png_byte *out_pixels, png_uint_32 width,
    png_uint_32 height, size_t rowbytes)
{
   png_struct *png_ptr;
   png_info *info_ptr;
   png_byte **rows = NULL;
   png_uint_32 got_w, got_h, y;
   int got_depth, got_color;

   in->read_pos = 0;

   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      return 1;
   }

   rows = (png_byte **)malloc((size_t)height * sizeof(png_byte *));
   if (rows == NULL)
   {
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   for (y = 0; y < height; ++y)
      rows[y] = out_pixels + (size_t)y * rowbytes;

   if (setjmp(png_jmpbuf(png_ptr)) != 0)
   {
      free(rows);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   png_set_read_fn(png_ptr, in, mem_read_fn);
   png_read_info(png_ptr, info_ptr);
   png_get_IHDR(png_ptr, info_ptr, &got_w, &got_h, &got_depth, &got_color,
       NULL, NULL, NULL);

   if (got_w != width || got_h != height ||
       png_get_rowbytes(png_ptr, info_ptr) != rowbytes)
   {
      free(rows);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   png_read_image(png_ptr, rows);
   png_read_end(png_ptr, NULL);

   free(rows);
   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
   return 0;
}

#ifdef PNG_PROGRESSIVE_READ_SUPPORTED
typedef struct
{
   png_byte *pixels;
   png_uint_32 height;
   size_t rowbytes;
   int done;
} prog_state;

static void
prog_info_fn(png_struct *png_ptr, png_info *info_ptr)
{
#ifdef PNG_READ_INTERLACING_SUPPORTED
   (void)png_set_interlace_handling(png_ptr);
#endif
   png_read_update_info(png_ptr, info_ptr);
}

static void
prog_row_fn(png_struct *png_ptr, png_byte *new_row, png_uint_32 row_num,
    int pass)
{
   prog_state *st = (prog_state *)png_get_progressive_ptr(png_ptr);

   (void)pass;
   if (new_row != NULL && row_num < st->height)
      png_progressive_combine_row(png_ptr,
          st->pixels + (size_t)row_num * st->rowbytes, new_row);
}

static void
prog_end_fn(png_struct *png_ptr, png_info *info_ptr)
{
   prog_state *st = (prog_state *)png_get_progressive_ptr(png_ptr);

   (void)info_ptr;
   st->done = 1;
}

static int
decode_progressive(const mem_stream *in, png_byte *out_pixels,
    png_uint_32 height, size_t rowbytes)
{
   png_struct *png_ptr;
   png_info *info_ptr;
   prog_state st;

   st.pixels = out_pixels;
   st.height = height;
   st.rowbytes = rowbytes;
   st.done = 0;

   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)) != 0)
   {
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   png_set_progressive_read_fn(png_ptr, &st, prog_info_fn, prog_row_fn,
       prog_end_fn);

   {
      size_t pos = 0;

      while (pos < in->size)
      {
         size_t chunk = in->size - pos;
         if (chunk > 64U)
            chunk = 64U;
         png_process_data(png_ptr, info_ptr, in->data + pos, chunk);
         pos += chunk;
      }
   }

   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
   return st.done ? 0 : 1;
}
#endif /* PNG_PROGRESSIVE_READ_SUPPORTED */

typedef struct
{
   const char *name;
   int color_type;
   int bit_depth;
   size_t bpp;
} format_case;

typedef struct
{
   const char *name;
   int mask;
} filter_case;

static int
run_case(const format_case *fmt, const filter_case *flt, png_uint_32 width,
    png_uint_32 height, int interlace_type, png_uint_32 seed)
{
   size_t rowbytes = (size_t)width * fmt->bpp;
   size_t img_bytes = rowbytes * (size_t)height;
   png_byte *orig = NULL;
   png_byte *decoded = NULL;
   mem_stream stream;
   int rc = 0;

   stream.data = NULL;
   stream.size = 0;
   stream.capacity = 0;
   stream.read_pos = 0;

   orig = (png_byte *)malloc(img_bytes);
   decoded = (png_byte *)malloc(img_bytes);
   if (orig == NULL || decoded == NULL)
   {
      fprintf(stderr, "pngrowfilter: OOM for %ux%u\n",
          (unsigned int)width, (unsigned int)height);
      free(orig);
      free(decoded);
      return 1;
   }

   fill_pattern(orig, width, height, rowbytes, seed);

   if (encode_png(&stream, orig, width, height, fmt->bit_depth,
       fmt->color_type, interlace_type, flt->mask, rowbytes) != 0)
   {
      fprintf(stderr, "pngrowfilter: encode failed (%s, %s, %ux%u, il=%d)\n",
          fmt->name, flt->name, (unsigned int)width, (unsigned int)height,
          interlace_type);
      rc = 1;
   }

   if (rc == 0)
   {
      memset(decoded, 0xa5, img_bytes);
      if (decode_sequential(&stream, decoded, width, height, rowbytes) != 0 ||
          memcmp(orig, decoded, img_bytes) != 0)
      {
         fprintf(stderr,
             "pngrowfilter: sequential mismatch (%s, %s, %ux%u, il=%d)\n",
             fmt->name, flt->name, (unsigned int)width, (unsigned int)height,
             interlace_type);
         rc = 1;
      }
   }

#ifdef PNG_PROGRESSIVE_READ_SUPPORTED
   if (rc == 0)
   {
      memset(decoded, 0x5a, img_bytes);
      if (decode_progressive(&stream, decoded, height, rowbytes) != 0 ||
          memcmp(orig, decoded, img_bytes) != 0)
      {
         fprintf(stderr,
             "pngrowfilter: progressive mismatch (%s, %s, %ux%u, il=%d)\n",
             fmt->name, flt->name, (unsigned int)width, (unsigned int)height,
             interlace_type);
         rc = 1;
      }
   }
#endif

   free(stream.data);
   free(orig);
   free(decoded);
   return rc;
}

int
main(void)
{
   static const format_case formats[] = {
      { "gray8",  PNG_COLOR_TYPE_GRAY,       8, 1U },
      { "ga8",    PNG_COLOR_TYPE_GRAY_ALPHA, 8, 2U },
      { "rgb8",   PNG_COLOR_TYPE_RGB,        8, 3U },
      { "rgba8",  PNG_COLOR_TYPE_RGB_ALPHA,  8, 4U },
#ifdef PNG_WRITE_16BIT_SUPPORTED
      { "rgb16",  PNG_COLOR_TYPE_RGB,       16, 6U },
      { "rgba16", PNG_COLOR_TYPE_RGB_ALPHA, 16, 8U }
#endif
   };
   static const filter_case filters[] = {
      { "none",  PNG_FILTER_NONE },
      { "sub",   PNG_FILTER_SUB },
      { "up",    PNG_FILTER_UP },
      { "avg",   PNG_FILTER_AVG },
      { "paeth", PNG_FILTER_PAETH },
      { "all",   PNG_ALL_FILTERS }
   };
   static const png_uint_32 widths[] = {
      1U, 2U, 3U, 4U, 5U, 7U, 8U, 9U, 11U, 12U, 13U,
      15U, 16U, 17U, 23U, 24U, 25U, 31U, 32U, 33U, 63U, 64U, 65U
   };
   static const int interlaces[] = {
      PNG_INTERLACE_NONE
#if defined(PNG_READ_INTERLACING_SUPPORTED) && \
    defined(PNG_WRITE_INTERLACING_SUPPORTED)
      , PNG_INTERLACE_ADAM7
#endif
   };
   size_t fi, li, wi, ii;
   png_uint_32 seed = 1U;
   unsigned long passed = 0UL;

   for (fi = 0; fi < sizeof(formats) / sizeof(formats[0]); ++fi)
   {
      for (li = 0; li < sizeof(filters) / sizeof(filters[0]); ++li)
      {
         for (wi = 0; wi < sizeof(widths) / sizeof(widths[0]); ++wi)
         {
            for (ii = 0; ii < sizeof(interlaces) / sizeof(interlaces[0]); ++ii)
            {
               if (run_case(&formats[fi], &filters[li], widths[wi], 9U,
                   interlaces[ii], seed++) != 0)
                  return 1;
               ++passed;
            }
         }
      }
   }

   printf("PASS: pngrowfilter (%lu cases verified)\n", passed);
   return 0;
}

#else
int
main(void)
{
   fprintf(stderr,
       "pngrowfilter: sequential read or write filter support disabled\n");
   return 77;
}
#endif
