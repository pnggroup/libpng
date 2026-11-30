/* pngpause.c
 *
 * Copyright (c) 2026 Cosmin Truta
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 *
 * Test png_process_data_pause with both save=0 and save=1 during
 * progressive IDAT processing.  The test passes if the image is
 * decoded without errors or memory-safety violations; it fails
 * on a crash or on a report from a memory sanitizer.
 *
 * Before the fix, calling png_process_data_pause from a row
 * callback caused size_t underflow in buffer_size (save=0) or
 * in both buffer_size and current_buffer_size (save=1), because
 * the stale local save_size was subtracted from fields that
 * png_push_save_buffer (or the pause itself) had already zeroed.
 * With non-fatal CRC handling, the corrupted buffer state led to
 * out-of-bounds heap reads.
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

#include <zlib.h>

#if defined(PNG_PROGRESSIVE_READ_SUPPORTED) && \
    defined(PNG_SETJMP_SUPPORTED)

#define WIDTH  32
#define HEIGHT 4

static int g_row_count;
static int g_paused;
static int g_save_mode;

static void
test_warning(png_structp png_ptr, png_const_charp msg)
{
   (void)png_ptr;
   fprintf(stderr, "  libpng warning: %s\n", msg);
}

static void
test_error(png_structp png_ptr, png_const_charp msg)
{
   fprintf(stderr, "  libpng error: %s\n", msg);
   png_longjmp(png_ptr, 1);
}

static void
test_info(png_structp png_ptr, png_infop info_ptr)
{
   png_read_update_info(png_ptr, info_ptr);
}

static void
test_row(png_structp png_ptr, png_bytep row,
         png_uint_32 row_num, int pass)
{
   (void)row;
   (void)row_num;
   (void)pass;

   g_row_count++;

   if (g_row_count == 1 && !g_paused)
   {
      g_paused = 1;
      png_process_data_pause(png_ptr, g_save_mode);
   }
}

static void
test_end(png_structp png_ptr, png_infop info_ptr)
{
   (void)png_ptr;
   (void)info_ptr;
}

static void
write_u32(unsigned char *p, unsigned long v)
{
   p[0] = (unsigned char)((v >> 24) & 0xFFU);
   p[1] = (unsigned char)((v >> 16) & 0xFFU);
   p[2] = (unsigned char)((v >>  8) & 0xFFU);
   p[3] = (unsigned char)( v        & 0xFFU);
}

/* Build a minimal valid RGB PNG in memory and return its length. */
static size_t
build_png(unsigned char *buf, size_t cap)
{
   static const unsigned char sig[8] = {137,80,78,71,13,10,26,10};
   unsigned char ihdr[13];
   unsigned char raw[65536];
   unsigned char comp[65536];
   z_stream zs;
   size_t raw_len, comp_len, pos;
   unsigned long crc;
   int i, j;

   /* IHDR data */
   write_u32(ihdr, WIDTH);
   write_u32(ihdr + 4, HEIGHT);
   ihdr[8]  = 8;  /* bit depth */
   ihdr[9]  = 2;  /* color type RGB */
   ihdr[10] = 0;
   ihdr[11] = 0;
   ihdr[12] = 0;

   /* Raw image rows */
   raw_len = 0;
   for (i = 0; i < HEIGHT; i++)
   {
      raw[raw_len++] = 0; /* filter byte */
      for (j = 0; j < WIDTH * 3; j++)
         raw[raw_len++] = (unsigned char)((i * 64 + j) & 0xFFU);
   }

   /* Compress */
   memset(&zs, 0, sizeof(zs));
   if (deflateInit(&zs, Z_DEFAULT_COMPRESSION) != Z_OK)
      return 0;
   zs.next_in = raw;
   zs.avail_in = (uInt)raw_len;
   zs.next_out = comp;
   zs.avail_out = (uInt)sizeof(comp);
   if (deflate(&zs, Z_FINISH) != Z_STREAM_END)
   {
      deflateEnd(&zs);
      return 0;
   }
   comp_len = zs.total_out;
   deflateEnd(&zs);

   /* Assemble PNG */
   pos = 0;

   /* Signature */
   memcpy(buf + pos, sig, 8);
   pos += 8;

   /* IHDR */
   write_u32(buf + pos, 13);
   pos += 4;
   memcpy(buf + pos, "IHDR", 4);
   pos += 4;
   memcpy(buf + pos, ihdr, 13);
   pos += 13;
   crc = crc32(0, (const unsigned char *)"IHDR", 4);
   crc = crc32(crc, ihdr, 13);
   write_u32(buf + pos, crc);
   pos += 4;

   /* IDAT */
   write_u32(buf + pos, (unsigned long)comp_len);
   pos += 4;
   memcpy(buf + pos, "IDAT", 4);
   pos += 4;
   memcpy(buf + pos, comp, comp_len);
   pos += comp_len;
   crc = crc32(0, (const unsigned char *)"IDAT", 4);
   crc = crc32(crc, comp, comp_len);
   write_u32(buf + pos, crc);
   pos += 4;

   /* IEND */
   write_u32(buf + pos, 0);
   pos += 4;
   memcpy(buf + pos, "IEND", 4);
   pos += 4;
   crc = crc32(0, (const unsigned char *)"IEND", 4);
   write_u32(buf + pos, crc);
   pos += 4;

   if (pos > cap)
      return 0;

   return pos;
}

/* Return 0 on success, 1 on failure. */
static int
test_pause(int save)
{
   unsigned char png_buf[65536];
   size_t png_len;
   png_structp png_ptr;
   png_infop info_ptr;
   size_t feed1_len;

   g_row_count = 0;
   g_paused = 0;
   g_save_mode = save;

   png_len = build_png(png_buf, sizeof(png_buf));
   if (png_len == 0)
   {
      fprintf(stderr, "  FAIL: could not build test PNG\n");
      return 1;
   }

   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL,
                                    test_error, test_warning);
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
      fprintf(stderr, "  FAIL: libpng error during save=%d test\n", save);
      return 1;
   }

   /* Non-fatal CRC handling exposes the post-underflow OOB read. */
   png_set_crc_action(png_ptr, PNG_CRC_QUIET_USE, PNG_CRC_QUIET_USE);

   png_set_progressive_read_fn(png_ptr, NULL, test_info, test_row,
                                test_end);

   /* Feed 1: signature + IHDR + IDAT chunk header (no compressed data). */
   feed1_len = 8 + 25 + 8;  /* sig(8) + IHDR(4+4+13+4) + IDAT hdr(4+4) */
   png_process_data(png_ptr, info_ptr, png_buf, feed1_len);

   /* Feed 2: remainder — IDAT data + CRC + IEND.
    * The row callback pauses on the first row; subsequent rows are
    * delivered from the same call because IDAT data is still buffered.
    */
   png_process_data(png_ptr, info_ptr, png_buf + feed1_len,
                    png_len - feed1_len);

   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

   if (g_row_count != HEIGHT)
   {
      fprintf(stderr, "  FAIL: expected %d rows, got %d (save=%d)\n",
              HEIGHT, g_row_count, save);
      return 1;
   }

   return 0;
}

int
main(void)
{
   int result = 0;

   fprintf(stderr, "pngpause: testing png_process_data_pause(save=0)\n");
   result |= test_pause(0);

   fprintf(stderr, "pngpause: testing png_process_data_pause(save=1)\n");
   result |= test_pause(1);

   if (result == 0)
      fprintf(stderr, "pngpause: PASS\n");

   return result;
}

#else /* !PNG_PROGRESSIVE_READ_SUPPORTED || !PNG_SETJMP_SUPPORTED */
int
main(void)
{
   fprintf(stderr,
           "pngpause: skipped (progressive read or setjmp not supported)\n");
   return 77;
}
#endif
