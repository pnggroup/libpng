/* pngpauseuaf.c
 *
 * Test that pausing in an info callback and again in a row callback does not
 * leave the zstream pointing at freed save-buffer memory.
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 */

#define _DEFAULT_SOURCE 1

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>

#if defined(HAVE_CONFIG_H) && !defined(PNG_NO_CONFIG_H)
#  include <config.h>
#endif

#ifdef PNG_FREESTANDING_TESTS
#  include <png.h>
#else
#  include "../../png.h"
#endif

#if defined(__unix__) || defined(__APPLE__) || defined(__linux__)
#  include <sys/mman.h>
#  include <unistd.h>
#  ifndef MAP_ANONYMOUS
#    ifdef MAP_ANON
#      define MAP_ANONYMOUS MAP_ANON
#    endif
#  endif
#  define PNGPAUSEUAF_HAVE_MMAP 1
#endif

#if defined(PNG_PROGRESSIVE_READ_SUPPORTED) && \
    defined(PNG_SETJMP_SUPPORTED) && defined(PNGPAUSEUAF_HAVE_MMAP) && \
    defined(MAP_ANONYMOUS) && defined(PROT_NONE)

#define PNG_WIDTH  32
#define PNG_HEIGHT 32
#define IDAT_LEN   1000
#define FEED_SPLIT 500
#define PNG_MAX    (8 + 25 + 12 + IDAT_LEN + 12)
#define HDR_SIZE   16

static unsigned char png_data[PNG_MAX];
static size_t png_size;
static size_t feed1_size;

static int paused_info;
static int paused_row;
static int row_calls;
static int error_after_row;

static size_t page_size;

static void *
test_malloc(png_struct *png_ptr, size_t size)
{
   size_t total;
   unsigned char *base;

   (void)png_ptr;

   if (size > ((size_t)-1) - HDR_SIZE - page_size)
      return NULL;

   total = (size + HDR_SIZE + page_size - 1) &
       ~(page_size - 1);

   base = (unsigned char *)mmap(NULL, total, PROT_READ | PROT_WRITE,
       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

   if (base == MAP_FAILED)
      return NULL;

   memcpy(base, &total, sizeof total);
   return base + HDR_SIZE;
}

static void
test_free(png_struct *png_ptr, void *ptr)
{
   unsigned char *base;
   size_t total;

   (void)png_ptr;

   if (ptr == NULL)
      return;

   base = (unsigned char *)ptr - HDR_SIZE;
   memcpy(&total, base, sizeof total);
   (void)mprotect(base, total, PROT_NONE);
}

static void
test_error(png_struct *png_ptr, const char *message)
{
   (void)message;

   if (paused_row)
      error_after_row = 1;

   png_longjmp(png_ptr, 1);
}

static void
test_warning(png_struct *png_ptr, const char *message)
{
   (void)png_ptr;
   (void)message;
}

static void
test_info(png_struct *png_ptr, png_info *info_ptr)
{
   png_read_update_info(png_ptr, info_ptr);

   if (!paused_info)
   {
      paused_info = 1;
      (void)png_process_data_pause(png_ptr, 1);
   }
}

static void
test_row(png_struct *png_ptr, png_byte *new_row, png_uint_32 row_num, int pass)
{
   (void)new_row;
   (void)row_num;
   (void)pass;

   row_calls++;

   if (!paused_row)
   {
      paused_row = 1;
      (void)png_process_data_pause(png_ptr, 1);
   }
}

static void
test_end(png_struct *png_ptr, png_info *info_ptr)
{
   (void)png_ptr;
   (void)info_ptr;
}

static void
put_u32(unsigned char *p, unsigned long v)
{
   p[0] = (unsigned char)(v >> 24);
   p[1] = (unsigned char)(v >> 16);
   p[2] = (unsigned char)(v >> 8);
   p[3] = (unsigned char)v;
}

static unsigned long
crc32_calc(const unsigned char *data, size_t length)
{
   unsigned long crc = 0xffffffffUL;
   size_t i;
   int k;

   for (i = 0; i < length; i++)
   {
      crc ^= data[i];
      for (k = 0; k < 8; k++)
         crc = (crc & 1) != 0 ? (crc >> 1) ^ 0xedb88320UL : crc >> 1;
   }

   return (crc ^ 0xffffffffUL) & 0xffffffffUL;
}

static void
put_chunk(unsigned char **pp, const unsigned char *type,
    const unsigned char *data, size_t length)
{
   unsigned char *p = *pp;

   put_u32(p, (unsigned long)length);
   memcpy(p + 4, type, 4);

   if (length > 0)
      memcpy(p + 8, data, length);

   put_u32(p + 8 + length, crc32_calc(p + 4, 4 + length));
   *pp = p + 12 + length;
}

static void
build_png(void)
{
   static const unsigned char signature[8] =
      { 137, 80, 78, 71, 13, 10, 26, 10 };
   unsigned char ihdr[13];
   unsigned char idat[IDAT_LEN];
   unsigned char *p = png_data;
   size_t idat_offset;

   memset(ihdr, 0, sizeof ihdr);
   put_u32(ihdr, PNG_WIDTH);
   put_u32(ihdr + 4, PNG_HEIGHT);
   ihdr[8] = 8; /* bit depth */
   ihdr[9] = 2; /* RGB */
   ihdr[10] = 0;
   ihdr[11] = 0;
   ihdr[12] = 0;

   memset(idat, 0xaa, sizeof idat);
   idat[0] = 0x78; /* zlib CMF */
   idat[1] = 0x01; /* zlib FLG */
   idat[2] = 0x00; /* stored, non-final block */
   idat[3] = 98;   /* LEN */
   idat[4] = 0;
   idat[5] = 0x9d; /* NLEN low byte */
   idat[6] = 0xff; /* NLEN high byte */
   /* 98 bytes of stored block data start at idat[7]; they include one full
    * row (filter byte plus 96 pixel bytes) and one more byte.  The next
    * byte is an invalid block header (BFINAL=1, BTYPE=3).
    */
   memset(idat + 7, 0, 98);
   idat[105] = 0x07;

   memcpy(p, signature, 8);
   p += 8;
   put_chunk(&p, (const unsigned char *)"IHDR", ihdr, 13);

   idat_offset = (size_t)(p - png_data) + 8;
   put_chunk(&p, (const unsigned char *)"IDAT", idat, sizeof idat);
   put_chunk(&p, (const unsigned char *)"IEND", NULL, 0);

   png_size = (size_t)(p - png_data);
   feed1_size = idat_offset + FEED_SPLIT;
}

int
main(void)
{
   png_struct *png_ptr;
   png_info *info_ptr;

   page_size = (size_t)sysconf(_SC_PAGESIZE);
   if (page_size == 0)
      return 77;

   build_png();

   png_ptr = png_create_read_struct_2(PNG_LIBPNG_VER_STRING, NULL,
       test_error, test_warning, NULL, test_malloc, test_free);

   if (png_ptr == NULL)
      return 77;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      return 77;
   }

   if (setjmp(png_jmpbuf(png_ptr)) != 0)
   {
      int ok = paused_row && error_after_row && row_calls > 0;

      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      printf("pngpauseuaf: %s\n", ok ? "PASS" : "FAIL");
      return ok ? 0 : 1;
   }

   png_set_benign_errors(png_ptr, 0);
   png_set_progressive_read_fn(png_ptr, NULL, test_info, test_row, test_end);

   png_process_data(png_ptr, info_ptr, png_data, feed1_size);
   png_process_data(png_ptr, info_ptr, png_data + feed1_size,
       png_size - feed1_size);

   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
   printf("pngpauseuaf: FAIL (no error)\n");
   return 1;
}

#else /* unsupported */

int
main(void)
{
   fprintf(stderr, "pngpauseuaf: skipped (unsupported platform or build)\n");
   return 77;
}

#endif
