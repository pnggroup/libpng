/* pngihdr.c - Check the position of IHDR in both PNG readers.
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 */

#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#ifdef PNG_FREESTANDING_TESTS
#  include <png.h>
#else
#  include "../../png.h"
#endif

#if defined(PNG_SEQUENTIAL_READ_SUPPORTED) && \
    defined(PNG_PROGRESSIVE_READ_SUPPORTED) && defined(PNG_SETJMP_SUPPORTED)

/* Read only through the first IDAT header of a 1x1 grayscale PNG. */
static const png_byte signature[] = {137, 80, 78, 71, 13, 10, 26, 10};
static const png_byte ihdr[] =
{
   0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1,
   8, 0, 0, 0, 0, 58, 126, 155, 85
};
static const png_byte ancillary[][16] =
{
   {0, 0, 0, 4, 't', 'e', 'S', 't', 0, 0, 177, 143, 146, 39, 30, 95},
   {0, 0, 0, 4, 'g', 'A', 'M', 'A', 0, 0, 177, 143, 11, 252, 97, 5}
};
static const png_byte idat[] = {0, 0, 0, 10, 'I', 'D', 'A', 'T'};

typedef struct
{
   png_byte data[sizeof signature + sizeof ihdr + sizeof ancillary[0] +
       sizeof idat];
   size_t offset;
} input;

static void
read_data(png_structp png_ptr, png_bytep out, size_t size)
{
   input *in = (input *)png_get_io_ptr(png_ptr);

   if (size > sizeof in->data - in->offset)
      png_error(png_ptr, "unexpected end of input");

   memcpy(out, in->data + in->offset, size);
   in->offset += size;
}

static void
read_error(png_structp png_ptr, const char *message)
{
#ifdef PNG_ERROR_TEXT_SUPPORTED
   if (strstr(message, "missing IHDR") == NULL)
   {
      fprintf(stderr, "pngihdr: unexpected error: %s\n", message);
      png_longjmp(png_ptr, 2);
   }
#else
   (void)message;
#endif
   png_longjmp(png_ptr, 1);
}

static int
check(int index, int before, int progressive, int discard)
{
   input in;
   png_bytep chunks = in.data + sizeof signature;
   png_structp png_ptr;
   png_infop info_ptr;
   int failed;

   memcpy(in.data, signature, sizeof signature);
   memcpy(chunks + (before ? sizeof ancillary[0] : 0), ihdr, sizeof ihdr);
   memcpy(chunks + (before ? 0 : sizeof ihdr), ancillary[index],
       sizeof ancillary[0]);
   memcpy(in.data + sizeof in.data - sizeof idat, idat, sizeof idat);
   in.offset = 0;

   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, read_error,
       NULL);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      return 1;
   }

   switch (setjmp(png_jmpbuf(png_ptr)))
   {
      case 0:
#ifdef PNG_HANDLE_AS_UNKNOWN_SUPPORTED
         if (discard)
            png_set_keep_unknown_chunks(png_ptr, PNG_HANDLE_CHUNK_NEVER,
                ancillary[index] + 4, 1);
#endif
         if (progressive)
         {
            png_set_progressive_read_fn(png_ptr, NULL, NULL, NULL, NULL);
            png_process_data(png_ptr, info_ptr, in.data, sizeof in.data);
         }

         else
         {
            png_set_read_fn(png_ptr, &in, read_data);
            png_read_info(png_ptr, info_ptr);
         }

         failed = before || png_get_image_width(png_ptr, info_ptr) != 1;
         break;

      case 1: /* missing IHDR */
         failed = !before;
         break;

      default:
         failed = 1;
         break;
   }

   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
   if (failed)
      fprintf(stderr, "pngihdr: %.4s %s IHDR, %s, %s\n",
          (const char *)ancillary[index] + 4, before ? "before" : "after",
          progressive ? "progressive" : "sequential",
          discard ? "discard" : "default");

   return failed;
}

int
main(void)
{
   int index, before, progressive;
   int failed = 0;

   for (index = 0; index < 2; ++index)
      for (before = 0; before <= 1; ++before)
         for (progressive = 0; progressive <= 1; ++progressive)
         {
            failed |= check(index, before, progressive, 0);
#ifdef PNG_HANDLE_AS_UNKNOWN_SUPPORTED
            failed |= check(index, before, progressive, 1);
#endif
         }

   return failed;
}
#else
int
main(void)
{
   fprintf(stderr, "pngihdr: requires both readers and setjmp\n");
#ifdef HAVE_CONFIG_H
   return 77;
#else
   return 0;
#endif
}
#endif
