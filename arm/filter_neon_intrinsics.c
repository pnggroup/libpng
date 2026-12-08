/* filter_neon_intrinsics.c - NEON optimised filter functions
 *
 * Copyright (c) 2018-2026 Cosmin Truta
 * Copyright (c) 2014,2016 Glenn Randers-Pehrson
 * Written by James Yu <james.yu at linaro.org>, October 2013.
 * Based on filter_neon.S, written by Mans Rullgard, 2011.
 *
 * This code is released under the libpng license.
 * For conditions of distribution and use, see the disclaimer
 * and license in png.h
 */

/* [[libpng-1.8]] this file is included by arm/arm_init.c */

/* Use byte-level NEON loads/stores and explicit memcpy/intrinsics instead of
 * casting row pointers to uint32_t * or type-punning vector types through
 * pointer casts.  This avoids misaligned-pointer and strict-aliasing undefined
 * behavior (especially in the 3-byte-per-pixel filters where rp advances by 3)
 * and prevents the 4-byte-per-pixel filters from reading 16 bytes beyond the
 * current 16-byte block.
 */
static uint8x8x2_t
png_neon_load16_pair(const png_byte *p)
{
   uint8x16_t v = vld1q_u8(p);
   uint8x8x2_t pair;

   pair.val[0] = vget_low_u8(v);
   pair.val[1] = vget_high_u8(v);
   return pair;
}

static void
png_neon_store4(png_byte *p, uint8x8_t v)
{
   uint32_t lane = vget_lane_u32(vreinterpret_u32_u8(v), 0);

   memcpy(p, &lane, sizeof(lane));
}

static uint8x8x4_t
png_neon_load4_pixels(const png_byte *p)
{
   uint8x16_t v = vld1q_u8(p);
   uint8x8_t lo = vget_low_u8(v);
   uint8x8_t hi = vget_high_u8(v);
   uint8x8x4_t px;

   px.val[0] = lo;
   px.val[1] = vext_u8(lo, lo, 4);
   px.val[2] = hi;
   px.val[3] = vext_u8(hi, hi, 4);
   return px;
}

static void
png_neon_store4_pixels(png_byte *p, uint8x8x4_t px)
{
   uint8x8_t lo = vext_u8(vext_u8(px.val[0], px.val[0], 4), px.val[1], 4);
   uint8x8_t hi = vext_u8(vext_u8(px.val[2], px.val[2], 4), px.val[3], 4);

   vst1q_u8(p, vcombine_u8(lo, hi));
}

static void
png_read_filter_row_up_neon(png_row_info *row_info, png_byte *row,
    const png_byte *prev_row)
{
   png_byte *rp = row;
   png_byte *rp_stop = row + row_info->rowbytes;
   const png_byte *pp = prev_row;

   png_debug(1, "in png_read_filter_row_up_neon");

   for (; rp < rp_stop; rp += 16, pp += 16)
   {
      uint8x16_t qrp, qpp;

      qrp = vld1q_u8(rp);
      qpp = vld1q_u8(pp);
      qrp = vaddq_u8(qrp, qpp);
      vst1q_u8(rp, qrp);
   }
}

static void
png_read_filter_row_sub3_neon(png_row_info *row_info, png_byte *row,
    const png_byte *prev_row)
{
   png_byte *rp = row;
   png_byte *rp_stop = row + row_info->rowbytes;
   uint8x8x2_t vrp;
   uint8x8x4_t vdest;

   vrp = png_neon_load16_pair(rp);
   vdest.val[3] = vdup_n_u8(0);

   png_debug(1, "in png_read_filter_row_sub3_neon");

   for (; rp < rp_stop;)
   {
      uint8x8_t vtmp1, vtmp2;

      vtmp1 = vext_u8(vrp.val[0], vrp.val[1], 3);
      vdest.val[0] = vadd_u8(vdest.val[3], vrp.val[0]);
      vtmp2 = vext_u8(vrp.val[0], vrp.val[1], 6);
      vdest.val[1] = vadd_u8(vdest.val[0], vtmp1);

      vtmp1 = vext_u8(vrp.val[1], vrp.val[1], 1);
      vdest.val[2] = vadd_u8(vdest.val[1], vtmp2);
      vdest.val[3] = vadd_u8(vdest.val[2], vtmp1);

      vrp = png_neon_load16_pair(rp + 12);

      png_neon_store4(rp, vdest.val[0]);
      rp += 3;
      png_neon_store4(rp, vdest.val[1]);
      rp += 3;
      png_neon_store4(rp, vdest.val[2]);
      rp += 3;
      png_neon_store4(rp, vdest.val[3]);
      rp += 3;
   }

   PNG_UNUSED(prev_row)
}

static void
png_read_filter_row_sub4_neon(png_row_info *row_info, png_byte *row,
    const png_byte *prev_row)
{
   png_byte *rp = row;
   png_byte *rp_stop = row + row_info->rowbytes;
   uint8x8x4_t vdest;

   vdest.val[3] = vdup_n_u8(0);

   png_debug(1, "in png_read_filter_row_sub4_neon");

   for (; rp < rp_stop; rp += 16)
   {
      uint8x8x4_t vrp = png_neon_load4_pixels(rp);

      vdest.val[0] = vadd_u8(vdest.val[3], vrp.val[0]);
      vdest.val[1] = vadd_u8(vdest.val[0], vrp.val[1]);
      vdest.val[2] = vadd_u8(vdest.val[1], vrp.val[2]);
      vdest.val[3] = vadd_u8(vdest.val[2], vrp.val[3]);

      png_neon_store4_pixels(rp, vdest);
   }

   PNG_UNUSED(prev_row)
}

static void
png_read_filter_row_avg3_neon(png_row_info *row_info, png_byte *row,
    const png_byte *prev_row)
{
   png_byte *rp = row;
   const png_byte *pp = prev_row;
   png_byte *rp_stop = row + row_info->rowbytes;
   uint8x8x2_t vrp;
   uint8x8x4_t vdest;

   vdest.val[3] = vdup_n_u8(0);
   vrp = png_neon_load16_pair(rp);

   png_debug(1, "in png_read_filter_row_avg3_neon");

   for (; rp < rp_stop; pp += 12)
   {
      uint8x8_t vtmp1, vtmp2, vtmp3;
      uint8x8x2_t vpp;

      vpp = png_neon_load16_pair(pp);

      vtmp1 = vext_u8(vrp.val[0], vrp.val[1], 3);
      vdest.val[0] = vhadd_u8(vdest.val[3], vpp.val[0]);
      vdest.val[0] = vadd_u8(vdest.val[0], vrp.val[0]);

      vtmp2 = vext_u8(vpp.val[0], vpp.val[1], 3);
      vtmp3 = vext_u8(vrp.val[0], vrp.val[1], 6);
      vdest.val[1] = vhadd_u8(vdest.val[0], vtmp2);
      vdest.val[1] = vadd_u8(vdest.val[1], vtmp1);

      vtmp2 = vext_u8(vpp.val[0], vpp.val[1], 6);
      vtmp1 = vext_u8(vrp.val[1], vrp.val[1], 1);

      vrp = png_neon_load16_pair(rp + 12);

      vdest.val[2] = vhadd_u8(vdest.val[1], vtmp2);
      vdest.val[2] = vadd_u8(vdest.val[2], vtmp3);

      vtmp2 = vext_u8(vpp.val[1], vpp.val[1], 1);

      vdest.val[3] = vhadd_u8(vdest.val[2], vtmp2);
      vdest.val[3] = vadd_u8(vdest.val[3], vtmp1);

      png_neon_store4(rp, vdest.val[0]);
      rp += 3;
      png_neon_store4(rp, vdest.val[1]);
      rp += 3;
      png_neon_store4(rp, vdest.val[2]);
      rp += 3;
      png_neon_store4(rp, vdest.val[3]);
      rp += 3;
   }
}

static void
png_read_filter_row_avg4_neon(png_row_info *row_info, png_byte *row,
    const png_byte *prev_row)
{
   png_byte *rp = row;
   png_byte *rp_stop = row + row_info->rowbytes;
   const png_byte *pp = prev_row;
   uint8x8x4_t vdest;

   vdest.val[3] = vdup_n_u8(0);

   png_debug(1, "in png_read_filter_row_avg4_neon");

   for (; rp < rp_stop; rp += 16, pp += 16)
   {
      uint8x8x4_t vrp, vpp;

      vrp = png_neon_load4_pixels(rp);
      vpp = png_neon_load4_pixels(pp);

      vdest.val[0] = vhadd_u8(vdest.val[3], vpp.val[0]);
      vdest.val[0] = vadd_u8(vdest.val[0], vrp.val[0]);
      vdest.val[1] = vhadd_u8(vdest.val[0], vpp.val[1]);
      vdest.val[1] = vadd_u8(vdest.val[1], vrp.val[1]);
      vdest.val[2] = vhadd_u8(vdest.val[1], vpp.val[2]);
      vdest.val[2] = vadd_u8(vdest.val[2], vrp.val[2]);
      vdest.val[3] = vhadd_u8(vdest.val[2], vpp.val[3]);
      vdest.val[3] = vadd_u8(vdest.val[3], vrp.val[3]);

      png_neon_store4_pixels(rp, vdest);
   }
}

static uint8x8_t
paeth(uint8x8_t a, uint8x8_t b, uint8x8_t c)
{
   uint8x8_t d, e;
   uint16x8_t p1, pa, pb, pc;

   p1 = vaddl_u8(a, b); /* a + b */
   pc = vaddl_u8(c, c); /* c * 2 */
   pa = vabdl_u8(b, c); /* pa */
   pb = vabdl_u8(a, c); /* pb */
   pc = vabdq_u16(p1, pc); /* pc */

   p1 = vcleq_u16(pa, pb); /* pa <= pb */
   pa = vcleq_u16(pa, pc); /* pa <= pc */
   pb = vcleq_u16(pb, pc); /* pb <= pc */

   p1 = vandq_u16(p1, pa); /* pa <= pb && pa <= pc */

   d = vmovn_u16(pb);
   e = vmovn_u16(p1);

   d = vbsl_u8(d, b, c);
   e = vbsl_u8(e, a, d);

   return e;
}

static void
png_read_filter_row_paeth3_neon(png_row_info *row_info, png_byte *row,
    const png_byte *prev_row)
{
   png_byte *rp = row;
   const png_byte *pp = prev_row;
   png_byte *rp_stop = row + row_info->rowbytes;
   uint8x8x2_t vrp;
   uint8x8_t vlast = vdup_n_u8(0);
   uint8x8x4_t vdest;

   vdest.val[3] = vdup_n_u8(0);
   vrp = png_neon_load16_pair(rp);

   png_debug(1, "in png_read_filter_row_paeth3_neon");

   for (; rp < rp_stop; pp += 12)
   {
      uint8x8x2_t vpp;
      uint8x8_t vtmp1, vtmp2, vtmp3;

      vpp = png_neon_load16_pair(pp);

      vdest.val[0] = paeth(vdest.val[3], vpp.val[0], vlast);
      vdest.val[0] = vadd_u8(vdest.val[0], vrp.val[0]);

      vtmp1 = vext_u8(vrp.val[0], vrp.val[1], 3);
      vtmp2 = vext_u8(vpp.val[0], vpp.val[1], 3);
      vdest.val[1] = paeth(vdest.val[0], vtmp2, vpp.val[0]);
      vdest.val[1] = vadd_u8(vdest.val[1], vtmp1);

      vtmp1 = vext_u8(vrp.val[0], vrp.val[1], 6);
      vtmp3 = vext_u8(vpp.val[0], vpp.val[1], 6);
      vdest.val[2] = paeth(vdest.val[1], vtmp3, vtmp2);
      vdest.val[2] = vadd_u8(vdest.val[2], vtmp1);

      vtmp1 = vext_u8(vrp.val[1], vrp.val[1], 1);
      vtmp2 = vext_u8(vpp.val[1], vpp.val[1], 1);

      vrp = png_neon_load16_pair(rp + 12);

      vdest.val[3] = paeth(vdest.val[2], vtmp2, vtmp3);
      vdest.val[3] = vadd_u8(vdest.val[3], vtmp1);

      vlast = vtmp2;

      png_neon_store4(rp, vdest.val[0]);
      rp += 3;
      png_neon_store4(rp, vdest.val[1]);
      rp += 3;
      png_neon_store4(rp, vdest.val[2]);
      rp += 3;
      png_neon_store4(rp, vdest.val[3]);
      rp += 3;
   }
}

static void
png_read_filter_row_paeth4_neon(png_row_info *row_info, png_byte *row,
    const png_byte *prev_row)
{
   png_byte *rp = row;
   png_byte *rp_stop = row + row_info->rowbytes;
   const png_byte *pp = prev_row;
   uint8x8_t vlast = vdup_n_u8(0);
   uint8x8x4_t vdest;

   vdest.val[3] = vdup_n_u8(0);

   png_debug(1, "in png_read_filter_row_paeth4_neon");

   for (; rp < rp_stop; rp += 16, pp += 16)
   {
      uint8x8x4_t vrp, vpp;

      vrp = png_neon_load4_pixels(rp);
      vpp = png_neon_load4_pixels(pp);

      vdest.val[0] = paeth(vdest.val[3], vpp.val[0], vlast);
      vdest.val[0] = vadd_u8(vdest.val[0], vrp.val[0]);
      vdest.val[1] = paeth(vdest.val[0], vpp.val[1], vpp.val[0]);
      vdest.val[1] = vadd_u8(vdest.val[1], vrp.val[1]);
      vdest.val[2] = paeth(vdest.val[1], vpp.val[2], vpp.val[1]);
      vdest.val[2] = vadd_u8(vdest.val[2], vrp.val[2]);
      vdest.val[3] = paeth(vdest.val[2], vpp.val[3], vpp.val[2]);
      vdest.val[3] = vadd_u8(vdest.val[3], vrp.val[3]);

      vlast = vpp.val[3];

      png_neon_store4_pixels(rp, vdest);
   }
}
