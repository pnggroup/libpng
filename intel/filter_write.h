/* Private write filter primitives. Included once for each x86 vector width.
 * Distributed under the libpng license, see png.h.
 */
#if PNG_W_BYTES == 64
#  define PNG_W_VECTOR __m512i
#  define PNG_W_OP(op) _mm512_##op
#  define PNG_W_ZERO() _mm512_setzero_si512()
#  define PNG_W_AND(a,b) _mm512_and_si512(a,b)
#  define PNG_W_XOR(a,b) _mm512_xor_si512(a,b)
#elif PNG_W_BYTES == 32
#  define PNG_W_VECTOR __m256i
#  define PNG_W_OP(op) _mm256_##op
#  define PNG_W_ZERO() _mm256_setzero_si256()
#  define PNG_W_AND(a,b) _mm256_and_si256(a,b)
#  define PNG_W_XOR(a,b) _mm256_xor_si256(a,b)
#else
#  define PNG_W_VECTOR __m128i
#  define PNG_W_OP(op) _mm_##op
#  define PNG_W_ZERO() _mm_setzero_si128()
#  define PNG_W_AND(a,b) _mm_and_si128(a,b)
#  define PNG_W_XOR(a,b) _mm_xor_si128(a,b)
#endif

#define PNG_W_SUB(a,b) PNG_W_OP(sub_epi8)(a,b)
#define PNG_W_ACC PNG_W_VECTOR

/* Fixed-size copies become unaligned vector instructions without
 * casting a byte pointer to a more strictly aligned pointer type.
 */
static PNG_W_INLINE PNG_W_VECTOR
PNG_W_NAME(png_wload)(const png_byte *p)
{
   PNG_W_VECTOR v;
   memcpy(&v, p, sizeof v);
   return v;
}

static PNG_W_INLINE void
PNG_W_NAME(png_wstore)(png_byte *p, PNG_W_VECTOR v)
{
   memcpy(p, &v, sizeof v);
}

#define PNG_W_LOAD(p) PNG_W_NAME(png_wload)(p)
#define PNG_W_STORE(p,v) PNG_W_NAME(png_wstore)(p,v)

static PNG_W_INLINE PNG_W_VECTOR
PNG_W_NAME(png_wavg)(PNG_W_VECTOR a, PNG_W_VECTOR b)
{
   /* PAVGB rounds up. Subtract one for odd sums. */
   return PNG_W_SUB(PNG_W_OP(avg_epu8)(a, b),
       PNG_W_AND(PNG_W_XOR(a, b), PNG_W_OP(set1_epi8)(1)));
}

/* Let lo = min(a,b), hi = max(a,b), x = max(c-lo,0), y = max(hi-c,0).
 * Outside [lo,hi] Paeth picks the opposite endpoint. Inside, the distances
 * for hi, lo and c are x, y and |x-y|. Thus hi wins if 2*x <= y, lo wins
 * if 2*y <= x, and c wins otherwise. Equality must favor the endpoint.
 * Since x+y <= 255, saturating a double cannot create a false tie.
 */
static PNG_W_INLINE PNG_W_VECTOR
PNG_W_NAME(png_wpaeth)(PNG_W_VECTOR a, PNG_W_VECTOR b, PNG_W_VECTOR c)
{
   PNG_W_VECTOR lo = PNG_W_OP(min_epu8)(a, b);
   PNG_W_VECTOR hi = PNG_W_OP(max_epu8)(a, b);
   PNG_W_VECTOR x = PNG_W_OP(subs_epu8)(c, lo);
   PNG_W_VECTOR y = PNG_W_OP(subs_epu8)(hi, c);
   PNG_W_VECTOR xx = PNG_W_OP(adds_epu8)(x, x);
   PNG_W_VECTOR yy = PNG_W_OP(adds_epu8)(y, y);

#if PNG_W_BYTES == 64
   PNG_W_VECTOR v = _mm512_mask_mov_epi8(c,
       _mm512_cmple_epu8_mask(xx, y), hi);
   return _mm512_mask_mov_epi8(v, _mm512_cmple_epu8_mask(yy, x), lo);
#else
   /* Move from c to the selected endpoint by +y or -x. */
   PNG_W_VECTOR to_hi = PNG_W_OP(cmpeq_epi8)(PNG_W_OP(min_epu8)(xx, y), xx);
   PNG_W_VECTOR to_lo = PNG_W_OP(cmpeq_epi8)(PNG_W_OP(min_epu8)(yy, x), yy);
   return PNG_W_SUB(PNG_W_OP(add_epi8)(c, PNG_W_AND(to_hi, y)),
       PNG_W_AND(to_lo, x));
#endif
}

static PNG_W_INLINE PNG_W_ACC
PNG_W_NAME(png_wadd)(PNG_W_ACC sum, PNG_W_VECTOR v)
{
   PNG_W_VECTOR z = PNG_W_ZERO();
   /* Treat the result as unsigned, in particular abs(0x80) == 128. */
#if PNG_W_BYTES == 16
   v = _mm_min_epu8(v, _mm_sub_epi8(z, v));
#else
   v = PNG_W_OP(abs_epi8)(v);
#endif
   return PNG_W_OP(add_epi64)(sum, PNG_W_OP(sad_epu8)(v, z));
}

static PNG_W_INLINE unsigned int
PNG_W_NAME(png_wsum)(PNG_W_ACC sum)
{
   /* The reduced sum of at most 129 vectors fits in 32 bits. */
#if PNG_W_BYTES == 64
   return (unsigned int)_mm512_reduce_add_epi64(sum);
#else
#  if PNG_W_BYTES == 32
   __m128i v = _mm_add_epi64(_mm256_castsi256_si128(sum),
       _mm256_extracti128_si256(sum, 1));
#  else
   __m128i v = sum;
#  endif
   return (unsigned int)_mm_cvtsi128_si32(_mm_add_epi64(v,
       _mm_srli_si128(v, 8)));
#endif
}

#if PNG_W_BYTES == 16
/* For 2..16 bytes all five predictions fit in registers. Load the two
 * ends of the row, allowing overlap, and place it in the high lanes.
 * Zero low lanes produce zero predictors to the left of the first pixel.
 * The shift discards the overlap, including the entire first load for
 * lengths 2, 4 and 8. No load crosses the row boundary.
 */
static __m128i
png_load_tiny_row(const png_byte *p, unsigned int n)
{
   __m128i x = _mm_setzero_si128(), y = _mm_setzero_si128();

   if (n >= 8)
   {
      memcpy(&x, p, 8);
      memcpy(&y, p+n-8, 8);
      x = _mm_sll_epi64(x, _mm_cvtsi32_si128((int)(16-n)*8));
      return _mm_unpacklo_epi64(x, y);
   }
   if (n >= 4)
   {
      memcpy(&x, p, 4);
      memcpy(&y, p+n-4, 4);
      x = _mm_sll_epi32(x, _mm_cvtsi32_si128((int)(8-n)*8));
      return _mm_slli_si128(_mm_unpacklo_epi32(x, y), 8);
   }

   memcpy(&x, p, 2);
   memcpy(&y, p+n-2, 2);
   x = _mm_sll_epi16(x, _mm_cvtsi32_si128((int)(4-n)*8));
   return _mm_slli_si128(_mm_unpacklo_epi16(x, y), 12);
}

/* This path is only for the full adaptive mask. Keep all the residuals
 * until a winner is known, without repeating predictor work on output.
 */
static png_byte *
png_filter_tiny_row(png_struct *pp, unsigned int n, unsigned int bpp)
{
   __m128i r[5], a, b, c;
   unsigned int best;
   png_byte *out = pp->row_buf;
   int i, win = 0;

   r[0] = png_load_tiny_row(out+1, n);
   b = png_load_tiny_row(pp->prev_row+1, n);

   /* PSLLDQ takes an immediate shift count. */
   switch (bpp)
   {
#  define PNG_W_SHIFT(k) case k: a = _mm_slli_si128(r[0], k); \
      c = _mm_slli_si128(b, k); break
      PNG_W_SHIFT(1);
      PNG_W_SHIFT(2);
      PNG_W_SHIFT(3);
      PNG_W_SHIFT(4);
      PNG_W_SHIFT(5);
      PNG_W_SHIFT(6);
      PNG_W_SHIFT(7);
#  undef PNG_W_SHIFT
      default:
         a = _mm_slli_si128(r[0], 8);
         c = _mm_slli_si128(b, 8);
         break;
   }

   r[1] = _mm_sub_epi8(r[0], a);
   r[2] = _mm_sub_epi8(r[0], b);
   r[3] = _mm_sub_epi8(r[0], png_wavg_sse2(a, b));
   r[4] = _mm_sub_epi8(r[0], png_wpaeth_sse2(a, b, c));
   best = png_wsum_sse2(png_wadd_sse2(_mm_setzero_si128(), r[0]));
   for (i = 1; i <= PNG_FILTER_VALUE_PAETH; ++i)
   {
      unsigned int sum = png_wsum_sse2(png_wadd_sse2(_mm_setzero_si128(),
          r[i]));
      if (sum < best)
      {
         win = i;
         best = sum;
         out = png_keep_trial_row(pp);
      }
   }

   if (win != 0)
   {
      png_byte temp[16];
      out[0] = (png_byte)win;
      memcpy(temp, &r[win], 16);
      if (n >= 8)
      {
         memcpy(out+1, temp+16-n, 8);
         memcpy(out+n-7, temp+8, 8);
      }
      else if (n >= 4)
      {
         memcpy(out+1, temp+16-n, 4);
         memcpy(out+n-3, temp+12, 4);
      }
      else
      {
         memcpy(out+1, temp+16-n, 2);
         memcpy(out+n-1, temp+14, 2);
      }
   }
   return out;
}
#endif

#include "../pngwfilter.h"

#undef PNG_W_OP
#undef PNG_W_XOR
