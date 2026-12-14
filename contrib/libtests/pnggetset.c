/* pnggetset.c
 *
 * Copyright (c) 2026 Cosmin Truta
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 *
 * Test getter and setter correctness.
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

/* Test: get the PLTE, pass it straight back to set, verify roundtrip. */
static int
test_plte_roundtrip(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_color palette[4];
   png_colorp got_palette = NULL;
   int num_palette = 0;
   int i;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_write_struct failed\n");
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_info_struct failed\n");
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      fprintf(stderr, "pnggetset: libpng error in test_plte_roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* Set up a palette-color image header. */
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_PALETTE,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);

   /* Populate with recognizable values. */
   for (i = 0; i < 4; i++)
   {
      palette[i].red   = (png_byte)(i * 10);
      palette[i].green = (png_byte)(i * 20);
      palette[i].blue  = (png_byte)(i * 30);
   }
   png_set_PLTE(png_ptr, info_ptr, palette, 4);

   /* Get the internal pointer and feed it straight back. */
   png_get_PLTE(png_ptr, info_ptr, &got_palette, &num_palette);
   if (got_palette == NULL || num_palette != 4)
   {
      fprintf(stderr, "pnggetset: png_get_PLTE returned unexpected values\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* This is the critical call: the pointer aliases info_ptr->palette. */
   png_set_PLTE(png_ptr, info_ptr, got_palette, num_palette);

   /* Verify the data survived the roundtrip. */
   got_palette = NULL;
   num_palette = 0;
   png_get_PLTE(png_ptr, info_ptr, &got_palette, &num_palette);
   if (got_palette == NULL || num_palette != 4)
   {
      fprintf(stderr, "pnggetset: PLTE lost after roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }
   for (i = 0; i < 4; i++)
   {
      if ((got_palette[i].red != (png_byte)(i * 10))
          || (got_palette[i].green != (png_byte)(i * 20))
          || (got_palette[i].blue != (png_byte)(i * 30)))
      {
         fprintf(stderr,
             "pnggetset: PLTE entry %d corrupted after roundtrip\n", i);
         png_destroy_write_struct(&png_ptr, &info_ptr);
         return 1;
      }
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}

#ifdef PNG_hIST_SUPPORTED
/* Test: get the hIST, pass it straight back to set, verify roundtrip. */
static int
test_hist_roundtrip(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_color palette[4];
   png_uint_16 hist[4];
   png_uint_16p got_hist = NULL;
   int i;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_write_struct failed\n");
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_info_struct failed\n");
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      fprintf(stderr, "pnggetset: libpng error in test_hist_roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* Set up a palette-color image header. */
   memset(palette, 0, sizeof palette);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_PALETTE,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_PLTE(png_ptr, info_ptr, palette, 4);

   /* Populate with recognizable values. */
   for (i = 0; i < 4; i++)
      hist[i] = (png_uint_16)(i * 100 + 42);

   png_set_hIST(png_ptr, info_ptr, hist);

   /* Get the internal pointer and feed it straight back. */
   if (png_get_hIST(png_ptr, info_ptr, &got_hist) == 0 || got_hist == NULL)
   {
      fprintf(stderr, "pnggetset: png_get_hIST returned unexpected values\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* This is the critical call: the pointer aliases info_ptr->hist. */
   png_set_hIST(png_ptr, info_ptr, got_hist);

   /* Verify the data survived the roundtrip. */
   got_hist = NULL;
   if (png_get_hIST(png_ptr, info_ptr, &got_hist) == 0 || got_hist == NULL)
   {
      fprintf(stderr, "pnggetset: hIST lost after roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }
   for (i = 0; i < 4; i++)
   {
      if (got_hist[i] != (png_uint_16)(i * 100 + 42))
      {
         fprintf(stderr,
             "pnggetset: hIST entry %d corrupted after roundtrip\n", i);
         png_destroy_write_struct(&png_ptr, &info_ptr);
         return 1;
      }
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}
#endif /* PNG_hIST_SUPPORTED */

#ifdef PNG_tRNS_SUPPORTED
/* Test: get the tRNS, pass it straight back to set, verify roundtrip. */
static int
test_trns_roundtrip(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_color palette[4];
   png_byte trans_alpha[4];
   png_color_16 trans_color;
   png_bytep got_alpha = NULL;
   png_color_16p got_color = NULL;
   int num_trans = 0;
   int i;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_write_struct failed\n");
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_info_struct failed\n");
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      fprintf(stderr, "pnggetset: libpng error in test_trns_roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* Set up a palette-color image. */
   memset(palette, 0, sizeof palette);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_PALETTE,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_set_PLTE(png_ptr, info_ptr, palette, 4);

   /* Populate tRNS with recognizable values. */
   for (i = 0; i < 4; i++)
      trans_alpha[i] = (png_byte)(0xff - i * 0x11);
   memset(&trans_color, 0, sizeof trans_color);

   png_set_tRNS(png_ptr, info_ptr, trans_alpha, 4, &trans_color);

   /* Get the internal pointer and feed it straight back. */
   png_get_tRNS(png_ptr, info_ptr, &got_alpha, &num_trans, &got_color);
   if (got_alpha == NULL || num_trans != 4)
   {
      fprintf(stderr, "pnggetset: png_get_tRNS returned unexpected values\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* This is the critical call: the pointer aliases info_ptr->trans_alpha. */
   png_set_tRNS(png_ptr, info_ptr, got_alpha, num_trans, got_color);

   /* Verify the data survived the roundtrip. */
   got_alpha = NULL;
   num_trans = 0;
   png_get_tRNS(png_ptr, info_ptr, &got_alpha, &num_trans, &got_color);
   if (got_alpha == NULL || num_trans != 4)
   {
      fprintf(stderr, "pnggetset: tRNS lost after roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }
   for (i = 0; i < 4; i++)
   {
      if (got_alpha[i] != (png_byte)(0xff - i * 0x11))
      {
         fprintf(stderr,
             "pnggetset: tRNS entry %d corrupted after roundtrip\n", i);
         png_destroy_write_struct(&png_ptr, &info_ptr);
         return 1;
      }
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}
#endif /* PNG_tRNS_SUPPORTED */

#ifdef PNG_TEXT_SUPPORTED
/* Test: get the text array, pass it straight back to set, verify data. */
#define TEXT_COUNT 6 /* enough to trigger reallocation on the second set */
static int
test_text_roundtrip(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_text text_entries[TEXT_COUNT];
   png_textp got_text = NULL;
   int got_num_text = 0;
   int i;

   /* Recognizable keys and values. */
   static const char *keys[TEXT_COUNT] = {
      "Title", "Author", "Desc", "Copyright", "Source", "Comment"
   };
   static const char *vals[TEXT_COUNT] = {
      "t0", "t1", "t2", "t3", "t4", "t5"
   };

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_write_struct failed\n");
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_info_struct failed\n");
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      fprintf(stderr, "pnggetset: libpng error in test_text_roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* Populate the text entries. */
   memset(text_entries, 0, sizeof text_entries);
   for (i = 0; i < TEXT_COUNT; i++)
   {
      text_entries[i].compression = PNG_TEXT_COMPRESSION_NONE;
      text_entries[i].key = (png_charp)keys[i];
      text_entries[i].text = (png_charp)vals[i];
   }
   png_set_text(png_ptr, info_ptr, text_entries, TEXT_COUNT);

   /* Get the internal pointer and feed it straight back (append). */
   png_get_text(png_ptr, info_ptr, &got_text, &got_num_text);
   if (got_text == NULL || got_num_text != TEXT_COUNT)
   {
      fprintf(stderr, "pnggetset: png_get_text returned unexpected values\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* This is the critical call: got_text aliases info_ptr->text. */
   png_set_text(png_ptr, info_ptr, got_text, got_num_text);

   /* Verify the original entries survived. */
   got_text = NULL;
   got_num_text = 0;
   png_get_text(png_ptr, info_ptr, &got_text, &got_num_text);
   if (got_text == NULL || got_num_text != TEXT_COUNT * 2)
   {
      fprintf(stderr, "pnggetset: text count %d, expected %d after roundtrip\n",
          got_num_text, TEXT_COUNT * 2);
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }
   for (i = 0; i < TEXT_COUNT; i++)
   {
      if (got_text[i].key == NULL ||
          strcmp(got_text[i].key, keys[i]) != 0 ||
          got_text[i].text == NULL ||
          strcmp(got_text[i].text, vals[i]) != 0)
      {
         fprintf(stderr,
             "pnggetset: text entry %d corrupted after roundtrip\n", i);
         png_destroy_write_struct(&png_ptr, &info_ptr);
         return 1;
      }
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}
#undef TEXT_COUNT
#endif /* PNG_TEXT_SUPPORTED */

#ifdef PNG_sPLT_SUPPORTED
/* Test: get the sPLT array, pass it straight back to set, verify data. */
static int
test_splt_roundtrip(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_sPLT_t splt;
   png_sPLT_entry splt_entries[4];
   png_sPLT_tp got_spalettes = NULL;
   int got_num, i;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_write_struct failed\n");
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_info_struct failed\n");
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      fprintf(stderr, "pnggetset: libpng error in test_splt_roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* Populate with recognizable values. */
   memset(splt_entries, 0, sizeof splt_entries);
   for (i = 0; i < 4; i++)
   {
      splt_entries[i].red = (png_uint_16)(i * 1000);
      splt_entries[i].green = (png_uint_16)(i * 2000);
      splt_entries[i].blue = (png_uint_16)(i * 3000);
      splt_entries[i].alpha = 0xffffU;
      splt_entries[i].frequency = (png_uint_16)(i + 1);
   }
   memset(&splt, 0, sizeof splt);
   splt.name = (png_charp)"test_sPLT";
   splt.depth = 16;
   splt.entries = splt_entries;
   splt.nentries = 4;

   png_set_sPLT(png_ptr, info_ptr, &splt, 1);

   /* Get the internal pointer and feed it straight back (append). */
   got_num = png_get_sPLT(png_ptr, info_ptr, &got_spalettes);
   if (got_spalettes == NULL || got_num != 1)
   {
      fprintf(stderr, "pnggetset: png_get_sPLT returned unexpected values\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* This is the critical call: got_spalettes aliases internal storage. */
   png_set_sPLT(png_ptr, info_ptr, got_spalettes, got_num);

   /* Verify the original entry survived. */
   got_spalettes = NULL;
   got_num = png_get_sPLT(png_ptr, info_ptr, &got_spalettes);
   if (got_spalettes == NULL || got_num != 2)
   {
      fprintf(stderr, "pnggetset: sPLT count %d, expected 2 after roundtrip\n",
          got_num);
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }
   if (strcmp(got_spalettes[0].name, "test_sPLT") != 0 ||
       got_spalettes[0].nentries != 4 ||
       got_spalettes[0].depth != 16)
   {
      fprintf(stderr,
          "pnggetset: sPLT entry 0 corrupted after roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }
   for (i = 0; i < 4; i++)
   {
      if (got_spalettes[0].entries[i].red != (png_uint_16)(i * 1000) ||
          got_spalettes[0].entries[i].green != (png_uint_16)(i * 2000) ||
          got_spalettes[0].entries[i].blue != (png_uint_16)(i * 3000))
      {
         fprintf(stderr,
             "pnggetset: sPLT[0] entry %d corrupted after roundtrip\n", i);
         png_destroy_write_struct(&png_ptr, &info_ptr);
         return 1;
      }
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}
#endif /* PNG_sPLT_SUPPORTED */

#ifdef PNG_STORE_UNKNOWN_CHUNKS_SUPPORTED
/* Test: get unknown chunks, pass them straight back to set, verify data. */
static int
test_unknown_roundtrip(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_unknown_chunk unk;
   png_unknown_chunkp got_unknowns = NULL;
   int got_num;
   static const png_byte test_data[] = {0xde, 0xad, 0xbe, 0xef};

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_write_struct failed\n");
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_info_struct failed\n");
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      fprintf(stderr,
          "pnggetset: libpng error in test_unknown_roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* Set up an unknown chunk with recognizable data. */
   memset(&unk, 0, sizeof unk);
   memcpy(unk.name, "teSt", 5);
   unk.data = (png_bytep)test_data;
   unk.size = sizeof test_data;
   unk.location = PNG_HAVE_IHDR;

   png_set_keep_unknown_chunks(png_ptr, PNG_HANDLE_CHUNK_ALWAYS, NULL, 0);
   png_set_unknown_chunks(png_ptr, info_ptr, &unk, 1);

   /* Get the internal pointer and feed it straight back (append). */
   got_num = png_get_unknown_chunks(png_ptr, info_ptr, &got_unknowns);
   if (got_unknowns == NULL || got_num != 1)
   {
      fprintf(stderr,
          "pnggetset: png_get_unknown_chunks returned unexpected values\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   /* This is the critical call: got_unknowns aliases internal storage. */
   png_set_unknown_chunks(png_ptr, info_ptr, got_unknowns, got_num);

   /* Verify the original entry survived. */
   got_unknowns = NULL;
   got_num = png_get_unknown_chunks(png_ptr, info_ptr, &got_unknowns);
   if (got_unknowns == NULL || got_num != 2)
   {
      fprintf(stderr,
          "pnggetset: unknown_chunks count %d, expected 2 after roundtrip\n",
          got_num);
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }
   if (memcmp(got_unknowns[0].name, "teSt", 4) != 0 ||
       got_unknowns[0].size != sizeof test_data ||
       memcmp(got_unknowns[0].data, test_data, sizeof test_data) != 0)
   {
      fprintf(stderr,
          "pnggetset: unknown chunk 0 corrupted after roundtrip\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}
#endif /* PNG_STORE_UNKNOWN_CHUNKS_SUPPORTED */

/* Memory buffer for PNG I/O without temp files. */
#define MEM_BUF_SIZE 4096

typedef struct
{
   png_byte data[MEM_BUF_SIZE];
   size_t len;
   size_t pos;
} mem_buf;

static void PNGCBAPI
mem_write(png_structp png_ptr, png_bytep buf, size_t length)
{
   mem_buf *mb = (mem_buf *)png_get_io_ptr(png_ptr);

   if (mb->len + length > MEM_BUF_SIZE)
      png_error(png_ptr, "pnggetset: write overflow");

   memcpy(mb->data + mb->len, buf, length);
   mb->len += length;
}

static void PNGCBAPI
mem_flush(png_structp png_ptr)
{
   (void)png_ptr;
}

static void PNGCBAPI
mem_read(png_structp png_ptr, png_bytep buf, size_t length)
{
   mem_buf *mb = (mem_buf *)png_get_io_ptr(png_ptr);

   if (mb->pos + length > mb->len)
      png_error(png_ptr, "pnggetset: read overflow");

   memcpy(buf, mb->data + mb->pos, length);
   mb->pos += length;
}

/* Palette sync after gamma correction.
 *
 * When info_ptr->palette and png_ptr->palette are separate buffers,
 * in-place gamma correction of png_ptr->palette must be synced back
 * to info_ptr->palette so that png_get_PLTE returns the corrected
 * values.
 */
#define PLTE_SYNC_NPALETTE 4

static const png_color plte_sync_original[PLTE_SYNC_NPALETTE] =
{
   {  64,  96, 128 },
   { 128, 160, 192 },
   { 192, 224, 240 },
   {  32,  48,  64 }
};

static int
test_plte_palette_sync(void)
{
   mem_buf buf;
   png_structp png_ptr;
   png_infop info_ptr;
   png_colorp got_palette;
   int num_palette;
   double file_gamma;
   png_byte row[1];
   int i;
   int changed;

   /* Write a 1x1 palette PNG with gAMA = 1.0 (linear). */
   buf.len = 0;
   buf.pos = 0;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_write_struct failed\n");
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_info_struct failed\n");
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      fprintf(stderr, "pnggetset: libpng error in test_plte_palette_sync"
          " (write)\n");
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   png_set_write_fn(png_ptr, &buf, mem_write, mem_flush);
   png_set_IHDR(png_ptr, info_ptr, 1, 1, 8, PNG_COLOR_TYPE_PALETTE,
       PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE,
       PNG_FILTER_TYPE_BASE);
   png_set_PLTE(png_ptr, info_ptr,
       (png_colorp)plte_sync_original, PLTE_SYNC_NPALETTE);
   png_set_gAMA(png_ptr, info_ptr, 1.0);
   png_write_info(png_ptr, info_ptr);

   row[0] = 0;
   png_write_row(png_ptr, row);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);

   /* Read back with gamma correction as the sole transform. */
   buf.pos = 0;

   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_read_struct failed\n");
      return 1;
   }

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_info_struct failed\n");
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      fprintf(stderr, "pnggetset: libpng error in test_plte_palette_sync"
          " (read)\n");
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   png_set_read_fn(png_ptr, &buf, mem_read);
   png_read_info(png_ptr, info_ptr);

   if (png_get_gAMA(png_ptr, info_ptr, &file_gamma) == 0)
   {
      fprintf(stderr, "pnggetset: gAMA chunk not found\n");
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   png_set_gamma(png_ptr, 2.2, file_gamma);
   png_read_update_info(png_ptr, info_ptr);

   if (png_get_PLTE(png_ptr, info_ptr, &got_palette, &num_palette) == 0)
   {
      fprintf(stderr, "pnggetset: png_get_PLTE failed after update\n");
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   if (num_palette != PLTE_SYNC_NPALETTE)
   {
      fprintf(stderr, "pnggetset: palette size %d, expected %d\n",
          num_palette, PLTE_SYNC_NPALETTE);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
      return 1;
   }

   /* Every entry must differ from the original after gamma correction
    * (file_gamma=1.0, screen_gamma=2.2).  If the sync was skipped,
    * info_ptr->palette still holds the stale pre-correction values.
    */
   changed = 0;

   for (i = 0; i < PLTE_SYNC_NPALETTE; i++)
   {
      if ((got_palette[i].red != plte_sync_original[i].red)
          || (got_palette[i].green != plte_sync_original[i].green)
          || (got_palette[i].blue != plte_sync_original[i].blue))
      {
         changed++;
      }
      else
      {
         fprintf(stderr,
             "pnggetset: palette entry %d NOT gamma-corrected: "
             "got {%u, %u, %u}, same as original\n",
             i,
             (unsigned)got_palette[i].red,
             (unsigned)got_palette[i].green,
             (unsigned)got_palette[i].blue);
      }
   }

   png_read_row(png_ptr, row, NULL);
   png_read_end(png_ptr, NULL);
   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

   if (changed != PLTE_SYNC_NPALETTE)
   {
      fprintf(stderr,
          "pnggetset: only %d of %d palette entries were "
          "gamma-corrected (palette sync failed)\n",
          changed, PLTE_SYNC_NPALETTE);
      return 1;
   }

   return 0;
}

#ifdef PNG_READ_QUANTIZE_SUPPORTED
/* Test: png_set_quantize rejects palette arguments outside its limits. */
#define QUANTIZE_NCOLORS 300

static const struct
{
   int num_palette;
   int maximum_colors;
   int use_histogram;
   int full_quantize;
   int rejected;
} quantize_cases[] =
{
   /* Valid, including a maximum above 256, which skips the reduction. */
   {   1,   1, 0, 1, 0 },
   { 256, 256, 0, 0, 0 },
   { 200, 100, 1, 0, 0 },
   { 200, 100, 0, 1, 0 },
   {  10, 300, 0, 0, 0 },
   /* Palette length outside [1, 256]. */
   {   0,  10, 0, 1, 1 },
   {  -1,  10, 0, 0, 1 },
   { 257, 257, 0, 0, 1 },
   { 300, 300, 0, 1, 1 },
   { 300, 200, 1, 0, 1 },
   /* Maximum below 1. */
   {  10,   0, 1, 1, 1 },
   {  10,  -1, 1, 0, 1 }
};

static png_color quantize_palette[QUANTIZE_NCOLORS];
static png_uint_16 quantize_histogram[QUANTIZE_NCOLORS];
static int quantize_warnings;

static void PNGCBAPI
quantize_error(png_structp png_ptr, png_const_charp message)
{
   (void)message;
   png_longjmp(png_ptr, 1);
}

static void PNGCBAPI
quantize_warning(png_structp png_ptr, png_const_charp message)
{
   (void)png_ptr;
   (void)message;
   ++quantize_warnings;
}

/* Return 1 if png_set_quantize rejects the arguments of the given case,
 * with an error, or with a warning in benign-errors mode; return 0 if it
 * accepts them, and -1 if the case cannot run.
 */
static int
quantize_rejects(int index, int benign)
{
   png_structp png_ptr;
   int i;

   for (i = 0; i < QUANTIZE_NCOLORS; i++)
   {
      quantize_palette[i].red = (png_byte)i;
      quantize_palette[i].green = (png_byte)(i * 7);
      quantize_palette[i].blue = (png_byte)(i * 13);
      quantize_histogram[i] = (png_uint_16)(i + 1);
   }

   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
       NULL, quantize_error, quantize_warning);
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pnggetset: png_create_read_struct failed\n");
      return -1;
   }

#ifdef PNG_BENIGN_ERRORS_SUPPORTED
   png_set_benign_errors(png_ptr, benign);
#else
   (void)benign;
#endif
   quantize_warnings = 0;

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      return 1;
   }

   png_set_quantize(png_ptr, quantize_palette,
       quantize_cases[index].num_palette,
       quantize_cases[index].maximum_colors,
       quantize_cases[index].use_histogram != 0 ? quantize_histogram : NULL,
       quantize_cases[index].full_quantize);
   png_destroy_read_struct(&png_ptr, NULL, NULL);

   return quantize_warnings != 0;
}

static int
test_quantize_arguments(void)
{
   int index;
   int benign;
   int result = 0;

   for (index = 0;
        index < (int)(sizeof quantize_cases / sizeof quantize_cases[0]);
        index++)
   {
      for (benign = 0; benign <= 1; benign++)
      {
         int rejected = quantize_rejects(index, benign);

         if (rejected < 0)
            return 1;

         if (rejected != quantize_cases[index].rejected)
         {
            fprintf(stderr,
                "pnggetset: png_set_quantize(%d, %d, %s, %d) %s%s\n",
                quantize_cases[index].num_palette,
                quantize_cases[index].maximum_colors,
                quantize_cases[index].use_histogram != 0 ?
                    "histogram" : "NULL",
                quantize_cases[index].full_quantize,
                rejected != 0 ? "rejected valid arguments" :
                    "accepted invalid arguments",
                benign != 0 ? " in benign-errors mode" : "");
            result = 1;
         }
      }
   }

   return result;
}
#endif /* PNG_READ_QUANTIZE_SUPPORTED */

#if defined(PNG_READ_USER_TRANSFORM_SUPPORTED) && \
    defined(PNG_USER_TRANSFORM_PTR_SUPPORTED) && \
    defined(PNG_SEQUENTIAL_READ_SUPPORTED) && \
    defined(PNG_WRITE_SUPPORTED)
static void PNGCBAPI
user_transform_quiet_error(png_structp png_ptr, png_const_charp error_message)
{
   (void)error_message;
   png_longjmp(png_ptr, 1);
}

static void PNGCBAPI
expand_8_to_16_cb(png_structp png_ptr, png_row_infop row_info, png_bytep data)
{
   size_t count = (size_t)row_info->width * row_info->channels;
   size_t i;

   (void)png_ptr;

   for (i = count; i > 0; i--)
   {
      png_byte v = data[i - 1];
      data[(i - 1) * 2] = v;
      data[(i - 1) * 2 + 1] = v;
   }
}

static void PNGCBAPI
expand_gray_to_rgba_cb(png_structp png_ptr, png_row_infop row_info,
    png_bytep data)
{
   size_t i;

   (void)png_ptr;

   for (i = row_info->width; i > 0; i--)
   {
      png_byte g = data[i - 1];
      size_t dst = (i - 1) * 4;
      data[dst] = g;
      data[dst + 1] = g;
      data[dst + 2] = g;
      data[dst + 3] = 255;
   }
}

#if defined(PNG_READ_INTERLACING_SUPPORTED) && \
    defined(PNG_WRITE_INTERLACING_SUPPORTED)
static void PNGCBAPI
expand_rgb8_to_5ch16_cb(png_structp png_ptr, png_row_infop row_info,
    png_bytep data)
{
   size_t i;

   (void)png_ptr;

   for (i = row_info->width; i > 0; i--)
   {
      size_t src = (i - 1) * 3;
      size_t dst = (i - 1) * 10;
      png_byte r = data[src];
      png_byte g = data[src + 1];
      png_byte b = data[src + 2];

      data[dst + 0] = r;
      data[dst + 1] = r;
      data[dst + 2] = g;
      data[dst + 3] = g;
      data[dst + 4] = b;
      data[dst + 5] = b;
      data[dst + 6] = 0xff;
      data[dst + 7] = 0xff;
      data[dst + 8] = (png_byte)(r ^ g ^ b);
      data[dst + 9] = 0x5a;
   }
}
#endif /* READ_INTERLACING && WRITE_INTERLACING */

static void PNGCBAPI
overflow_row_info_cb(png_structp png_ptr, png_row_infop row_info,
    png_bytep data)
{
   (void)png_ptr;
   (void)data;
   row_info->bit_depth = 16;
   row_info->channels = 17;
}

#ifdef PNG_PROGRESSIVE_READ_SUPPORTED
typedef struct
{
   png_byte *rows[8];
   int depth;
   int channels;
   png_user_transform_ptr transform_fn;
   int interlace;
   int end_seen;
} prog_user_ctx;

static void PNGCBAPI
prog_user_info_cb(png_structp png_ptr, png_infop info_ptr)
{
   prog_user_ctx *ctx = (prog_user_ctx *)png_get_progressive_ptr(png_ptr);

   png_set_read_user_transform_fn(png_ptr, ctx->transform_fn);
   png_set_user_transform_info(png_ptr, NULL, ctx->depth, ctx->channels);
#if defined(PNG_READ_INTERLACING_SUPPORTED) && \
    defined(PNG_WRITE_INTERLACING_SUPPORTED)
   if (ctx->interlace != 0)
      (void)png_set_interlace_handling(png_ptr);
#endif
   png_read_update_info(png_ptr, info_ptr);
}

static void PNGCBAPI
prog_user_row_cb(png_structp png_ptr, png_bytep new_row, png_uint_32 row_num,
    int pass)
{
   prog_user_ctx *ctx = (prog_user_ctx *)png_get_progressive_ptr(png_ptr);

   (void)pass;
   if (new_row != NULL && row_num < 8)
      png_progressive_combine_row(png_ptr, ctx->rows[row_num], new_row);
}

static void PNGCBAPI
prog_user_end_cb(png_structp png_ptr, png_infop info_ptr)
{
   prog_user_ctx *ctx = (prog_user_ctx *)png_get_progressive_ptr(png_ptr);

   (void)info_ptr;
   ctx->end_seen = 1;
}
#endif /* PROGRESSIVE_READ */

static int
write_test_png(mem_buf *buf, png_uint_32 width, png_uint_32 height,
    int bit_depth, int color_type, int interlace_type,
    png_bytepp rows)
{
   png_structp png_ptr;
   png_infop info_ptr;

   buf->len = 0;
   buf->pos = 0;

   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, NULL, NULL);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
   {
      png_destroy_write_struct(&png_ptr, &info_ptr);
      return 1;
   }

   png_set_write_fn(png_ptr, buf, mem_write, mem_flush);
   png_set_IHDR(png_ptr, info_ptr, width, height, bit_depth, color_type,
       interlace_type, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
   png_write_info(png_ptr, info_ptr);
   png_write_image(png_ptr, rows);
   png_write_end(png_ptr, info_ptr);
   png_destroy_write_struct(&png_ptr, &info_ptr);
   return 0;
}

/* Test: read user transform row buffer sizing, interlace replication with
 * pixel_depth > 64, and rejection of pixel_depth > 255 overflow.
 */
static int
test_read_user_transform_row_sizing(void)
{
   mem_buf buf;
   png_structp png_ptr;
   png_infop info_ptr;
   size_t i;

   /* Case 1: depth-only user transform (depth=16, channels=0) on 8-bit RGB. */
   {
      png_byte in_row[32 * 3];
      png_byte *in_rows[1];
      png_byte out_row[32 * 6];
      size_t rowbytes;

      for (i = 0; i < sizeof in_row; i++)
         in_row[i] = (png_byte)(i * 3 + 7);
      in_rows[0] = in_row;

      if (write_test_png(&buf, 32, 1, 8, PNG_COLOR_TYPE_RGB,
          PNG_INTERLACE_NONE, in_rows) != 0)
      {
         fprintf(stderr, "pnggetset: failed writing RGB test PNG\n");
         return 1;
      }

      png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, NULL);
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
         fprintf(stderr,
             "pnggetset: depth-only user transform (16, 0) failed\n");
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      buf.pos = 0;
      png_set_read_fn(png_ptr, &buf, mem_read);
      png_read_info(png_ptr, info_ptr);
      png_set_read_user_transform_fn(png_ptr, expand_8_to_16_cb);
      png_set_user_transform_info(png_ptr, NULL, 16, 0);
      png_read_update_info(png_ptr, info_ptr);

      rowbytes = png_get_rowbytes(png_ptr, info_ptr);
      if (rowbytes != sizeof out_row)
      {
         fprintf(stderr,
             "pnggetset: depth-only rowbytes %lu != %lu\n",
             (unsigned long)rowbytes, (unsigned long)sizeof out_row);
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      png_read_row(png_ptr, out_row, NULL);
      png_read_end(png_ptr, NULL);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

      for (i = 0; i < sizeof in_row; i++)
      {
         if (out_row[i * 2] != in_row[i] || out_row[i * 2 + 1] != in_row[i])
         {
            fprintf(stderr, "pnggetset: depth-only output mismatch\n");
            return 1;
         }
      }
   }

   /* Case 2: channels-only user transform (depth=0, channels=4) on 8-bit Gray.
    */
   {
      png_byte in_row[32];
      png_byte *in_rows[1];
      png_byte out_row[32 * 4];
      size_t rowbytes;

      for (i = 0; i < sizeof in_row; i++)
         in_row[i] = (png_byte)(i * 7 + 3);
      in_rows[0] = in_row;

      if (write_test_png(&buf, 32, 1, 8, PNG_COLOR_TYPE_GRAY,
          PNG_INTERLACE_NONE, in_rows) != 0)
      {
         fprintf(stderr, "pnggetset: failed writing Gray test PNG\n");
         return 1;
      }

      png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, NULL);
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
         fprintf(stderr,
             "pnggetset: channels-only user transform (0, 4) failed\n");
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      buf.pos = 0;
      png_set_read_fn(png_ptr, &buf, mem_read);
      png_read_info(png_ptr, info_ptr);
      png_set_read_user_transform_fn(png_ptr, expand_gray_to_rgba_cb);
      png_set_user_transform_info(png_ptr, NULL, 0, 4);
      png_read_update_info(png_ptr, info_ptr);

      rowbytes = png_get_rowbytes(png_ptr, info_ptr);
      if (rowbytes != sizeof out_row)
      {
         fprintf(stderr,
             "pnggetset: channels-only rowbytes %lu != %lu\n",
             (unsigned long)rowbytes, (unsigned long)sizeof out_row);
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      png_read_row(png_ptr, out_row, NULL);
      png_read_end(png_ptr, NULL);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

      for (i = 0; i < sizeof in_row; i++)
      {
         png_byte g = in_row[i];
         if (out_row[i * 4] != g || out_row[i * 4 + 1] != g ||
             out_row[i * 4 + 2] != g || out_row[i * 4 + 3] != 255)
         {
            fprintf(stderr, "pnggetset: channels-only output mismatch\n");
            return 1;
         }
      }
   }

#ifdef PNG_READ_GRAY_TO_RGB_SUPPORTED
   /* Case 3: built-in gray-to-RGB plus depth-only user transform (16, 0). */
   {
      png_byte in_row[32];
      png_byte *in_rows[1];
      png_byte out_row[32 * 6];
      size_t rowbytes;

      for (i = 0; i < sizeof in_row; i++)
         in_row[i] = (png_byte)(i * 5 + 11);
      in_rows[0] = in_row;

      if (write_test_png(&buf, 32, 1, 8, PNG_COLOR_TYPE_GRAY,
          PNG_INTERLACE_NONE, in_rows) != 0)
         return 1;

      png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, NULL);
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
         fprintf(stderr,
             "pnggetset: gray_to_rgb + user transform (16, 0) failed\n");
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      buf.pos = 0;
      png_set_read_fn(png_ptr, &buf, mem_read);
      png_read_info(png_ptr, info_ptr);
      png_set_gray_to_rgb(png_ptr);
      png_set_read_user_transform_fn(png_ptr, expand_8_to_16_cb);
      png_set_user_transform_info(png_ptr, NULL, 16, 0);
      png_read_update_info(png_ptr, info_ptr);

      rowbytes = png_get_rowbytes(png_ptr, info_ptr);
      if (rowbytes != sizeof out_row)
      {
         fprintf(stderr,
             "pnggetset: gray_to_rgb + (16, 0) rowbytes %lu != %lu\n",
             (unsigned long)rowbytes, (unsigned long)sizeof out_row);
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      png_read_row(png_ptr, out_row, NULL);
      png_read_end(png_ptr, NULL);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

      for (i = 0; i < sizeof in_row; i++)
      {
         png_byte g = in_row[i];
         size_t j;
         for (j = 0; j < 6; j++)
         {
            if (out_row[i * 6 + j] != g)
            {
               fprintf(stderr,
                   "pnggetset: gray_to_rgb + (16, 0) output mismatch\n");
               return 1;
            }
         }
      }
   }

#  if defined(PNG_READ_BACKGROUND_SUPPORTED) && \
      defined(PNG_READ_QUANTIZE_SUPPORTED) && \
      defined(PNG_READ_tRNS_SUPPORTED) && \
      defined(PNG_WRITE_tRNS_SUPPORTED) && \
      defined(PNG_FIXED_POINT_SUPPORTED)
   /* Case 3b: 8-bit GRAY + tRNS + background(need_expand=1) + gray_to_rgb +
    * quantize(full=1) + depth-only user transform (16, 0).  With
    * PNG_BACKGROUND_IS_GRAY set, png_do_gray_to_rgb runs after png_do_quantize,
    * so quantize is skipped on the grayscale row and the user transform
    * receives 3-channel RGB (48 bpp after widening to 16-bit), not 1-channel
    * palette data.
    */
   {
      png_byte in_row[32];
      png_byte out_row[32 * 6];
      png_color_16 trans_color;
      png_color_16 bg_color;
      png_color qpal[4] = {
         {   0,   0,   0 },
         {  85,  85,  85 },
         { 170, 170, 170 },
         { 255, 255, 255 }
      };

      for (i = 0; i < sizeof in_row; i++)
         in_row[i] = (png_byte)((i == 0) ? 0 : (i * 5 + 11));

      memset(&trans_color, 0, sizeof trans_color);
      trans_color.gray = 0;
      memset(&bg_color, 0, sizeof bg_color);
      bg_color.gray = 0x80;

      /* Write an 8-bit GRAY PNG with tRNS into mem_buf. */
      buf.len = 0;
      buf.pos = 0;
      png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, NULL);
      if (png_ptr == NULL)
         return 1;
      info_ptr = png_create_info_struct(png_ptr);
      if (info_ptr == NULL)
      {
         png_destroy_write_struct(&png_ptr, NULL);
         return 1;
      }
      if (setjmp(png_jmpbuf(png_ptr)))
      {
         png_destroy_write_struct(&png_ptr, &info_ptr);
         return 1;
      }
      png_set_write_fn(png_ptr, &buf, mem_write, mem_flush);
      png_set_IHDR(png_ptr, info_ptr, 32, 1, 8, PNG_COLOR_TYPE_GRAY,
          PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
      png_set_tRNS(png_ptr, info_ptr, NULL, 1, &trans_color);
      png_write_info(png_ptr, info_ptr);
      png_write_row(png_ptr, in_row);
      png_write_end(png_ptr, info_ptr);
      png_destroy_write_struct(&png_ptr, &info_ptr);

      /* Read back with background + gray_to_rgb + quantize + user(16, 0). */
      png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, NULL);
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
         fprintf(stderr,
             "pnggetset: gray+tRNS+bg+gray_to_rgb+quantize+(16, 0) failed\n");
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      buf.pos = 0;
      png_set_read_fn(png_ptr, &buf, mem_read);
      png_read_info(png_ptr, info_ptr);
      png_set_background_fixed(png_ptr, &bg_color,
          PNG_BACKGROUND_GAMMA_SCREEN, 1, PNG_FP_1);
      png_set_gray_to_rgb(png_ptr);
      png_set_quantize(png_ptr, qpal, 4, 4, NULL, 1);
      png_set_read_user_transform_fn(png_ptr, expand_8_to_16_cb);
      png_set_user_transform_info(png_ptr, NULL, 16, 0);
      png_start_read_image(png_ptr);
      png_read_row(png_ptr, out_row, NULL);
      png_read_end(png_ptr, NULL);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

      for (i = 0; i < sizeof in_row; i++)
      {
         png_byte expected = (png_byte)((i == 0) ? 0x80 : in_row[i]);
         size_t j;
         for (j = 0; j < 6; j++)
         {
            if (out_row[i * 6 + j] != expected)
            {
               fprintf(stderr,
                   "pnggetset: gray+tRNS+bg+gray_to_rgb+quantize+(16, 0) "
                   "mismatch at pixel %lu\n", (unsigned long)i);
               return 1;
            }
         }
      }
   }
#  endif /* READ_BACKGROUND && READ_QUANTIZE && READ_tRNS && WRITE_tRNS && FIXED_POINT */
#endif /* READ_GRAY_TO_RGB */

#if defined(PNG_READ_INTERLACING_SUPPORTED) && \
    defined(PNG_WRITE_INTERLACING_SUPPORTED)
   /* Case 4: interlaced PNG with user transform pixel_depth > 64 (16*5 = 80).
    */
   {
      png_byte in_img[8][8 * 3];
      png_byte *in_rows[8];
      png_byte out_img[8][8 * 10];
      png_byte *out_rows[8];
      size_t y, x;
      size_t rowbytes;

      for (y = 0; y < 8; y++)
      {
         in_rows[y] = in_img[y];
         out_rows[y] = out_img[y];
         for (x = 0; x < 8; x++)
         {
            in_img[y][x * 3 + 0] = (png_byte)(y * 16 + x);
            in_img[y][x * 3 + 1] = (png_byte)(y * 8 + x * 3);
            in_img[y][x * 3 + 2] = (png_byte)(255 - y * 10 - x * 5);
         }
      }

      if (write_test_png(&buf, 8, 8, 8, PNG_COLOR_TYPE_RGB,
          PNG_INTERLACE_ADAM7, in_rows) != 0)
      {
         fprintf(stderr, "pnggetset: failed writing interlaced test PNG\n");
         return 1;
      }

      png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, NULL);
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
         fprintf(stderr,
             "pnggetset: interlaced user transform (16, 5) failed\n");
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      buf.pos = 0;
      png_set_read_fn(png_ptr, &buf, mem_read);
      png_read_info(png_ptr, info_ptr);
      png_set_read_user_transform_fn(png_ptr, expand_rgb8_to_5ch16_cb);
      png_set_user_transform_info(png_ptr, NULL, 16, 5);
      (void)png_set_interlace_handling(png_ptr);
      png_read_update_info(png_ptr, info_ptr);

      rowbytes = png_get_rowbytes(png_ptr, info_ptr);
      if (rowbytes != 8 * 10)
      {
         fprintf(stderr,
             "pnggetset: interlaced (16, 5) rowbytes %lu != 80\n",
             (unsigned long)rowbytes);
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      png_read_image(png_ptr, out_rows);
      png_read_end(png_ptr, NULL);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

      for (y = 0; y < 8; y++)
      {
         for (x = 0; x < 8; x++)
         {
            png_byte r = in_img[y][x * 3 + 0];
            png_byte g = in_img[y][x * 3 + 1];
            png_byte b = in_img[y][x * 3 + 2];
            const png_byte *p = &out_img[y][x * 10];

            if (p[0] != r || p[1] != r || p[2] != g || p[3] != g ||
                p[4] != b || p[5] != b || p[6] != 0xff || p[7] != 0xff ||
                p[8] != (png_byte)(r ^ g ^ b) || p[9] != 0x5a)
            {
               fprintf(stderr,
                   "pnggetset: interlaced (16, 5) output mismatch at (%lu,%lu)\n",
                   (unsigned long)x, (unsigned long)y);
               return 1;
            }
         }
      }
   }
#endif /* READ_INTERLACING && WRITE_INTERLACING */

   /* Case 5: overflowing user transform pixel_depth (> 255) must be rejected
    * instead of silently truncating in png_byte.
    */
   {
      static const int overflow_channels[] = { 16, 17 };
      png_byte in_row[4 * 3];
      png_byte *in_rows[1];
      size_t k;

      memset(in_row, 0x42, sizeof in_row);
      in_rows[0] = in_row;

      if (write_test_png(&buf, 4, 1, 8, PNG_COLOR_TYPE_RGB,
          PNG_INTERLACE_NONE, in_rows) != 0)
         return 1;

      for (k = 0; k < sizeof overflow_channels / sizeof overflow_channels[0];
           k++)
      {
         int errored = 0;

         png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
             NULL, user_transform_quiet_error, NULL);
         if (png_ptr == NULL)
            return 1;
         info_ptr = png_create_info_struct(png_ptr);
         if (info_ptr == NULL)
         {
            png_destroy_read_struct(&png_ptr, NULL, NULL);
            return 1;
         }

         if (setjmp(png_jmpbuf(png_ptr)))
            errored = 1;
         else
         {
            buf.pos = 0;
            png_set_read_fn(png_ptr, &buf, mem_read);
            png_read_info(png_ptr, info_ptr);
            png_set_read_user_transform_fn(png_ptr, expand_8_to_16_cb);
            png_set_user_transform_info(png_ptr, NULL, 16,
                overflow_channels[k]);
            png_read_update_info(png_ptr, info_ptr);
         }

         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

         if (!errored)
         {
            fprintf(stderr,
                "pnggetset: pixel_depth 16*%d (> 255) was not rejected\n",
                overflow_channels[k]);
            return 1;
         }
      }

      /* Also verify callback-driven row_info pixel_depth overflow (> 255)
       * is rejected in png_do_read_transformations rather than truncating.
       */
      {
         int errored = 0;
         png_byte out_row[4 * 3];

         png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
             NULL, user_transform_quiet_error, NULL);
         if (png_ptr == NULL)
            return 1;
         info_ptr = png_create_info_struct(png_ptr);
         if (info_ptr == NULL)
         {
            png_destroy_read_struct(&png_ptr, NULL, NULL);
            return 1;
         }

         if (setjmp(png_jmpbuf(png_ptr)))
            errored = 1;
         else
         {
            buf.pos = 0;
            png_set_read_fn(png_ptr, &buf, mem_read);
            png_read_info(png_ptr, info_ptr);
            png_set_read_user_transform_fn(png_ptr, overflow_row_info_cb);
            png_read_update_info(png_ptr, info_ptr);
            png_read_row(png_ptr, out_row, NULL);
         }

         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

         if (!errored)
         {
            fprintf(stderr,
                "pnggetset: callback row_info pixel_depth 16*17 was not rejected\n");
            return 1;
         }
      }
   }

#ifdef PNG_PROGRESSIVE_READ_SUPPORTED
   /* Case 6: progressive reader with depth-only (16, 0) and interlaced
    * pixel_depth > 64 (16, 5).
    */
   {
      png_byte in_row[32 * 3];
      png_byte *in_rows[1];
      png_byte out_row[32 * 6];
      prog_user_ctx ctx;

      for (i = 0; i < sizeof in_row; i++)
         in_row[i] = (png_byte)(i * 3 + 7);
      in_rows[0] = in_row;

      if (write_test_png(&buf, 32, 1, 8, PNG_COLOR_TYPE_RGB,
          PNG_INTERLACE_NONE, in_rows) != 0)
         return 1;

      memset(&ctx, 0, sizeof ctx);
      ctx.rows[0] = out_row;
      ctx.depth = 16;
      ctx.channels = 0;
      ctx.transform_fn = expand_8_to_16_cb;
      ctx.interlace = 0;

      png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, NULL);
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
         fprintf(stderr,
             "pnggetset: progressive depth-only (16, 0) failed\n");
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      png_set_progressive_read_fn(png_ptr, &ctx, prog_user_info_cb,
          prog_user_row_cb, prog_user_end_cb);
      png_process_data(png_ptr, info_ptr, buf.data, buf.len);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

      if (!ctx.end_seen)
         return 1;
      for (i = 0; i < sizeof in_row; i++)
      {
         if (out_row[i * 2] != in_row[i] || out_row[i * 2 + 1] != in_row[i])
         {
            fprintf(stderr, "pnggetset: progressive (16, 0) mismatch\n");
            return 1;
         }
      }
   }

#  if defined(PNG_READ_INTERLACING_SUPPORTED) && \
      defined(PNG_WRITE_INTERLACING_SUPPORTED)
   {
      png_byte in_img[8][8 * 3];
      png_byte *in_rows[8];
      png_byte out_img[8][8 * 10];
      prog_user_ctx ctx;
      size_t y, x;

      memset(&ctx, 0, sizeof ctx);
      for (y = 0; y < 8; y++)
      {
         in_rows[y] = in_img[y];
         ctx.rows[y] = out_img[y];
         for (x = 0; x < 8; x++)
         {
            in_img[y][x * 3 + 0] = (png_byte)(y * 16 + x);
            in_img[y][x * 3 + 1] = (png_byte)(y * 8 + x * 3);
            in_img[y][x * 3 + 2] = (png_byte)(255 - y * 10 - x * 5);
         }
      }

      if (write_test_png(&buf, 8, 8, 8, PNG_COLOR_TYPE_RGB,
          PNG_INTERLACE_ADAM7, in_rows) != 0)
         return 1;

      ctx.depth = 16;
      ctx.channels = 5;
      ctx.transform_fn = expand_rgb8_to_5ch16_cb;
      ctx.interlace = 1;

      png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, NULL);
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
         fprintf(stderr,
             "pnggetset: progressive interlaced (16, 5) failed\n");
         png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
         return 1;
      }

      png_set_progressive_read_fn(png_ptr, &ctx, prog_user_info_cb,
          prog_user_row_cb, prog_user_end_cb);
      png_process_data(png_ptr, info_ptr, buf.data, buf.len);
      png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

      if (!ctx.end_seen)
         return 1;
      for (y = 0; y < 8; y++)
      {
         for (x = 0; x < 8; x++)
         {
            png_byte r = in_img[y][x * 3 + 0];
            png_byte g = in_img[y][x * 3 + 1];
            png_byte b = in_img[y][x * 3 + 2];
            const png_byte *p = &out_img[y][x * 10];

            if (p[0] != r || p[1] != r || p[2] != g || p[3] != g ||
                p[4] != b || p[5] != b || p[6] != 0xff || p[7] != 0xff ||
                p[8] != (png_byte)(r ^ g ^ b) || p[9] != 0x5a)
            {
               fprintf(stderr,
                   "pnggetset: progressive interlaced (16, 5) mismatch\n");
               return 1;
            }
         }
      }
   }
#  endif /* READ_INTERLACING && WRITE_INTERLACING */
#endif /* PROGRESSIVE_READ */

   return 0;
}
#endif /* READ_USER_TRANSFORM && USER_TRANSFORM_PTR && SEQUENTIAL_READ && WRITE */

int
main(void)
{
   int result = 0;

   printf("Testing PLTE get-then-set roundtrip... ");
   fflush(stdout);
   if (test_plte_roundtrip() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");

#ifdef PNG_hIST_SUPPORTED
   printf("Testing hIST get-then-set roundtrip... ");
   fflush(stdout);
   if (test_hist_roundtrip() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

#ifdef PNG_tRNS_SUPPORTED
   printf("Testing tRNS get-then-set roundtrip... ");
   fflush(stdout);
   if (test_trns_roundtrip() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

#ifdef PNG_TEXT_SUPPORTED
   printf("Testing tEXt get-then-set roundtrip... ");
   fflush(stdout);
   if (test_text_roundtrip() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

#ifdef PNG_sPLT_SUPPORTED
   printf("Testing sPLT get-then-set roundtrip... ");
   fflush(stdout);
   if (test_splt_roundtrip() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

#ifdef PNG_STORE_UNKNOWN_CHUNKS_SUPPORTED
   printf("Testing unknown chunks get-then-set roundtrip... ");
   fflush(stdout);
   if (test_unknown_roundtrip() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

   printf("Testing PLTE sync after gamma correction... ");
   fflush(stdout);
   if (test_plte_palette_sync() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");

#ifdef PNG_READ_QUANTIZE_SUPPORTED
   printf("Testing png_set_quantize argument checks... ");
   fflush(stdout);
   if (test_quantize_arguments() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

#if defined(PNG_READ_USER_TRANSFORM_SUPPORTED) && \
    defined(PNG_USER_TRANSFORM_PTR_SUPPORTED) && \
    defined(PNG_SEQUENTIAL_READ_SUPPORTED) && \
    defined(PNG_WRITE_SUPPORTED)
   printf("Testing read user transform row sizing... ");
   fflush(stdout);
   if (test_read_user_transform_row_sizing() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

   return result;
}
