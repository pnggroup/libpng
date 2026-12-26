/* pngwritecheck.c - verify the writer's actual filtered bytes.
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 *
 * Write through the public API, inflate the IDAT stream, and compare
 * both the selected filter and its residuals with an independent
 * implementation. Use --exhaustive to include wide rows and all
 * Average and Paeth predictor inputs.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#if defined(HAVE_CONFIG_H) && !defined(PNG_NO_CONFIG_H)
#  include <config.h>
#endif

#ifdef PNG_FREESTANDING_TESTS
#  include <png.h>
#else
#  include "../../png.h"
#endif

#if defined(PNG_WRITE_SUPPORTED) && defined(PNG_WRITE_FILTER_SUPPORTED) && \
    defined(PNG_SETJMP_SUPPORTED)

#define NROWS 8
#define MAXROW 65552
#define CAPACITY ((MAXROW+1U) * NROWS + 8192U)

static png_byte pixels[NROWS][MAXROW], file[CAPACITY], idat[CAPACITY];
static png_byte raw[CAPACITY], expected[MAXROW];
static size_t used;

static void PNGCBAPI
write_data(png_structp pp, png_bytep p, size_t n)
{
   if (n > sizeof file - used)
      png_error(pp, "output too large");
   memcpy(file + used, p, n);
   used += n;
}

static void PNGCBAPI
flush_data(png_structp pp)
{
   (void)pp;
}

static int
encode(unsigned int width, unsigned int bpp, unsigned int height,
    const int *masks, int bgr)
{
   png_structp pp = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL,
       NULL, NULL);
   png_infop ip;
   unsigned int y;
   int depth = bpp > 4 ? 16 : 8;
   int color = bpp == 1 ? PNG_COLOR_TYPE_GRAY :
       bpp == 2 ? PNG_COLOR_TYPE_GRAY_ALPHA :
       bpp == 3 || bpp == 6 ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_RGB_ALPHA;

   if (pp == NULL)
      return 0;
   ip = png_create_info_struct(pp);
   if (ip == NULL)
   {
      png_destroy_write_struct(&pp, NULL);
      return 0;
   }
   if (setjmp(png_jmpbuf(pp)))
   {
      png_destroy_write_struct(&pp, &ip);
      return 0;
   }

   used = 0;
   png_set_write_fn(pp, NULL, write_data, flush_data);
   /* Bound the number of IDAT headers independently of PNG_ZBUF_SIZE. */
   png_set_compression_buffer_size(pp, 8192);
   png_set_IHDR(pp, ip, width, height, depth, color, PNG_INTERLACE_NONE,
       0, 0);
#ifdef PNG_WRITE_CUSTOMIZE_COMPRESSION_SUPPORTED
   png_set_compression_level(pp, 0);
#endif
   png_set_filter(pp, 0, masks[0]);
   png_write_info(pp, ip);
#ifdef PNG_WRITE_BGR_SUPPORTED
   if (bgr)
      png_set_bgr(pp);
#else
   (void)bgr;
#endif
   for (y = 0; y < height; ++y)
   {
      if (y > 0 && masks[y] != masks[y-1])
         png_set_filter(pp, 0, masks[y]);
      png_write_row(pp, pixels[y]);
   }
   png_write_end(pp, ip);
   png_destroy_write_struct(&pp, &ip);
   return 1;
}

static int
inflate_rows(size_t size)
{
   size_t pos = 8, n = 0;
   uLongf out = sizeof raw;

   while (pos + 12 <= used)
   {
      size_t length = ((size_t)file[pos] << 24) +
          ((size_t)file[pos+1] << 16) + ((size_t)file[pos+2] << 8) +
          file[pos+3];

      if (length > used - pos - 12)
         return 0;
      if (memcmp(file + pos + 4, "IDAT", 4) == 0)
      {
         memcpy(idat + n, file + pos + 8, length);
         n += length;
      }
      pos += length + 12;
   }
   return pos == used && uncompress(raw, &out, idat, (uLong)n) == Z_OK &&
       out == size;
}

/* Deliberately use the specification's formula, independently of libpng. */
static int
predict(int filter, int a, int b, int c)
{
   int p, pa, pb, pc;
   switch (filter)
   {
      case 0: return 0;
      case 1: return a;
      case 2: return b;
      case 3: return (a+b)/2;
   }
   p = a+b-c;
   pa = abs(p-a);
   pb = abs(p-b);
   pc = abs(p-c);
   if (pa <= pb && pa <= pc)
      return a;
   return pb <= pc ? b : c;
}

static int
check(unsigned int width, unsigned int bpp, unsigned int height,
    const int *masks)
{
   unsigned int y, n = width * bpp;
   if (!encode(width, bpp, height, masks, 0) ||
       !inflate_rows((n+1U)*height))
   {
      fprintf(stderr, "pngwritecheck: invalid PNG for width %u\n", width);
      return 0;
   }

   for (y = 0; y < height; ++y)
   {
      const png_byte *row = raw + (n+1U)*y;
      int mask = masks[y], f, best = -1;
      unsigned long minimum = ~0UL;

      if (width == 1)
         mask &= PNG_FILTER_NONE | PNG_FILTER_UP;
      if (height == 1)
         mask &= PNG_FILTER_NONE | PNG_FILTER_SUB;
      if (mask == 0)
         mask = PNG_FILTER_NONE;

      for (f = 0; f < 5; ++f)
      {
         unsigned int x;
         unsigned long sum = 0;
         if ((mask & (PNG_FILTER_NONE << f)) == 0)
            continue;

         for (x = 0; x < n; ++x)
         {
            int a = x < bpp ? 0 : pixels[y][x-bpp];
            int b = y == 0 ? 0 : pixels[y-1][x];
            int c = y == 0 || x < bpp ? 0 : pixels[y-1][x-bpp];
            int v = (pixels[y][x] - predict(f, a, b, c)) & 255;
            sum += (unsigned int)(v < 128 ? v : 256-v);
            if (row[0] == f)
               expected[x] = (png_byte)v;
         }
         if (sum < minimum)
         {
            minimum = sum;
            best = f;
         }
      }
      if (row[0] != best || memcmp(row+1, expected, n) != 0)
      {
         fprintf(stderr, "pngwritecheck: %u x %u bpp=%u row=%u mask=%x "
             "expected filter %d got %u or incorrect residuals\n",
             width, height, bpp, y, (unsigned int)mask, best,
             (unsigned int)row[0]);
         return 0;
      }
   }
   return 1;
}

static int
test_masks(unsigned int width, unsigned int bpp)
{
   unsigned int x, y;
   int masks[NROWS], mask;
   png_uint_32 rng = 17;

   for (x = 0; x < width*bpp; ++x)
   {
      rng = rng * 1664525U + 1013904223U;
      pixels[0][x] = 0;
      pixels[1][x] = (png_byte)(rng >> 24);
      pixels[2][x] = pixels[1][x];
      pixels[3][x] = (png_byte)(x % bpp == 0 ? 128 : 0);
      pixels[4][x] = (png_byte)(pixels[3][x] / 2);
      pixels[5][x] = 255;
      pixels[6][x] = (png_byte)(x + (rng >> 16));
      pixels[7][x] = (png_byte)(x * 29 + x/bpp);
   }

   for (mask = 1; mask <= 31; ++mask)
   {
      for (y = 0; y < NROWS; ++y)
         masks[y] = mask * PNG_FILTER_NONE;
      if (!check(width, bpp, NROWS, masks) || !check(width, bpp, 1, masks))
         return 0;

      /* Change the mask after a zero row and again after a repeated row.
       * Start with all filters to establish the previous-row buffer.
       */
      masks[0] = masks[2] = masks[5] = PNG_ALL_FILTERS;
      masks[4] = PNG_FILTER_SUB | PNG_FILTER_PAETH;
      masks[6] = PNG_FILTER_NONE;
      if (!check(width, bpp, NROWS, masks))
         return 0;
   }

   /* A nonzero first row, and worst-case magnitude in all lanes. */
   memcpy(pixels[0], pixels[1], width*bpp);
   memset(pixels[1], 128, width*bpp);
   for (y = 0; y < NROWS; ++y)
      masks[y] = PNG_ALL_FILTERS;
   return check(width, bpp, NROWS, masks);
}

#ifdef PNG_WRITE_BGR_SUPPORTED
static int
check_bgra(unsigned int width)
{
   unsigned int i;
   int mask = PNG_FILTER_NONE;

   /* Vary each channel independently, including fully transparent pixels. */
   for (i = 0; i < width; ++i)
   {
      pixels[0][4*i] = (png_byte)(i*13+88);
      pixels[0][4*i+1] = (png_byte)(i*3+19);
      pixels[0][4*i+2] = (png_byte)(i*29+47);
      pixels[0][4*i+3] = (png_byte)(i*5);
   }

   if (!encode(width, 4, 1, &mask, 1) || !inflate_rows(4*width+1) ||
       raw[0] != PNG_FILTER_VALUE_NONE)
      return 0;

   for (i = 0; i < width; ++i)
   {
      const png_byte *p = pixels[0]+4*i;
      const png_byte *r = raw+1+4*i;
      if (p[0] != r[2] || p[1] != r[1] || p[2] != r[0] || p[3] != r[3])
      {
         fprintf(stderr, "pngwritecheck: BGRA mismatch at %u of %u\n",
             i, width);
         return 0;
      }
   }
   return 1;
}
#endif

/* Each two-pixel group exercises four distinct predictor inputs on row 1.
 * Pad both ends so every triple is tested in a vector interior,
 * even on implementations which handle the ends with scalar code.
 */
static int
exhaust(int filter, png_uint_32 count)
{
   int masks[2];
   png_uint_32 first;
   masks[0] = masks[1] = filter;
   for (first = 0; first < count; first += 16384U)
   {
      unsigned int i;
      for (i = 0; i < 16384U; ++i)
      {
         unsigned int x = 64 + (i/4) * 8 + i%4;
         png_uint_32 triple = first+i;
         pixels[0][x] = (png_byte)(triple >> 16);
         pixels[0][x+4] = (png_byte)(triple >> 8);
         pixels[1][x] = (png_byte)triple;
         pixels[1][x+4] = (png_byte)(i * 11);
      }
      if (!check(8224, 4, 2, masks))
         return 0;
   }
   return 1;
}

int
main(int argc, char **argv)
{
   static const unsigned int widths[] =
   {
      1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
      21, 22, 23, 24, 25, 31, 32, 33, 42, 43, 44, 63, 64, 65, 84, 85, 86,
      87, 95, 96, 97, 120, 121, 122, 127, 128, 129, 160, 161, 162,
      255, 256, 257, 479, 480, 481, 482, 511, 512, 513,
      1023, 1024, 1025, 8191, 8192, 8193
   };
   static const unsigned int pixel_sizes[] =
   {
      1, 2, 3, 4
#ifdef PNG_WRITE_16BIT_SUPPORTED
      , 6, 8
#endif
   };
   unsigned int i, j;
   int exhaustive = argc == 2 && strcmp(argv[1], "--exhaustive") == 0;

   if (argc > 1 && !exhaustive)
   {
      fprintf(stderr, "usage: pngwritecheck [--exhaustive]\n");
      return 2;
   }

   for (j = 0; j < sizeof pixel_sizes / sizeof pixel_sizes[0]; ++j)
      for (i = 0; i < sizeof widths / sizeof widths[0]; ++i)
         if ((exhaustive || widths[i] <= 513) &&
             !test_masks(widths[i], pixel_sizes[j]))
            return 1;

#ifdef PNG_WRITE_BGR_SUPPORTED
   for (i = 0; i < sizeof widths / sizeof widths[0]; ++i)
      if (!check_bgra(widths[i]))
         return 1;
#endif

   if (exhaustive)
   {
      if (!exhaust(PNG_FILTER_AVG, 65536U) ||
          !exhaust(PNG_FILTER_PAETH, 16777216U))
         return 1;
   }
   puts("pngwritecheck: all filtered bytes match");
   return 0;
}
#else
int main(void)
{
   puts("pngwritecheck: requires write filters and setjmp");
   return 77;
}
#endif
