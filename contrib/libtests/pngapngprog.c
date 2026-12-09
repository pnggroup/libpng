/* pngapngprog.c
 *
 * Copyright (c) 2026 Yan Chen
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 *
 * Verify chunk boundaries, O(1) unexpected-chunk streaming, non-APNG fallback
 * parity with the sequential reader, and per-frame inflate stream resets in
 * the progressive APNG reader:
 *
 * 1. An unexpected non-fdAT chunk inside a frame's fdAT sequence must stream
 *    its body through CRC calculation in O(1) memory (without accumulating
 *    the body in save_buffer), validate the trailing CRC for both ancillary
 *    and critical chunks, preserve in-flight inflate state across mid-row
 *    splits, terminate cleanly on truncated 0x7fffffff lengths, and reject
 *    < 4-byte fdAT chunks before subtracting 4.
 *
 * 2. A premature IEND between APNG frames must raise a libpng error rather
 *    than being discarded as an unexpected chunk and allowing trailing bytes
 *    after IEND to be parsed.
 *
 * 3. A progressive reader that did not call png_set_progressive_frame_fn must
 *    match the sequential reader: post-IDAT text chunks are preserved, IHDR
 *    dimensions remain intact, subsequent fcTL/fdAT chunks are skipped without
 *    error, pre-IDAT fdAT invokes png_handle_fdAT, extra post-text IDAT warns
 *    normally, and end_fn is invoked on IEND.
 *
 * 4. png_progressive_read_reset must detach buffers, release any prior IDAT
 *    claim, and claim the inflate stream via png_inflate_claim so a later
 *    frame can expand to a larger zlib window (verified with a real LZ77
 *    back-reference beyond the first frame's 512-byte window), invalid CINFO
 *    headers are checked on fdAT frames, PNG_IGNORE_ADLER32 and
 *    PNG_MAXIMUM_INFLATE_WINDOW remain active across frames, back-to-back fcTL
 *    chunks do not hit a zowner conflict, and resets after trailing IDAT bytes
 *    never dereference freed input buffers.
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

/* Automake uses exit status 77 for skipped tests; CMake detects the skip
 * message via SKIP_REGULAR_EXPRESSION and expects exit status 0.
 */
#if defined(HAVE_CONFIG_H)
#  define SKIP 77
#else
#  define SKIP 0
#endif

#if defined(PNG_READ_APNG_SUPPORTED) && \
    defined(PNG_PROGRESSIVE_READ_SUPPORTED) && \
    defined(PNG_BENIGN_ERRORS_SUPPORTED)

static png_uint_32 crc_table[256];

static void
make_crc_table(void)
{
   unsigned int n;

   for (n = 0; n < 256U; ++n)
   {
      png_uint_32 c = (png_uint_32)n;
      int k;

      for (k = 0; k < 8; ++k)
      {
         if ((c & 1U) != 0)
            c = (png_uint_32)0xedb88320U ^ (c >> 1);
         else
            c >>= 1;
      }
      crc_table[n] = c;
   }
}

typedef struct
{
   png_byte *data;
   size_t size;
   size_t cap;
} byte_buf;

static void
buf_init(byte_buf *b)
{
   b->data = NULL;
   b->size = 0;
   b->cap = 0;
}

static void
buf_free(byte_buf *b)
{
   free(b->data);
   b->data = NULL;
   b->size = 0;
   b->cap = 0;
}

static void
buf_append(byte_buf *b, const void *src, size_t n)
{
   size_t max_sz = (size_t)-1;

   if (n == 0)
      return;

   if (n > max_sz - b->size)
   {
      fprintf(stderr, "pngapngprog: buffer size overflow\n");
      exit(1);
   }

   if (b->size + n > b->cap)
   {
      size_t need = b->size + n;
      size_t new_cap = (b->cap == 0) ? 256 : b->cap;
      png_byte *next;

      while (new_cap < need)
      {
         if (new_cap > max_sz / 2)
         {
            new_cap = need;
            break;
         }
         new_cap *= 2;
      }

      next = (png_byte *)realloc(b->data, new_cap);
      if (next == NULL)
      {
         fprintf(stderr, "pngapngprog: out of memory\n");
         exit(1);
      }
      b->data = next;
      b->cap = new_cap;
   }

   memcpy(b->data + b->size, src, n);
   b->size += n;
}

static void
buf_u32(byte_buf *b, png_uint_32 v)
{
   png_byte tmp[4];

   tmp[0] = (png_byte)((v >> 24) & 0xffU);
   tmp[1] = (png_byte)((v >> 16) & 0xffU);
   tmp[2] = (png_byte)((v >> 8) & 0xffU);
   tmp[3] = (png_byte)(v & 0xffU);
   buf_append(b, tmp, 4);
}

static png_uint_32
ieee_crc32(png_uint_32 crc, const png_byte *buf, size_t len)
{
   size_t i;

   crc = ~crc;
   for (i = 0; i < len; ++i)
      crc = crc_table[(crc ^ (png_uint_32)buf[i]) & 0xffU] ^ (crc >> 8);
   return ~crc;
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

static void
append_sig(byte_buf *b)
{
   static const png_byte sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};

   buf_append(b, sig, sizeof sig);
}

static void
append_chunk(byte_buf *b, const char tag[4], const void *data, size_t len)
{
   png_uint_32 crc;

   buf_u32(b, (png_uint_32)len);
   buf_append(b, tag, 4);
   if (len > 0)
      buf_append(b, data, len);

   crc = ieee_crc32(0U, (const png_byte *)tag, 4);
   if (len > 0)
      crc = ieee_crc32(crc, (const png_byte *)data, len);
   buf_u32(b, crc);
}

static void
append_ihdr(byte_buf *b, png_uint_32 w, png_uint_32 h)
{
   png_byte d[13];

   d[0] = (png_byte)((w >> 24) & 0xffU);
   d[1] = (png_byte)((w >> 16) & 0xffU);
   d[2] = (png_byte)((w >> 8) & 0xffU);
   d[3] = (png_byte)(w & 0xffU);
   d[4] = (png_byte)((h >> 24) & 0xffU);
   d[5] = (png_byte)((h >> 16) & 0xffU);
   d[6] = (png_byte)((h >> 8) & 0xffU);
   d[7] = (png_byte)(h & 0xffU);
   d[8] = 8;  /* bit depth */
   d[9] = 2;  /* RGB */
   d[10] = 0; /* compression */
   d[11] = 0; /* filter */
   d[12] = 0; /* interlace */
   append_chunk(b, "IHDR", d, sizeof d);
}

static void
append_actl(byte_buf *b, png_uint_32 num_frames, png_uint_32 num_plays)
{
   png_byte d[8];

   d[0] = (png_byte)((num_frames >> 24) & 0xffU);
   d[1] = (png_byte)((num_frames >> 16) & 0xffU);
   d[2] = (png_byte)((num_frames >> 8) & 0xffU);
   d[3] = (png_byte)(num_frames & 0xffU);
   d[4] = (png_byte)((num_plays >> 24) & 0xffU);
   d[5] = (png_byte)((num_plays >> 16) & 0xffU);
   d[6] = (png_byte)((num_plays >> 8) & 0xffU);
   d[7] = (png_byte)(num_plays & 0xffU);
   append_chunk(b, "acTL", d, sizeof d);
}

static void
append_fctl(byte_buf *b, png_uint_32 seq, png_uint_32 w, png_uint_32 h)
{
   png_byte d[26];

   memset(d, 0, sizeof d);
   d[0] = (png_byte)((seq >> 24) & 0xffU);
   d[1] = (png_byte)((seq >> 16) & 0xffU);
   d[2] = (png_byte)((seq >> 8) & 0xffU);
   d[3] = (png_byte)(seq & 0xffU);
   d[4] = (png_byte)((w >> 24) & 0xffU);
   d[5] = (png_byte)((w >> 16) & 0xffU);
   d[6] = (png_byte)((w >> 8) & 0xffU);
   d[7] = (png_byte)(w & 0xffU);
   d[8] = (png_byte)((h >> 24) & 0xffU);
   d[9] = (png_byte)((h >> 16) & 0xffU);
   d[10] = (png_byte)((h >> 8) & 0xffU);
   d[11] = (png_byte)(h & 0xffU);
   d[21] = 1;  /* delay_num = 1 */
   d[23] = 10; /* delay_den = 10 */
   append_chunk(b, "fcTL", d, sizeof d);
}

static void
append_fdat(byte_buf *b, png_uint_32 seq, const png_byte *payload, size_t len)
{
   byte_buf body;

   buf_init(&body);
   buf_u32(&body, seq);
   buf_append(&body, payload, len);
   append_chunk(b, "fdAT", body.data, body.size);
   buf_free(&body);
}

/* Build a zlib stored-block stream with a caller-chosen CINFO (0..8) and
 * optional Adler-32 XOR corruption mask (0 for valid checksum).
 * Callers must pass len < 65536 (single RFC 1951 stored block).
 */
static void
build_zlib_stored_ex(byte_buf *out, unsigned int cinfo,
    const png_byte *raw, size_t len, png_uint_32 adler_xor)
{
   unsigned int cmf = ((cinfo & 0x0fU) << 4) | 8U;
   unsigned int flg = (31U - ((cmf * 256U) % 31U)) % 31U;
   unsigned int nlen = (unsigned int)(~len) & 0xffffU;
   png_byte hdr[7];
   png_uint_32 adler;

   if (len >= 65536U)
   {
      fprintf(stderr, "pngapngprog: stored block length >= 65536\n");
      exit(1);
   }

   hdr[0] = (png_byte)cmf;
   hdr[1] = (png_byte)flg;
   hdr[2] = 1; /* BFINAL=1, BTYPE=00 (stored) */
   hdr[3] = (png_byte)(len & 0xffU);
   hdr[4] = (png_byte)((len >> 8) & 0xffU);
   hdr[5] = (png_byte)(nlen & 0xffU);
   hdr[6] = (png_byte)((nlen >> 8) & 0xffU);
   buf_append(out, hdr, sizeof hdr);
   buf_append(out, raw, len);
   adler = calc_adler32(raw, len) ^ adler_xor;
   buf_u32(out, adler);
}

static void
build_zlib_stored(byte_buf *out, unsigned int cinfo,
    const png_byte *raw, size_t len)
{
   build_zlib_stored_ex(out, cinfo, raw, len, 0U);
}

typedef struct
{
   byte_buf *out;
   unsigned int bitbuf;
   int bitcnt;
} bit_writer;

static void
bw_put_lsb(bit_writer *bw, unsigned int val, int nbits)
{
   bw->bitbuf |= (val << bw->bitcnt);
   bw->bitcnt += nbits;
   while (bw->bitcnt >= 8)
   {
      png_byte b = (png_byte)(bw->bitbuf & 0xffU);
      buf_append(bw->out, &b, 1);
      bw->bitbuf >>= 8;
      bw->bitcnt -= 8;
   }
}

static void
bw_put_huff(bit_writer *bw, unsigned int code, int nbits)
{
   int i;

   for (i = nbits - 1; i >= 0; --i)
      bw_put_lsb(bw, (code >> i) & 1U, 1);
}

static void
bw_put_lit(bit_writer *bw, png_byte lit)
{
   if (lit <= 143U)
      bw_put_huff(bw, 0x30U + (unsigned int)lit, 8);
   else
      bw_put_huff(bw, 0x190U + ((unsigned int)lit - 144U), 9);
}

static void
bw_flush(bit_writer *bw)
{
   if (bw->bitcnt > 0)
   {
      png_byte b = (png_byte)(bw->bitbuf & 0xffU);
      buf_append(bw->out, &b, 1);
      bw->bitbuf = 0;
      bw->bitcnt = 0;
   }
}

/* Build a deterministic RFC 1951 fixed-Huffman zlib stream for a 258x2 RGB
 * image (2 identical rows of 775 bytes = 1 filter byte + 774 pixel bytes).
 * Row 1 is encoded using three LZ77 back-references of (length=258,
 * distance=775), strictly exceeding a 512-byte (CINFO=1 / wbits=9) window.
 */
static void
build_zlib_fixed_backref_258x2(byte_buf *out, unsigned int cinfo,
    const png_byte *two_rows_1550)
{
   unsigned int cmf = ((cinfo & 0x0fU) << 4) | 8U;
   unsigned int flg = (31U - ((cmf * 256U) % 31U)) % 31U;
   png_byte hdr[2];
   bit_writer bw;
   size_t j;
   int k;

   hdr[0] = (png_byte)cmf;
   hdr[1] = (png_byte)flg;
   buf_append(out, hdr, sizeof hdr);

   bw.out = out;
   bw.bitbuf = 0U;
   bw.bitcnt = 0;

   /* BFINAL=1 (bit 0), BTYPE=01 fixed Huffman (bits 1..2). */
   bw_put_lsb(&bw, 3U, 3);

   /* Row 0 (775 bytes) + row 1 filter byte as literals. */
   for (j = 0; j < 776U; ++j)
      bw_put_lit(&bw, two_rows_1550[j]);

   /* Three LZ77 matches: symbol 285 (len=258, 8-bit code 0xC5),
    * distance code 19 (base=769, 5-bit code 19) + 8 extra bits (6 -> 775).
    */
   for (k = 0; k < 3; ++k)
   {
      bw_put_huff(&bw, 0xc5U, 8);
      bw_put_huff(&bw, 19U, 5);
      bw_put_lsb(&bw, 6U, 8);
   }

   /* End-of-block symbol 256 (7-bit code 0). */
   bw_put_huff(&bw, 0U, 7);
   bw_flush(&bw);
   buf_u32(out, calc_adler32(two_rows_1550, 1550U));
}

#ifdef PNG_USER_MEM_SUPPORTED
#define MEM_TRACK_SLOTS 256

typedef struct
{
   void *ptr;
   size_t size;
} mem_slot;

typedef struct
{
   mem_slot slots[MEM_TRACK_SLOTS];
   size_t live_bytes;
   size_t peak_bytes;
   size_t max_single;
   int table_overflow;
} mem_tracker;

static void *
track_malloc(png_struct *png_ptr, size_t size)
{
   mem_tracker *mt = (mem_tracker *)png_get_mem_ptr(png_ptr);
   void *p = malloc(size);

   if (p != NULL && mt != NULL)
   {
      size_t i;
      int stored = 0;

      if (size > mt->max_single)
         mt->max_single = size;
      mt->live_bytes += size;
      if (mt->live_bytes > mt->peak_bytes)
         mt->peak_bytes = mt->live_bytes;

      for (i = 0; i < MEM_TRACK_SLOTS; ++i)
      {
         if (mt->slots[i].ptr == NULL)
         {
            mt->slots[i].ptr = p;
            mt->slots[i].size = size;
            stored = 1;
            break;
         }
      }
      if (!stored)
         mt->table_overflow = 1;
   }
   return p;
}

static void
track_free(png_struct *png_ptr, void *ptr)
{
   mem_tracker *mt = (mem_tracker *)png_get_mem_ptr(png_ptr);

   if (ptr != NULL && mt != NULL)
   {
      size_t i;

      for (i = 0; i < MEM_TRACK_SLOTS; ++i)
      {
         if (mt->slots[i].ptr == ptr)
         {
            mt->live_bytes -= mt->slots[i].size;
            mt->slots[i].ptr = NULL;
            mt->slots[i].size = 0;
            break;
         }
      }
   }
   free(ptr);
}
#endif /* PNG_USER_MEM_SUPPORTED */

typedef struct
{
   png_info *info_ptr;
   int info_calls;
   int row_calls;
   int end_calls;
   int frame_info_calls;
   int frame_end_calls;
   int warnings;
   int err_hit;
   int text_count;
   png_uint_32 final_width;
   byte_buf pixels;
   char last_err[128];
   char last_warn[128];
   char first_text_key[32];
   char first_text_val[32];
#ifdef PNG_USER_MEM_SUPPORTED
   mem_tracker mem;
#endif
} prog_state;

static void
state_init(prog_state *st)
{
   memset(st, 0, sizeof *st);
   buf_init(&st->pixels);
}

static void
state_free(prog_state *st)
{
   buf_free(&st->pixels);
}

static void
capture_text(png_struct *png_ptr, png_info *info_ptr, prog_state *st)
{
#ifdef PNG_TEXT_SUPPORTED
   png_text *text_ptr = NULL;
   int num_text = 0;

   if (png_get_text(png_ptr, info_ptr, &text_ptr, &num_text) > 0)
   {
      st->text_count = num_text;
      if (text_ptr[0].key != NULL)
      {
         strncpy(st->first_text_key, text_ptr[0].key,
             sizeof st->first_text_key - 1);
         st->first_text_key[sizeof st->first_text_key - 1] = '\0';
      }
      if (text_ptr[0].text != NULL)
      {
         strncpy(st->first_text_val, text_ptr[0].text,
             sizeof st->first_text_val - 1);
         st->first_text_val[sizeof st->first_text_val - 1] = '\0';
      }
   }
#else
   (void)png_ptr;
   (void)info_ptr;
   (void)st;
#endif
}

static void
on_error(png_struct *png_ptr, const char *msg)
{
   prog_state *st = (prog_state *)png_get_error_ptr(png_ptr);

   st->err_hit = 1;
   strncpy(st->last_err, msg, sizeof st->last_err - 1);
   st->last_err[sizeof st->last_err - 1] = '\0';
   longjmp(png_jmpbuf(png_ptr), 1);
}

static void
on_warning(png_struct *png_ptr, const char *msg)
{
   prog_state *st = (prog_state *)png_get_error_ptr(png_ptr);

   st->warnings++;
   strncpy(st->last_warn, msg, sizeof st->last_warn - 1);
   st->last_warn[sizeof st->last_warn - 1] = '\0';
}

static void
on_info(png_struct *png_ptr, png_info *info_ptr)
{
   prog_state *st = (prog_state *)png_get_progressive_ptr(png_ptr);

   st->info_calls++;
   if (st->info_calls == 1)
      png_read_update_info(png_ptr, info_ptr);
}

static void
on_row(png_struct *png_ptr, png_byte *new_row, png_uint_32 row_num, int pass)
{
   prog_state *st = (prog_state *)png_get_progressive_ptr(png_ptr);

   (void)row_num;
   (void)pass;
   if (new_row != NULL && st->info_ptr != NULL)
   {
      size_t rowbytes = png_get_rowbytes(png_ptr, st->info_ptr);
      buf_append(&st->pixels, new_row, rowbytes);
   }
   st->row_calls++;
}

static void
on_end(png_struct *png_ptr, png_info *info_ptr)
{
   prog_state *st = (prog_state *)png_get_progressive_ptr(png_ptr);

   capture_text(png_ptr, info_ptr, st);
   st->final_width = png_get_image_width(png_ptr, info_ptr);
   st->end_calls++;
}

static void
on_frame_info(png_struct *png_ptr, png_uint_32 frame_num)
{
   prog_state *st = (prog_state *)png_get_progressive_ptr(png_ptr);

   (void)frame_num;
   st->frame_info_calls++;
}

static void
on_frame_end(png_struct *png_ptr, png_uint_32 frame_num)
{
   prog_state *st = (prog_state *)png_get_progressive_ptr(png_ptr);

   (void)frame_num;
   st->frame_end_calls++;
}

static png_struct *
create_tracked_read_struct(prog_state *st)
{
   png_struct *png_ptr;

#ifdef PNG_USER_MEM_SUPPORTED
   png_ptr = png_create_read_struct_2(PNG_LIBPNG_VER_STRING, st, on_error,
       on_warning, &st->mem, track_malloc, track_free);
#else
   png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, st, on_error,
       on_warning);
#endif
   if (png_ptr == NULL)
   {
      fprintf(stderr, "pngapngprog: png_create_read_struct failed\n");
      exit(1);
   }
   return png_ptr;
}

static void
run_progressive_ex(const byte_buf *stream, int apng_app, int strict_benign,
    int ignore_adler32, int max_window, int zero_push, int fresh_buf,
    size_t step, prog_state *st)
{
   png_struct *png_ptr;
   png_info *info_ptr;
   png_byte *volatile push_tmp = NULL;

   state_init(st);
   png_ptr = create_tracked_read_struct(st);

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      fprintf(stderr, "pngapngprog: png_create_info_struct failed\n");
      exit(1);
   }
   st->info_ptr = info_ptr;

   if (setjmp(png_jmpbuf(png_ptr)) == 0)
   {
      size_t off = 0;

      if (strict_benign)
         png_set_benign_errors(png_ptr, 0);

#ifdef PNG_DISABLE_ADLER32_CHECK_SUPPORTED
      if (ignore_adler32)
         (void)png_set_option(png_ptr, PNG_IGNORE_ADLER32, PNG_OPTION_ON);
#else
      (void)ignore_adler32;
#endif

#ifdef PNG_MAXIMUM_INFLATE_WINDOW
      if (max_window)
         (void)png_set_option(png_ptr, PNG_MAXIMUM_INFLATE_WINDOW,
             PNG_OPTION_ON);
#else
      (void)max_window;
#endif

      png_set_progressive_read_fn(png_ptr, st, on_info, on_row, on_end);
      if (apng_app)
         png_set_progressive_frame_fn(png_ptr, on_frame_info, on_frame_end);

      while (off < stream->size)
      {
         size_t n = stream->size - off;
         if (step > 0 && n > step)
            n = step;

         if (fresh_buf)
         {
            png_byte *buf = (png_byte *)malloc(n);
            if (buf == NULL)
            {
               fprintf(stderr, "pngapngprog: out of memory\n");
               exit(1);
            }
            memcpy(buf, stream->data + off, n);
            push_tmp = buf;
            png_process_data(png_ptr, info_ptr, buf, n);
            push_tmp = NULL;
            free(buf);
         }
         else
            png_process_data(png_ptr, info_ptr, stream->data + off, n);

         off += n;
         if (zero_push)
            png_process_data(png_ptr, info_ptr, stream->data + off, 0);
      }
   }

   free(push_tmp);
   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
}

static void
run_progressive(const byte_buf *stream, int apng_app, int strict_benign,
    size_t step, prog_state *st)
{
   run_progressive_ex(stream, apng_app, strict_benign, 0, 0, 0, 0, step, st);
}

/* Push [0..chunk_off), then 11 bytes (< 12-byte threshold in
 * png_push_read_IDAT), then 1 byte (exact 12-byte header+seq threshold),
 * then the remainder.  This deterministically hits PNG_PUSH_SAVE_BUFFER_IF_LT
 * at 11 and 12 bytes right on the target chunk header.
 */
static void
run_progressive_split_11_12(const byte_buf *stream, size_t chunk_off,
    prog_state *st)
{
   png_struct *png_ptr;
   png_info *info_ptr;

   state_init(st);
   png_ptr = create_tracked_read_struct(st);

   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      fprintf(stderr, "pngapngprog: png_create_info_struct failed\n");
      exit(1);
   }
   st->info_ptr = info_ptr;

   if (setjmp(png_jmpbuf(png_ptr)) == 0)
   {
      size_t off = 0;

      png_set_progressive_read_fn(png_ptr, st, on_info, on_row, on_end);
      png_set_progressive_frame_fn(png_ptr, on_frame_info, on_frame_end);

      if (chunk_off > 0 && chunk_off <= stream->size)
      {
         png_process_data(png_ptr, info_ptr, stream->data, chunk_off);
         off = chunk_off;
      }
      if (off + 11 <= stream->size)
      {
         png_process_data(png_ptr, info_ptr, stream->data + off, 11);
         off += 11;
      }
      if (off + 1 <= stream->size)
      {
         png_process_data(png_ptr, info_ptr, stream->data + off, 1);
         off += 1;
      }
      if (off < stream->size)
         png_process_data(png_ptr, info_ptr, stream->data + off,
             stream->size - off);
   }

   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
}

#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
typedef struct
{
   const png_byte *data;
   size_t size;
   size_t pos;
} seq_reader;

static void
seq_read_fn(png_struct *png_ptr, png_byte *out, size_t len)
{
   seq_reader *r = (seq_reader *)png_get_io_ptr(png_ptr);

   if (len > r->size - r->pos)
      png_error(png_ptr, "Read Error");
   memcpy(out, r->data + r->pos, len);
   r->pos += len;
}

static void
run_sequential(const byte_buf *stream, int apng_frames, int strict_benign,
    prog_state *st)
{
   png_struct *png_ptr;
   png_info *info_ptr;
   seq_reader rdr;
   png_byte *volatile row_buf = NULL;

   state_init(st);
   rdr.data = stream->data;
   rdr.size = stream->size;
   rdr.pos = 0;

   png_ptr = create_tracked_read_struct(st);
   info_ptr = png_create_info_struct(png_ptr);
   if (info_ptr == NULL)
   {
      png_destroy_read_struct(&png_ptr, NULL, NULL);
      fprintf(stderr, "pngapngprog: png_create_info_struct failed\n");
      exit(1);
   }
   st->info_ptr = info_ptr;

   if (setjmp(png_jmpbuf(png_ptr)) == 0)
   {
      png_uint_32 frames = (apng_frames > 0) ? (png_uint_32)apng_frames : 1U;
      png_uint_32 f;

      if (strict_benign)
         png_set_benign_errors(png_ptr, 0);

      png_set_read_fn(png_ptr, &rdr, seq_read_fn);
      png_read_info(png_ptr, info_ptr);
      st->info_calls = 1;
      png_read_update_info(png_ptr, info_ptr);

      for (f = 0; f < frames; ++f)
      {
         png_uint_32 h;
         png_uint_32 y;
         size_t rb;
         png_byte *buf;

         if (apng_frames > 0)
         {
            png_read_frame_head(png_ptr, info_ptr);
            if (f > 0)
               st->frame_info_calls++;
            h = png_get_next_frame_height(png_ptr, info_ptr);
         }
         else
            h = png_get_image_height(png_ptr, info_ptr);

         rb = png_get_rowbytes(png_ptr, info_ptr);
         free(row_buf);
         row_buf = NULL;
         buf = (png_byte *)malloc(rb);
         if (buf == NULL)
            png_error(png_ptr, "out of memory");
         row_buf = buf;

         for (y = 0; y < h; ++y)
         {
            png_read_row(png_ptr, buf, NULL);
            buf_append(&st->pixels, buf, rb);
            st->row_calls++;
         }
         if (apng_frames > 0)
            st->frame_end_calls++;
      }

      png_read_end(png_ptr, info_ptr);
      capture_text(png_ptr, info_ptr, st);
      st->final_width = png_get_image_width(png_ptr, info_ptr);
      st->end_calls = 1;
   }

   free(row_buf);
   png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
}
#endif /* PNG_SEQUENTIAL_READ_SUPPORTED */

static int
check_bounded_mem(const prog_state *st, const char *label)
{
#ifdef PNG_USER_MEM_SUPPORTED
   if (st->mem.table_overflow || st->mem.live_bytes != 0 ||
       st->mem.max_single >= 65536U || st->mem.peak_bytes >= 131072U)
   {
      fprintf(stderr,
          "pngapngprog: FAIL %s mem max_single=%lu peak=%lu live=%lu ovf=%d\n",
          label, (unsigned long)st->mem.max_single,
          (unsigned long)st->mem.peak_bytes,
          (unsigned long)st->mem.live_bytes, st->mem.table_overflow);
      return 1;
   }
#else
   (void)st;
   (void)label;
#endif
   return 0;
}

static int
test_split_unexpected_chunk_in_fdat(void)
{
   static const png_byte f0_2x2[14] = {
      0, 10, 20, 30, 11, 21, 31,
      0, 12, 22, 32, 13, 23, 33
   };
   static const png_byte f1_2x2[14] = {
      0, 40, 50, 60, 41, 51, 61,
      0, 42, 52, 62, 43, 53, 63
   };
   static const png_byte expect_2x2[24] = {
      10, 20, 30, 11, 21, 31, 12, 22, 32, 13, 23, 33,
      40, 50, 60, 41, 51, 61, 42, 52, 62, 43, 53, 63
   };
   static const png_byte short_fdat[2] = {0, 3};
   static const png_byte one_byte_text[1] = {'x'};
   static const size_t steps[7] = {1, 3, 7, 11, 12, 16, 0};
   byte_buf z0, z1, smuggled, big_text, megabyte_body;
   byte_buf s_smuggle, s_benign, s_short_fdat, s_huge_trunc, s_huge_64k;
   byte_buf s_1mib_ok, s_1mib_bad_anc, s_1mib_bad_crit;
   size_t off_smuggle, off_benign, off_short, off_huge, off_1mib;
   size_t mid_row_split, i;
   int fail = 0;

   buf_init(&z0);
   buf_init(&z1);
   buf_init(&smuggled);
   buf_init(&big_text);
   buf_init(&megabyte_body);
   buf_init(&s_smuggle);
   buf_init(&s_benign);
   buf_init(&s_short_fdat);
   buf_init(&s_huge_trunc);
   buf_init(&s_huge_64k);
   buf_init(&s_1mib_ok);
   buf_init(&s_1mib_bad_anc);
   buf_init(&s_1mib_bad_crit);

   build_zlib_stored(&z0, 7U, f0_2x2, sizeof f0_2x2);
   build_zlib_stored(&z1, 7U, f1_2x2, sizeof f1_2x2);
   /* Split frame 1 mid-row in row 0 (7-byte zlib/stored header + 3 bytes). */
   mid_row_split = 10U;

   /* Case 1a: Embed a forged fdAT+IEND inside an unexpected tEXt chunk between
    * fdAT chunks of frame 1, prefixed with crc32("tEXt").  No push chunk size
    * may parse the embedded fdAT or decode frame 1.
    */
   buf_u32(&smuggled, ieee_crc32(0U, (const png_byte *)"tEXt", 4));
   append_fdat(&smuggled, 3U, z1.data + mid_row_split,
       z1.size - mid_row_split);
   append_chunk(&smuggled, "IEND", NULL, 0);

   append_sig(&s_smuggle);
   append_ihdr(&s_smuggle, 2U, 2U);
   append_actl(&s_smuggle, 2U, 0U);
   append_fctl(&s_smuggle, 0U, 2U, 2U);
   append_chunk(&s_smuggle, "IDAT", z0.data, z0.size);
   append_fctl(&s_smuggle, 1U, 2U, 2U);
   append_fdat(&s_smuggle, 2U, z1.data, mid_row_split);
   off_smuggle = s_smuggle.size;
   append_chunk(&s_smuggle, "tEXt", smuggled.data, smuggled.size);
   append_chunk(&s_smuggle, "IEND", NULL, 0);

   /* Case 1b: 0-byte, 1-byte, and 1024-byte unexpected tEXt chunks plus a
    * 4-byte empty fdAT between two mid-row split fdAT chunks of 2x2 frame 1.
    */
   buf_append(&big_text, "Note\0", 5);
   for (i = 5; i < 1024U; ++i)
   {
      png_byte ch = (png_byte)('a' + (i % 26U));
      buf_append(&big_text, &ch, 1);
   }

   append_sig(&s_benign);
   append_ihdr(&s_benign, 2U, 2U);
   append_actl(&s_benign, 2U, 0U);
   append_fctl(&s_benign, 0U, 2U, 2U);
   append_chunk(&s_benign, "IDAT", z0.data, z0.size);
   append_fctl(&s_benign, 1U, 2U, 2U);
   append_fdat(&s_benign, 2U, z1.data, mid_row_split);
   off_benign = s_benign.size;
   append_chunk(&s_benign, "tEXt", NULL, 0);
   append_chunk(&s_benign, "tEXt", one_byte_text, sizeof one_byte_text);
   append_chunk(&s_benign, "tEXt", big_text.data, big_text.size);
   append_fdat(&s_benign, 3U, NULL, 0);
   append_fdat(&s_benign, 4U, z1.data + mid_row_split,
       z1.size - mid_row_split);
   append_chunk(&s_benign, "IEND", NULL, 0);

   /* Case 1c: Truncated fdAT (< 4 bytes) inside frame 1 must raise a libpng
    * error in png_ensure_sequence_number before idat_size -= 4.
    */
   append_sig(&s_short_fdat);
   append_ihdr(&s_short_fdat, 2U, 2U);
   append_actl(&s_short_fdat, 2U, 0U);
   append_fctl(&s_short_fdat, 0U, 2U, 2U);
   append_chunk(&s_short_fdat, "IDAT", z0.data, z0.size);
   append_fctl(&s_short_fdat, 1U, 2U, 2U);
   append_fdat(&s_short_fdat, 2U, z1.data, mid_row_split);
   off_short = s_short_fdat.size;
   append_chunk(&s_short_fdat, "fdAT", short_fdat, sizeof short_fdat);
   append_chunk(&s_short_fdat, "IEND", NULL, 0);

   /* Case 1d: Truncated oversized unexpected chunk declaring push_length =
    * 0x7fffffff (PNG_UINT_31_MAX), tested both with a short smuggled prefix
    * across small split sizes and with 64 KiB of arriving bytes in 4 KiB
    * pushes to verify O(1) memory with zero save_buffer growth.
    */
   append_sig(&s_huge_trunc);
   append_ihdr(&s_huge_trunc, 2U, 2U);
   append_actl(&s_huge_trunc, 2U, 0U);
   append_fctl(&s_huge_trunc, 0U, 2U, 2U);
   append_chunk(&s_huge_trunc, "IDAT", z0.data, z0.size);
   append_fctl(&s_huge_trunc, 1U, 2U, 2U);
   append_fdat(&s_huge_trunc, 2U, z1.data, mid_row_split);
   off_huge = s_huge_trunc.size;
   buf_u32(&s_huge_trunc, (png_uint_32)0x7fffffffU);
   buf_append(&s_huge_trunc, "tEXt", 4);
   buf_append(&s_huge_trunc, smuggled.data, smuggled.size);

   buf_append(&s_huge_64k, s_huge_trunc.data, s_huge_trunc.size);
   for (i = 0; i < 64U; ++i)
      buf_append(&s_huge_64k, big_text.data, big_text.size);

   /* Case 1e: 1 MiB unexpected chunk streamed in 4096-byte pushes between
    * mid-row split fdAT chunks of 2x2 frame 1, with valid CRC, corrupted
    * ancillary CRC (bit flip at 512 KiB), and corrupted critical CRC.
    */
   for (i = 0; i < 1024U; ++i)
      buf_append(&megabyte_body, big_text.data, big_text.size);

   append_sig(&s_1mib_ok);
   append_ihdr(&s_1mib_ok, 2U, 2U);
   append_actl(&s_1mib_ok, 2U, 0U);
   append_fctl(&s_1mib_ok, 0U, 2U, 2U);
   append_chunk(&s_1mib_ok, "IDAT", z0.data, z0.size);
   append_fctl(&s_1mib_ok, 1U, 2U, 2U);
   append_fdat(&s_1mib_ok, 2U, z1.data, mid_row_split);
   off_1mib = s_1mib_ok.size;
   append_chunk(&s_1mib_ok, "tEXt", megabyte_body.data, megabyte_body.size);
   append_fdat(&s_1mib_ok, 3U, z1.data + mid_row_split,
       z1.size - mid_row_split);
   append_chunk(&s_1mib_ok, "IEND", NULL, 0);

   buf_append(&s_1mib_bad_anc, s_1mib_ok.data, s_1mib_ok.size);
   s_1mib_bad_anc.data[off_1mib + 8U + 524288U] ^= 0x01U;

   append_sig(&s_1mib_bad_crit);
   append_ihdr(&s_1mib_bad_crit, 2U, 2U);
   append_actl(&s_1mib_bad_crit, 2U, 0U);
   append_fctl(&s_1mib_bad_crit, 0U, 2U, 2U);
   append_chunk(&s_1mib_bad_crit, "IDAT", z0.data, z0.size);
   append_fctl(&s_1mib_bad_crit, 1U, 2U, 2U);
   append_fdat(&s_1mib_bad_crit, 2U, z1.data, mid_row_split);
   append_chunk(&s_1mib_bad_crit, "XYZZ", megabyte_body.data,
       megabyte_body.size);
   append_fdat(&s_1mib_bad_crit, 3U, z1.data + mid_row_split,
       z1.size - mid_row_split);
   append_chunk(&s_1mib_bad_crit, "IEND", NULL, 0);
   s_1mib_bad_crit.data[off_1mib + 8U + 524288U] ^= 0x01U;

#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
   {
      prog_state seq;

      run_sequential(&s_benign, 2, 0, &seq);
      if (seq.err_hit || seq.row_calls != 4 || seq.warnings != 3 ||
          seq.pixels.size != sizeof expect_2x2 ||
          memcmp(seq.pixels.data, expect_2x2, sizeof expect_2x2) != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL seq-benign err=%d('%s') warn=%d rows=%d\n",
             seq.err_hit, seq.last_err, seq.warnings, seq.row_calls);
         fail = 1;
      }
      state_free(&seq);
   }
#endif

   for (i = 0; i < 8; ++i)
   {
      prog_state st;
      unsigned long tag = (i < 7) ? (unsigned long)steps[i] : 1112UL;

      if (i < 7)
         run_progressive(&s_smuggle, 1, 0, steps[i], &st);
      else
         run_progressive_split_11_12(&s_smuggle, off_smuggle, &st);

      if (!st.err_hit || strcmp(st.last_err, "Not enough image data") != 0 ||
          st.warnings != 1 || st.row_calls != 2 || st.frame_end_calls != 1 ||
          st.end_calls != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL smuggle step=%lu err=%d('%s') warn=%d "
             "rows=%d fend=%d end=%d\n",
             tag, st.err_hit, st.last_err, st.warnings, st.row_calls,
             st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      state_free(&st);

      if (i < 7)
         run_progressive_ex(&s_benign, 1, 0, 0, 0, 0, 1, steps[i], &st);
      else
         run_progressive_split_11_12(&s_benign, off_benign, &st);

      if (st.err_hit || st.row_calls != 4 || st.frame_end_calls != 2 ||
          st.end_calls != 1 || st.warnings != 3 ||
          st.pixels.size != sizeof expect_2x2 ||
          memcmp(st.pixels.data, expect_2x2, sizeof expect_2x2) != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL benign-split step=%lu err=%d('%s') warn=%d "
             "rows=%d fend=%d end=%d\n",
             tag, st.err_hit, st.last_err, st.warnings, st.row_calls,
             st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      state_free(&st);

      if (i < 7)
         run_progressive(&s_short_fdat, 1, 0, steps[i], &st);
      else
         run_progressive_split_11_12(&s_short_fdat, off_short, &st);

      if (!st.err_hit ||
          strcmp(st.last_err, "Invalid fcTL or fdAT chunk") != 0 ||
          st.row_calls != 2 || st.end_calls != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL short-fdAT step=%lu err=%d('%s') rows=%d "
             "end=%d\n",
             tag, st.err_hit, st.last_err, st.row_calls, st.end_calls);
         fail = 1;
      }
      state_free(&st);

      if (i < 7)
         run_progressive_ex(&s_huge_trunc, 1, 0, 0, 0, 1, 1, steps[i], &st);
      else
         run_progressive_split_11_12(&s_huge_trunc, off_huge, &st);

      if (st.err_hit || st.warnings != 1 ||
          strcmp(st.last_warn,
              "Ignoring unexpected chunk in APNG sequence") != 0 ||
          st.row_calls != 2 || st.frame_end_calls != 1 || st.end_calls != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL huge-trunc step=%lu err=%d('%s') warn=%d('%s') "
             "rows=%d fend=%d end=%d\n",
             tag, st.err_hit, st.last_err, st.warnings, st.last_warn,
             st.row_calls, st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      if (check_bounded_mem(&st, "huge-trunc") != 0)
         fail = 1;
      state_free(&st);
   }

   /* Stream 64 KiB of a 0x7fffffff unexpected chunk and full 1 MiB chunks in
    * 4096-byte pushes with freshly allocated buffers per call.
    */
   {
      prog_state st;

      run_progressive_ex(&s_huge_64k, 1, 0, 0, 0, 1, 1, 4096U, &st);
      if (st.err_hit || st.warnings != 1 || st.row_calls != 2 ||
          st.frame_end_calls != 1 || st.end_calls != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL huge-64k err=%d('%s') warn=%d rows=%d end=%d\n",
             st.err_hit, st.last_err, st.warnings, st.row_calls, st.end_calls);
         fail = 1;
      }
      if (check_bounded_mem(&st, "huge-64k") != 0)
         fail = 1;
      state_free(&st);

      run_progressive_ex(&s_1mib_ok, 1, 0, 0, 0, 0, 1, 4096U, &st);
      if (st.err_hit || st.warnings != 1 || st.row_calls != 4 ||
          st.frame_end_calls != 2 || st.end_calls != 1 ||
          st.pixels.size != sizeof expect_2x2 ||
          memcmp(st.pixels.data, expect_2x2, sizeof expect_2x2) != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL 1mib-ok err=%d('%s') warn=%d rows=%d fend=%d "
             "end=%d\n",
             st.err_hit, st.last_err, st.warnings, st.row_calls,
             st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      if (check_bounded_mem(&st, "1mib-ok") != 0)
         fail = 1;
      state_free(&st);

      run_progressive_ex(&s_1mib_bad_anc, 1, 0, 0, 0, 0, 1, 4096U, &st);
      if (st.err_hit || st.warnings != 2 ||
          strcmp(st.last_warn, "tEXt: CRC error") != 0 ||
          st.row_calls != 4 || st.frame_end_calls != 2 || st.end_calls != 1 ||
          st.pixels.size != sizeof expect_2x2 ||
          memcmp(st.pixels.data, expect_2x2, sizeof expect_2x2) != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL 1mib-bad-anc err=%d('%s') warn=%d('%s') "
             "rows=%d end=%d\n",
             st.err_hit, st.last_err, st.warnings, st.last_warn,
             st.row_calls, st.end_calls);
         fail = 1;
      }
      if (check_bounded_mem(&st, "1mib-bad-anc") != 0)
         fail = 1;
      state_free(&st);

      run_progressive_ex(&s_1mib_bad_crit, 1, 0, 0, 0, 0, 1, 4096U, &st);
      if (!st.err_hit || strcmp(st.last_err, "XYZZ: CRC error") != 0 ||
          st.warnings != 1 || st.row_calls != 2 || st.end_calls != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL 1mib-bad-crit err=%d('%s') warn=%d rows=%d "
             "end=%d\n",
             st.err_hit, st.last_err, st.warnings, st.row_calls, st.end_calls);
         fail = 1;
      }
      if (check_bounded_mem(&st, "1mib-bad-crit") != 0)
         fail = 1;
      state_free(&st);
   }

   buf_free(&z0);
   buf_free(&z1);
   buf_free(&smuggled);
   buf_free(&big_text);
   buf_free(&megabyte_body);
   buf_free(&s_smuggle);
   buf_free(&s_benign);
   buf_free(&s_short_fdat);
   buf_free(&s_huge_trunc);
   buf_free(&s_huge_64k);
   buf_free(&s_1mib_ok);
   buf_free(&s_1mib_bad_anc);
   buf_free(&s_1mib_bad_crit);
   return fail;
}

static int
test_premature_iend_between_frames(void)
{
   static const png_byte row0[4] = {0, 11, 22, 33};
   static const png_byte row1[4] = {0, 44, 55, 66};
   static const size_t steps[7] = {1, 3, 7, 11, 12, 16, 0};
   byte_buf z0, z1, stream;
   size_t i;
   int fail = 0;

   buf_init(&z0);
   buf_init(&z1);
   buf_init(&stream);

   build_zlib_stored(&z0, 7U, row0, sizeof row0);
   build_zlib_stored(&z1, 7U, row1, sizeof row1);

   append_sig(&stream);
   append_ihdr(&stream, 1U, 1U);
   append_actl(&stream, 2U, 0U);
   append_fctl(&stream, 0U, 1U, 1U);
   append_chunk(&stream, "IDAT", z0.data, z0.size);
   /* Premature IEND before frame 1, followed by trailing chunks after IEND.
    * Asserting frame_info_calls == 0 verifies parsing stopped at IEND before
    * the trailing fcTL could start frame 1.
    */
   append_chunk(&stream, "IEND", NULL, 0);
   append_fctl(&stream, 1U, 1U, 1U);
   append_fdat(&stream, 2U, z1.data, z1.size);
   append_chunk(&stream, "IEND", NULL, 0);

   for (i = 0; i < 7; ++i)
   {
      prog_state st;

      run_progressive_ex(&stream, 1, 0, 0, 0, 0, 1, steps[i], &st);
      if (!st.err_hit || strcmp(st.last_err, "Not enough image data") != 0 ||
          st.row_calls != 1 || st.frame_info_calls != 0 ||
          st.frame_end_calls != 1 || st.end_calls != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL premature-IEND step=%lu err=%d('%s') "
             "rows=%d finfo=%d fend=%d end=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.row_calls,
             st.frame_info_calls, st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      state_free(&st);
   }

   buf_free(&z0);
   buf_free(&z1);
   buf_free(&stream);
   return fail;
}

#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
static int
assert_seq_prog_parity(const prog_state *seq, const prog_state *prog,
    int check_warn_eq, const char *label, unsigned long step)
{
   if (prog->err_hit != seq->err_hit ||
       prog->row_calls != seq->row_calls ||
       prog->end_calls != seq->end_calls ||
       prog->final_width != seq->final_width ||
       (check_warn_eq && prog->warnings != seq->warnings) ||
       prog->pixels.size != seq->pixels.size ||
       (seq->pixels.size > 0 &&
        memcmp(prog->pixels.data, seq->pixels.data, seq->pixels.size) != 0)
#ifdef PNG_TEXT_SUPPORTED
       || prog->text_count != seq->text_count ||
       strcmp(prog->first_text_key, seq->first_text_key) != 0 ||
       strcmp(prog->first_text_val, seq->first_text_val) != 0
#endif
       )
   {
      fprintf(stderr,
          "pngapngprog: FAIL seq/prog parity %s step=%lu "
          "err=%d/%d warn=%d/%d rows=%d/%d end=%d/%d w=%lu/%lu px=%lu/%lu\n",
          label, step, seq->err_hit, prog->err_hit,
          seq->warnings, prog->warnings, seq->row_calls, prog->row_calls,
          seq->end_calls, prog->end_calls, (unsigned long)seq->final_width,
          (unsigned long)prog->final_width, (unsigned long)seq->pixels.size,
          (unsigned long)prog->pixels.size);
      return 1;
   }
   return 0;
}
#endif

static int
test_non_apng_progressive_fallback(void)
{
   static const png_byte row0[7] = {0, 1, 2, 3, 4, 5, 6}; /* 2x1 RGB */
   static const png_byte row1[4] = {0, 9, 8, 7};          /* 1x1 RGB */
   static const size_t steps[7] = {1, 3, 7, 11, 12, 16, 0};
   byte_buf z0, z1, s_multi, s_empty_fdat, s_pre_fdat;
   byte_buf s_one_extra_idat, s_extra_idat;
#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
   prog_state seq_multi, seq_empty_fdat, seq_pre_fdat;
   prog_state seq_one_extra_idat, seq_extra_idat;
#endif
   size_t i;
   int fail = 0;

   buf_init(&z0);
   buf_init(&z1);
   buf_init(&s_multi);
   buf_init(&s_empty_fdat);
   buf_init(&s_pre_fdat);
   buf_init(&s_one_extra_idat);
   buf_init(&s_extra_idat);

   build_zlib_stored(&z0, 7U, row0, sizeof row0);
   build_zlib_stored(&z1, 7U, row1, sizeof row1);

   /* Case 3a: Valid 3-frame APNG with post-IDAT tEXt and smaller sub-frames.
    * Post-IDAT fcTL/fdAT fall through to png_handle_chunk (NULL handler ->
    * png_handle_unknown), matching sequential png_read_end with 0 warnings.
    */
   append_sig(&s_multi);
   append_ihdr(&s_multi, 2U, 1U);
   append_actl(&s_multi, 3U, 0U);
   append_fctl(&s_multi, 0U, 2U, 1U);
   append_chunk(&s_multi, "IDAT", z0.data, z0.size);
   append_chunk(&s_multi, "tEXt", "Author\0Test", 11);
   append_fctl(&s_multi, 1U, 1U, 1U);
   append_fdat(&s_multi, 2U, z1.data, z1.size);
   append_fctl(&s_multi, 3U, 1U, 1U);
   append_fdat(&s_multi, 4U, z1.data, z1.size);
   append_chunk(&s_multi, "IEND", NULL, 0);

   /* Case 3b: APNG with 4-byte empty fdAT after frame 0. */
   append_sig(&s_empty_fdat);
   append_ihdr(&s_empty_fdat, 2U, 1U);
   append_actl(&s_empty_fdat, 2U, 0U);
   append_fctl(&s_empty_fdat, 0U, 2U, 1U);
   append_chunk(&s_empty_fdat, "IDAT", z0.data, z0.size);
   append_chunk(&s_empty_fdat, "tEXt", "Key\0Val", 7);
   append_fctl(&s_empty_fdat, 1U, 1U, 1U);
   append_fdat(&s_empty_fdat, 2U, NULL, 0);
   append_chunk(&s_empty_fdat, "IEND", NULL, 0);

   /* Case 3c: Misplaced fdAT before IDAT hits the pre-IDAT png_handle_fdAT
    * branch (matching sequential png_read_info), warning "Ignoring fdAT chunk"
    * and advancing next_seq_num so the following fcTL(seq=1) succeeds.
    */
   append_sig(&s_pre_fdat);
   append_ihdr(&s_pre_fdat, 2U, 1U);
   append_actl(&s_pre_fdat, 2U, 0U);
   append_fdat(&s_pre_fdat, 0U, z1.data, z1.size);
   append_fctl(&s_pre_fdat, 1U, 2U, 1U);
   append_chunk(&s_pre_fdat, "IDAT", z0.data, z0.size);
   append_chunk(&s_pre_fdat, "IEND", NULL, 0);

   /* Case 3d: Single trailing IDAT after post-IDAT tEXt (1:1 warning parity
    * with sequential png_read_end) and two consecutive trailing IDATs (verifies
    * png_push_read_IDAT stays out of APNG mode on the second trailing IDAT).
    */
   append_sig(&s_one_extra_idat);
   append_ihdr(&s_one_extra_idat, 2U, 1U);
   append_chunk(&s_one_extra_idat, "IDAT", z0.data, z0.size);
   append_chunk(&s_one_extra_idat, "tEXt", "Key\0Val", 7);
   append_chunk(&s_one_extra_idat, "IDAT", z0.data, z0.size);
   append_chunk(&s_one_extra_idat, "IEND", NULL, 0);

   append_sig(&s_extra_idat);
   append_ihdr(&s_extra_idat, 2U, 1U);
   append_chunk(&s_extra_idat, "IDAT", z0.data, z0.size);
   append_chunk(&s_extra_idat, "tEXt", "Key\0Val", 7);
   append_chunk(&s_extra_idat, "IDAT", z0.data, z0.size);
   append_chunk(&s_extra_idat, "IDAT", z0.data, z0.size);
   append_chunk(&s_extra_idat, "IEND", NULL, 0);

#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
   run_sequential(&s_multi, 0, 0, &seq_multi);
   run_sequential(&s_empty_fdat, 0, 0, &seq_empty_fdat);
   run_sequential(&s_pre_fdat, 0, 0, &seq_pre_fdat);
   run_sequential(&s_one_extra_idat, 0, 0, &seq_one_extra_idat);
   run_sequential(&s_extra_idat, 0, 0, &seq_extra_idat);
#endif

   for (i = 0; i < 7; ++i)
   {
      prog_state st;

      run_progressive(&s_multi, 0, 0, steps[i], &st);
      if (st.err_hit || st.warnings != 0 || st.row_calls != 1 ||
          st.end_calls != 1 || st.final_width != 2U || st.pixels.size != 6U ||
          memcmp(st.pixels.data, row0 + 1, 6) != 0
#ifdef PNG_TEXT_SUPPORTED
          || st.text_count != 1 || strcmp(st.first_text_key, "Author") != 0 ||
          strcmp(st.first_text_val, "Test") != 0
#endif
          )
      {
         fprintf(stderr,
             "pngapngprog: FAIL non-APNG multi step=%lu err=%d('%s') warn=%d "
             "rows=%d end=%d text=%d w=%lu\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.row_calls, st.end_calls, st.text_count,
             (unsigned long)st.final_width);
         fail = 1;
      }
#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
      if (assert_seq_prog_parity(&seq_multi, &st, 1, "multi",
          (unsigned long)steps[i]) != 0)
         fail = 1;
#endif
      state_free(&st);

      run_progressive(&s_empty_fdat, 0, 0, steps[i], &st);
      if (st.err_hit || st.warnings != 0 || st.row_calls != 1 ||
          st.end_calls != 1 || st.final_width != 2U || st.pixels.size != 6U ||
          memcmp(st.pixels.data, row0 + 1, 6) != 0
#ifdef PNG_TEXT_SUPPORTED
          || st.text_count != 1
#endif
          )
      {
         fprintf(stderr,
             "pngapngprog: FAIL non-APNG empty-fdAT step=%lu err=%d('%s') "
             "warn=%d rows=%d end=%d text=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.row_calls, st.end_calls, st.text_count);
         fail = 1;
      }
#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
      if (assert_seq_prog_parity(&seq_empty_fdat, &st, 1, "empty-fdAT",
          (unsigned long)steps[i]) != 0)
         fail = 1;
#endif
      state_free(&st);

      run_progressive(&s_pre_fdat, 0, 0, steps[i], &st);
      if (st.err_hit || st.warnings != 1 || st.row_calls != 1 ||
          st.end_calls != 1 || st.pixels.size != 6U ||
          memcmp(st.pixels.data, row0 + 1, 6) != 0 ||
          strcmp(st.last_warn, "Ignoring fdAT chunk") != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL pre-IDAT fdAT step=%lu err=%d('%s') "
             "warn=%d('%s') rows=%d end=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.last_warn, st.row_calls, st.end_calls);
         fail = 1;
      }
#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
      if (assert_seq_prog_parity(&seq_pre_fdat, &st, 1, "pre-fdAT",
          (unsigned long)steps[i]) != 0 ||
          strcmp(seq_pre_fdat.last_warn, st.last_warn) != 0)
         fail = 1;
#endif
      state_free(&st);

      run_progressive(&s_one_extra_idat, 0, 0, steps[i], &st);
      if (st.err_hit || st.warnings != 1 || st.row_calls != 1 ||
          st.end_calls != 1 || st.pixels.size != 6U ||
          memcmp(st.pixels.data, row0 + 1, 6) != 0 ||
          strcmp(st.last_warn, "IDAT: Too many IDATs found") != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL one-extra-IDAT step=%lu err=%d('%s') "
             "warn=%d('%s') rows=%d end=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.last_warn, st.row_calls, st.end_calls);
         fail = 1;
      }
#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
      if (assert_seq_prog_parity(&seq_one_extra_idat, &st, 1, "one-extra-IDAT",
          (unsigned long)steps[i]) != 0 ||
          strstr(seq_one_extra_idat.last_warn, "Too many IDATs found") == NULL)
         fail = 1;
#endif
      state_free(&st);

      run_progressive(&s_extra_idat, 0, 0, steps[i], &st);
      if (st.err_hit || st.warnings != 1 || st.row_calls != 1 ||
          st.end_calls != 1 || st.pixels.size != 6U ||
          memcmp(st.pixels.data, row0 + 1, 6) != 0 ||
          strcmp(st.last_warn, "IDAT: Too many IDATs found") != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL extra-IDAT step=%lu err=%d('%s') "
             "warn=%d('%s') rows=%d end=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.last_warn, st.row_calls, st.end_calls);
         fail = 1;
      }
#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
      /* png_read_end warns on each trailing IDAT (2); png_push_read_chunk
       * warns once upon entering the trailing IDAT run (1).
       */
      if (assert_seq_prog_parity(&seq_extra_idat, &st, 0, "extra-IDAT",
          (unsigned long)steps[i]) != 0 ||
          seq_extra_idat.warnings != 2 ||
          strstr(seq_extra_idat.last_warn, "Too many IDATs found") == NULL)
         fail = 1;
#endif
      state_free(&st);
   }

#ifdef PNG_SEQUENTIAL_READ_SUPPORTED
   state_free(&seq_multi);
   state_free(&seq_empty_fdat);
   state_free(&seq_pre_fdat);
   state_free(&seq_one_extra_idat);
   state_free(&seq_extra_idat);
#endif
   buf_free(&z0);
   buf_free(&z1);
   buf_free(&s_multi);
   buf_free(&s_empty_fdat);
   buf_free(&s_pre_fdat);
   buf_free(&s_one_extra_idat);
   buf_free(&s_extra_idat);
   return fail;
}

static int
test_progressive_zstream_claim_reset(void)
{
   static const png_byte row0_1x1[4] = {0, 12, 34, 56};
   static const png_byte row1_1x1[4] = {0, 78, 90, 123};
   static const png_byte trailing_junk[16] = {
      1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16
   };
   static const size_t steps[7] = {1, 3, 7, 11, 12, 16, 0};
   png_byte f0_raw[1550];
   png_byte f1_raw[1550];
   png_byte f2_raw[1550];
   png_byte expect_3frames[4644];
   png_byte expect_2frames[3096];
   byte_buf z_w9, z_w15, z_w9_f2, z_w9_trail;
   byte_buf z_small_w9, z_small_w15, z_bad_cinfo, z_bad_adler;
   byte_buf s_grow_shrink, s_cinfo, s_double_fctl, s_ignore_adler;
   byte_buf s_trailing_reset;
   size_t i, x;
   int fail = 0;

   buf_init(&z_w9);
   buf_init(&z_w15);
   buf_init(&z_w9_f2);
   buf_init(&z_w9_trail);
   buf_init(&z_small_w9);
   buf_init(&z_small_w15);
   buf_init(&z_bad_cinfo);
   buf_init(&z_bad_adler);
   buf_init(&s_grow_shrink);
   buf_init(&s_cinfo);
   buf_init(&s_double_fctl);
   buf_init(&s_ignore_adler);
   buf_init(&s_trailing_reset);

   /* Build 258x2 RGB frames (775 bytes/row = 1 filter byte + 774 pixel bytes).
    * Frame 1 repeats row 0 into row 1 using LZ77 distance=775 (> 512B wbits=9
    * window from frame 0), so decoding requires real window expansion.
    */
   f0_raw[0] = 0;
   f0_raw[775] = 0;
   f1_raw[0] = 0;
   f1_raw[775] = 0;
   f2_raw[0] = 0;
   f2_raw[775] = 0;
   for (x = 0; x < 258U; ++x)
   {
      size_t p = 1U + x * 3U;

      f0_raw[p + 0] = (png_byte)((x * 3U + 11U) & 0xffU);
      f0_raw[p + 1] = (png_byte)((x * 5U + 23U) & 0xffU);
      f0_raw[p + 2] = (png_byte)((x * 7U + 37U) & 0xffU);
      f0_raw[775U + p + 0] = (png_byte)((x * 3U + 41U) & 0xffU);
      f0_raw[775U + p + 1] = (png_byte)((x * 5U + 53U) & 0xffU);
      f0_raw[775U + p + 2] = (png_byte)((x * 7U + 67U) & 0xffU);

      f1_raw[p + 0] = (png_byte)((x * 11U + 17U) & 0xffU);
      f1_raw[p + 1] = (png_byte)((x * 13U + 29U) & 0xffU);
      f1_raw[p + 2] = (png_byte)((x * 17U + 43U) & 0xffU);
      f1_raw[775U + p + 0] = f1_raw[p + 0];
      f1_raw[775U + p + 1] = f1_raw[p + 1];
      f1_raw[775U + p + 2] = f1_raw[p + 2];

      f2_raw[p + 0] = (png_byte)((x * 19U + 7U) & 0xffU);
      f2_raw[p + 1] = (png_byte)((x * 23U + 19U) & 0xffU);
      f2_raw[p + 2] = (png_byte)((x * 29U + 31U) & 0xffU);
      f2_raw[775U + p + 0] = (png_byte)((x * 19U + 71U) & 0xffU);
      f2_raw[775U + p + 1] = (png_byte)((x * 23U + 83U) & 0xffU);
      f2_raw[775U + p + 2] = (png_byte)((x * 29U + 97U) & 0xffU);
   }

   memcpy(expect_3frames + 0U, f0_raw + 1, 774U);
   memcpy(expect_3frames + 774U, f0_raw + 776, 774U);
   memcpy(expect_3frames + 1548U, f1_raw + 1, 774U);
   memcpy(expect_3frames + 2322U, f1_raw + 776, 774U);
   memcpy(expect_3frames + 3096U, f2_raw + 1, 774U);
   memcpy(expect_3frames + 3870U, f2_raw + 776, 774U);
   memcpy(expect_2frames, expect_3frames, 3096U);

   /* CINFO=1 -> wbits=9 (512B window); CINFO=7 -> wbits=15 (32KiB window);
    * CINFO=8 -> invalid window size > 32KiB.
    */
   build_zlib_stored(&z_w9, 1U, f0_raw, sizeof f0_raw);
   build_zlib_fixed_backref_258x2(&z_w15, 7U, f1_raw);
   if (z_w15.size >= 1000U)
   {
      fprintf(stderr, "pngapngprog: FAIL backref stream not compressed (%lu)\n",
          (unsigned long)z_w15.size);
      fail = 1;
   }
   build_zlib_stored(&z_w9_f2, 1U, f2_raw, sizeof f2_raw);

   buf_append(&z_w9_trail, z_w9.data, z_w9.size);
   buf_append(&z_w9_trail, trailing_junk, sizeof trailing_junk);

   build_zlib_stored(&z_small_w9, 1U, row0_1x1, sizeof row0_1x1);
   build_zlib_stored(&z_small_w15, 7U, row1_1x1, sizeof row1_1x1);
   build_zlib_stored(&z_bad_cinfo, 8U, row1_1x1, sizeof row1_1x1);
   build_zlib_stored_ex(&z_bad_adler, 7U, row1_1x1, sizeof row1_1x1, 1U);

   /* Case 4a: 3-frame 258x2 APNG with growing (9->15, dist=775 > 512) then
    * shrinking (15->9) windowBits, plus a post-final-frame tEXt before IEND.
    */
   append_sig(&s_grow_shrink);
   append_ihdr(&s_grow_shrink, 258U, 2U);
   append_actl(&s_grow_shrink, 3U, 0U);
   append_fctl(&s_grow_shrink, 0U, 258U, 2U);
   append_chunk(&s_grow_shrink, "IDAT", z_w9.data, z_w9.size);
   append_fctl(&s_grow_shrink, 1U, 258U, 2U);
   append_fdat(&s_grow_shrink, 2U, z_w15.data, z_w15.size);
   append_fctl(&s_grow_shrink, 3U, 258U, 2U);
   append_fdat(&s_grow_shrink, 4U, z_w9_f2.data, z_w9_f2.size);
   append_chunk(&s_grow_shrink, "tEXt", "Tail\0ok", 7);
   append_chunk(&s_grow_shrink, "IEND", NULL, 0);

   /* Case 4b: Frame 1 fdAT declares invalid CINFO=8 (strict benign errors
    * turns the Z_DATA_ERROR benign error into a hard png_error).
    */
   append_sig(&s_cinfo);
   append_ihdr(&s_cinfo, 1U, 1U);
   append_actl(&s_cinfo, 2U, 0U);
   append_fctl(&s_cinfo, 0U, 1U, 1U);
   append_chunk(&s_cinfo, "IDAT", z_small_w15.data, z_small_w15.size);
   append_fctl(&s_cinfo, 1U, 1U, 1U);
   append_fdat(&s_cinfo, 2U, z_bad_cinfo.data, z_bad_cinfo.size);
   append_chunk(&s_cinfo, "IEND", NULL, 0);

   /* Case 4c: Back-to-back fcTL before fdAT must release zowner == png_IDAT
    * cleanly without internal zowner conflict or spurious warnings.
    */
   append_sig(&s_double_fctl);
   append_ihdr(&s_double_fctl, 1U, 1U);
   append_actl(&s_double_fctl, 2U, 0U);
   append_fctl(&s_double_fctl, 0U, 1U, 1U);
   append_chunk(&s_double_fctl, "IDAT", z_small_w9.data, z_small_w9.size);
   append_fctl(&s_double_fctl, 1U, 1U, 1U);
   append_fctl(&s_double_fctl, 2U, 1U, 1U);
   append_fdat(&s_double_fctl, 3U, z_small_w15.data, z_small_w15.size);
   append_chunk(&s_double_fctl, "IEND", NULL, 0);

   /* Case 4d: PNG_IGNORE_ADLER32 must remain active on frame 1 after reset. */
   append_sig(&s_ignore_adler);
   append_ihdr(&s_ignore_adler, 1U, 1U);
   append_actl(&s_ignore_adler, 2U, 0U);
   append_fctl(&s_ignore_adler, 0U, 1U, 1U);
   append_chunk(&s_ignore_adler, "IDAT", z_small_w15.data, z_small_w15.size);
   append_fctl(&s_ignore_adler, 1U, 1U, 1U);
   append_fdat(&s_ignore_adler, 2U, z_bad_adler.data, z_bad_adler.size);
   append_chunk(&s_ignore_adler, "IEND", NULL, 0);

   /* Case 4e: Frame 0 IDAT has trailing bytes after Z_STREAM_END (leaving
    * zstream.avail_in > 0 and zstream.next_in referencing an input buffer
    * freed before the next fcTL triggers png_progressive_read_reset).
    */
   append_sig(&s_trailing_reset);
   append_ihdr(&s_trailing_reset, 258U, 2U);
   append_actl(&s_trailing_reset, 2U, 0U);
   append_fctl(&s_trailing_reset, 0U, 258U, 2U);
   append_chunk(&s_trailing_reset, "IDAT", z_w9_trail.data, z_w9_trail.size);
   append_fctl(&s_trailing_reset, 1U, 258U, 2U);
   append_fdat(&s_trailing_reset, 2U, z_w15.data, z_w15.size);
   append_chunk(&s_trailing_reset, "IEND", NULL, 0);

   for (i = 0; i < 7; ++i)
   {
      prog_state st;

      run_progressive_ex(&s_grow_shrink, 1, 0, 0, 0, 0, 1, steps[i], &st);
      if (st.err_hit || st.warnings != 0 || st.row_calls != 6 ||
          st.frame_end_calls != 3 || st.end_calls != 1 ||
          st.pixels.size != sizeof expect_3frames ||
          memcmp(st.pixels.data, expect_3frames, sizeof expect_3frames) != 0
#ifdef PNG_TEXT_SUPPORTED
          || st.text_count != 1
#endif
          )
      {
         fprintf(stderr,
             "pngapngprog: FAIL grow-shrink-window step=%lu err=%d('%s') "
             "warn=%d rows=%d fend=%d end=%d text=%d px=%lu\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.row_calls, st.frame_end_calls, st.end_calls, st.text_count,
             (unsigned long)st.pixels.size);
         fail = 1;
      }
      state_free(&st);

      run_progressive(&s_cinfo, 1, 1, steps[i], &st);
      if (!st.err_hit || st.row_calls != 1)
      {
         fprintf(stderr,
             "pngapngprog: FAIL bad-cinfo step=%lu err=%d('%s') rows=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.row_calls);
         fail = 1;
      }
      state_free(&st);

      run_progressive_ex(&s_double_fctl, 1, 0, 0, 0, 0, 1, steps[i], &st);
      if (st.err_hit || st.warnings != 0 || st.row_calls != 2 ||
          st.frame_end_calls != 2 || st.end_calls != 1 ||
          st.pixels.size != 6U ||
          memcmp(st.pixels.data + 3, row1_1x1 + 1, 3) != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL double-fcTL step=%lu err=%d('%s') warn=%d "
             "rows=%d fend=%d end=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.row_calls, st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      state_free(&st);

      run_progressive_ex(&s_trailing_reset, 1, 0, 0, 0, 0, 1, steps[i], &st);
      if (st.err_hit || st.warnings < 1 ||
          strcmp(st.last_warn, "Extra compression data in IDAT") != 0 ||
          st.row_calls != 4 || st.frame_end_calls != 2 || st.end_calls != 1 ||
          st.pixels.size != sizeof expect_2frames ||
          memcmp(st.pixels.data, expect_2frames, sizeof expect_2frames) != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL trailing-reset step=%lu err=%d('%s') "
             "warn=%d('%s') rows=%d fend=%d end=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.last_warn, st.row_calls, st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      state_free(&st);

#ifdef PNG_DISABLE_ADLER32_CHECK_SUPPORTED
      run_progressive_ex(&s_ignore_adler, 1, 1, 1, 0, 0, 1, steps[i], &st);
      if (st.err_hit || st.warnings != 0 || st.row_calls != 2 ||
          st.frame_end_calls != 2 || st.end_calls != 1 ||
          st.pixels.size != 6U ||
          memcmp(st.pixels.data + 3, row1_1x1 + 1, 3) != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL ignore-adler32 step=%lu err=%d('%s') "
             "warn=%d rows=%d fend=%d end=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.row_calls, st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      state_free(&st);
#endif

#ifdef PNG_MAXIMUM_INFLATE_WINDOW
      run_progressive_ex(&s_grow_shrink, 1, 0, 0, 1, 0, 1, steps[i], &st);
      if (st.err_hit || st.warnings != 0 || st.row_calls != 6 ||
          st.frame_end_calls != 3 || st.end_calls != 1 ||
          st.pixels.size != sizeof expect_3frames ||
          memcmp(st.pixels.data, expect_3frames, sizeof expect_3frames) != 0)
      {
         fprintf(stderr,
             "pngapngprog: FAIL max-window step=%lu err=%d('%s') warn=%d "
             "rows=%d fend=%d end=%d\n",
             (unsigned long)steps[i], st.err_hit, st.last_err, st.warnings,
             st.row_calls, st.frame_end_calls, st.end_calls);
         fail = 1;
      }
      state_free(&st);
#endif
   }

   buf_free(&z_w9);
   buf_free(&z_w15);
   buf_free(&z_w9_f2);
   buf_free(&z_w9_trail);
   buf_free(&z_small_w9);
   buf_free(&z_small_w15);
   buf_free(&z_bad_cinfo);
   buf_free(&z_bad_adler);
   buf_free(&s_grow_shrink);
   buf_free(&s_cinfo);
   buf_free(&s_double_fctl);
   buf_free(&s_ignore_adler);
   buf_free(&s_trailing_reset);
   return fail;
}

int
main(void)
{
   int failures = 0;

   make_crc_table();
   printf("1..4\n");

   if (test_split_unexpected_chunk_in_fdat() != 0)
   {
      printf("not ok 1 /pngapngprog/split_unexpected_chunk_in_fdat\n");
      failures++;
   }
   else
      printf("ok 1 /pngapngprog/split_unexpected_chunk_in_fdat\n");

   if (test_premature_iend_between_frames() != 0)
   {
      printf("not ok 2 /pngapngprog/premature_iend_between_frames\n");
      failures++;
   }
   else
      printf("ok 2 /pngapngprog/premature_iend_between_frames\n");

   if (test_non_apng_progressive_fallback() != 0)
   {
      printf("not ok 3 /pngapngprog/non_apng_progressive_fallback\n");
      failures++;
   }
   else
      printf("ok 3 /pngapngprog/non_apng_progressive_fallback\n");

   if (test_progressive_zstream_claim_reset() != 0)
   {
      printf("not ok 4 /pngapngprog/progressive_zstream_claim_reset\n");
      failures++;
   }
   else
      printf("ok 4 /pngapngprog/progressive_zstream_claim_reset\n");

   if (failures != 0)
   {
      fprintf(stderr, "pngapngprog: %d of 4 tests failed\n", failures);
      return 1;
   }

   printf("pngapngprog: all 4 tests passed\n");
   return 0;
}

#else /* !(PNG_READ_APNG_SUPPORTED && PNG_PROGRESSIVE_READ_SUPPORTED && ...) */

int
main(void)
{
   fprintf(stderr,
       "pngapngprog: SKIP: progressive APNG read or benign errors "
       "disabled\n");
   return SKIP;
}

#endif
