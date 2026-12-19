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

static void PNGCBAPI
silent_error_fn(png_structp png_ptr, png_const_charp msg)
{
   (void)msg;
   png_longjmp(png_ptr, 1);
}

static void PNGCBAPI
silent_warn_fn(png_structp png_ptr, png_const_charp msg)
{
   (void)png_ptr;
   (void)msg;
}

#ifdef PNG_USER_MEM_SUPPORTED
typedef struct
{
   size_t fail_size;
} oom_ctl;

static void * PNGCBAPI
oom_malloc_fn(png_structp png_ptr, size_t size)
{
   oom_ctl *ctl = (oom_ctl *)png_get_mem_ptr(png_ptr);

   if (ctl != NULL && ctl->fail_size != 0 && size == ctl->fail_size)
      return NULL;

   return malloc(size);
}

static void PNGCBAPI
oom_free_fn(png_structp png_ptr, void *ptr)
{
   (void)png_ptr;
   free(ptr);
}
#endif /* PNG_USER_MEM_SUPPORTED */

#ifdef PNG_TEXT_SUPPORTED
/* Test: error paths after info_ptr->text reallocation must not leak old_text.
 */
static int
test_text_error_no_leak(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_text t1;
   png_text t2[9];
   int i;
   int got_error;

   memset(&t1, 0, sizeof t1);
   t1.compression = PNG_TEXT_COMPRESSION_NONE;
   t1.key = (png_charp)"Key0";
   t1.text = (png_charp)"Val0";

   /* Case 1: invalid compression mode when reallocating info_ptr->text. */
   memset(t2, 0, sizeof t2);
   for (i = 0; i < 9; i++)
   {
      t2[i].compression = PNG_TEXT_COMPRESSION_NONE;
      t2[i].key = (png_charp)"Key";
      t2[i].text = (png_charp)"Val";
   }
   t2[0].compression = PNG_TEXT_COMPRESSION_LAST;

   got_error = 0;
   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, silent_error_fn, silent_warn_fn);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
      got_error = 1;
   else
   {
      png_set_text(png_ptr, info_ptr, &t1, 1);
      png_set_text(png_ptr, info_ptr, t2, 9);
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   if (!got_error)
   {
      fprintf(stderr,
          "pnggetset: expected png_error for invalid text compression\n");
      return 1;
   }

#ifdef PNG_USER_MEM_SUPPORTED
   /* Case 2: OOM allocating textp->key after reallocating info_ptr->text. */
   {
      oom_ctl ctl;

      ctl.fail_size = 0;
      t2[0].compression = PNG_TEXT_COMPRESSION_NONE;
      t2[0].key = (png_charp)"OomTestKey";
      t2[0].text = (png_charp)"OomTestPayload1234567890";

      got_error = 0;
      png_ptr = png_create_write_struct_2(PNG_LIBPNG_VER_STRING,
          NULL, silent_error_fn, silent_warn_fn, &ctl, oom_malloc_fn,
          oom_free_fn);
      if (png_ptr == NULL)
         return 1;

      info_ptr = png_create_info_struct(png_ptr);
      if (info_ptr == NULL)
      {
         png_destroy_write_struct(&png_ptr, NULL);
         return 1;
      }

      if (setjmp(png_jmpbuf(png_ptr)))
         got_error = 1;
      else
      {
         png_set_text(png_ptr, info_ptr, &t1, 1);
         ctl.fail_size = strlen(t2[0].key) + strlen(t2[0].text) + 4;
         png_set_text(png_ptr, info_ptr, t2, 9);
      }

      png_destroy_write_struct(&png_ptr, &info_ptr);
      if (!got_error)
      {
         fprintf(stderr,
             "pnggetset: expected png_error for text OOM after realloc\n");
         return 1;
      }
   }
#endif /* PNG_USER_MEM_SUPPORTED */

   return 0;
}
#endif /* PNG_TEXT_SUPPORTED */

#ifdef PNG_sPLT_SUPPORTED
/* Test: invalid sPLT entry must not leak old_spalettes on error and must not
 * drop subsequent valid entries when benign errors warn.
 */
static int
test_splt_error_and_skip(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_sPLT_entry entry;
   png_sPLT_t s1;
   png_sPLT_t s2[2];
   int got_error;

   entry.red = 10;
   entry.green = 20;
   entry.blue = 30;
   entry.alpha = 255;
   entry.frequency = 1;

   s1.name = (png_charp)"pal1";
   s1.depth = 8;
   s1.entries = &entry;
   s1.nentries = 1;

   s2[0].name = NULL;
   s2[0].depth = 8;
   s2[0].entries = &entry;
   s2[0].nentries = 1;

   s2[1].name = (png_charp)"pal2";
   s2[1].depth = 8;
   s2[1].entries = &entry;
   s2[1].nentries = 1;

   /* Case 1: default mode raises png_error without leaking old_spalettes. */
   got_error = 0;
   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, silent_error_fn, silent_warn_fn);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
      got_error = 1;
   else
   {
      png_set_sPLT(png_ptr, info_ptr, &s1, 1);
      png_set_sPLT(png_ptr, info_ptr, s2, 2);
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   if (!got_error)
   {
      fprintf(stderr, "pnggetset: expected png_error for invalid sPLT\n");
      return 1;
   }

#ifdef PNG_BENIGN_ERRORS_SUPPORTED
   /* Case 2: warn mode skips the invalid entry and still copies pal2. */
   {
      png_sPLT_tp got = NULL;
      int n;

      png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
          NULL, NULL, silent_warn_fn);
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

      png_set_benign_errors(png_ptr, 1);
      png_set_sPLT(png_ptr, info_ptr, &s1, 1);
      png_set_sPLT(png_ptr, info_ptr, s2, 2);
      n = png_get_sPLT(png_ptr, info_ptr, &got);
      if (n != 2 || got == NULL || strcmp(got[1].name, "pal2") != 0)
      {
         fprintf(stderr,
             "pnggetset: expected 2 sPLT entries with pal2, got %d\n", n);
         png_destroy_write_struct(&png_ptr, &info_ptr);
         return 1;
      }

      png_destroy_write_struct(&png_ptr, &info_ptr);
   }
#endif /* PNG_BENIGN_ERRORS_SUPPORTED */

   return 0;
}
#endif /* PNG_sPLT_SUPPORTED */

#ifdef PNG_STORE_UNKNOWN_CHUNKS_SUPPORTED
/* Test: error paths after info_ptr->unknown_chunks reallocation must not leak
 * old_unknowns.
 */
static int
test_unknown_error_no_leak(void)
{
   png_structp png_ptr;
   png_infop info_ptr;
   png_byte d1[4] = { 1, 2, 3, 4 };
   png_unknown_chunk u1;
   png_unknown_chunk u2;
   int got_error;

   memset(&u1, 0, sizeof u1);
   memcpy(u1.name, "tEsT", 5);
   u1.data = d1;
   u1.size = sizeof d1;
   u1.location = PNG_HAVE_IHDR;

   /* Case 1: invalid location after reallocating info_ptr->unknown_chunks. */
   memset(&u2, 0, sizeof u2);
   memcpy(u2.name, "tEsU", 5);
   u2.data = d1;
   u2.size = sizeof d1;
   u2.location = 0;

   got_error = 0;
   png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING,
       NULL, silent_error_fn, silent_warn_fn);
   if (png_ptr == NULL)
      return 1;

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_write_struct(&png_ptr, NULL);
      return 1;
   }

   if (setjmp(png_jmpbuf(png_ptr)))
      got_error = 1;
   else
   {
      png_set_unknown_chunks(png_ptr, info_ptr, &u1, 1);
      png_set_unknown_chunks(png_ptr, info_ptr, &u2, 1);
   }

   png_destroy_write_struct(&png_ptr, &info_ptr);
   if (!got_error)
   {
      fprintf(stderr,
          "pnggetset: expected png_error for invalid unknown chunk location\n");
      return 1;
   }

#ifdef PNG_USER_MEM_SUPPORTED
   /* Case 2: OOM allocating np->data after reallocating unknown_chunks. */
   {
      oom_ctl ctl;
      png_byte d2[77];

      memset(d2, 0x42, sizeof d2);
      u2.data = d2;
      u2.size = sizeof d2;
      u2.location = PNG_HAVE_IHDR;
      ctl.fail_size = 0;

      got_error = 0;
      png_ptr = png_create_write_struct_2(PNG_LIBPNG_VER_STRING,
          NULL, silent_error_fn, silent_warn_fn, &ctl, oom_malloc_fn,
          oom_free_fn);
      if (png_ptr == NULL)
         return 1;

      info_ptr = png_create_info_struct(png_ptr);
      if (info_ptr == NULL)
      {
         png_destroy_write_struct(&png_ptr, NULL);
         return 1;
      }

      if (setjmp(png_jmpbuf(png_ptr)))
         got_error = 1;
      else
      {
         png_set_unknown_chunks(png_ptr, info_ptr, &u1, 1);
         ctl.fail_size = sizeof d2;
         png_set_unknown_chunks(png_ptr, info_ptr, &u2, 1);
      }

      png_destroy_write_struct(&png_ptr, &info_ptr);
      if (!got_error)
      {
         fprintf(stderr,
             "pnggetset: expected png_error for unknown chunk OOM\n");
         return 1;
      }
   }
#endif /* PNG_USER_MEM_SUPPORTED */

   return 0;
}
#endif /* PNG_STORE_UNKNOWN_CHUNKS_SUPPORTED */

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

#ifdef PNG_TEXT_SUPPORTED
   printf("Testing tEXt error paths without leaks... ");
   fflush(stdout);
   if (test_text_error_no_leak() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

#ifdef PNG_sPLT_SUPPORTED
   printf("Testing sPLT error path and entry skipping... ");
   fflush(stdout);
   if (test_splt_error_and_skip() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

#ifdef PNG_STORE_UNKNOWN_CHUNKS_SUPPORTED
   printf("Testing unknown chunk error paths without leaks... ");
   fflush(stdout);
   if (test_unknown_error_no_leak() != 0)
   {
      printf("FAIL\n");
      result = 1;
   }
   else
      printf("PASS\n");
#endif

   return result;
}
