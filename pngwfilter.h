/* Exact vector write filters. Included by the architecture headers for
 * each available vector width. Input rows need no extra padding. Vector
 * indices exclude the leading filter byte.
 *
 * Distributed under the libpng license, see png.h.
 */
static PNG_W_INLINE PNG_W_VECTOR
PNG_W_NAME(png_wresidual)(const png_byte *row, const png_byte *prev,
    unsigned int bpp, size_t i, int type)
{
   PNG_W_VECTOR x = PNG_W_LOAD(row + i);
   if (type == PNG_FILTER_VALUE_NONE)
      return x;
   if (type == PNG_FILTER_VALUE_SUB)
      return PNG_W_SUB(x, PNG_W_LOAD(row + i - bpp));
   if (type == PNG_FILTER_VALUE_UP)
      return PNG_W_SUB(x, PNG_W_LOAD(prev + i));
   if (type == PNG_FILTER_VALUE_AVG)
      return PNG_W_SUB(x, PNG_W_NAME(png_wavg)(
          PNG_W_LOAD(row + i - bpp), PNG_W_LOAD(prev + i)));

   return PNG_W_SUB(x, PNG_W_NAME(png_wpaeth)(PNG_W_LOAD(row + i - bpp),
       PNG_W_LOAD(prev + i), PNG_W_LOAD(prev + i - bpp)));
}

/* limit == 0 means a fixed filter: emit the entire row without scoring.
 * Otherwise the caller needs the residuals only for a strictly better
 * score. All sums are bounded by the guard in png_write_find_filter.
 */
static PNG_W_INLINE size_t
PNG_W_NAME(png_wfilter)(png_struct *pp, size_t n, unsigned int bpp,
    int type, size_t limit, size_t sum, png_byte *dst)
{
   const png_byte *row = pp->row_buf + 1;
   const png_byte *prev = pp->prev_row != NULL ? pp->prev_row + 1 : NULL;
   png_byte *out = type == PNG_FILTER_VALUE_NONE ? NULL : dst + 1;
   size_t i = type == PNG_FILTER_VALUE_NONE || type == PNG_FILTER_VALUE_UP ?
       0 : bpp;

   while (n-i >= PNG_W_BYTES)
   {
      PNG_W_ACC acc = PNG_W_ZERO();
      size_t end = i + 8*PNG_W_BYTES;
      if (end > n)
         end = n;
      do
      {
         PNG_W_VECTOR v = PNG_W_NAME(png_wresidual)(row, prev, bpp, i, type);
         if (type != PNG_FILTER_VALUE_NONE)
            PNG_W_STORE(out + i, v);
         if (limit != 0)
            acc = PNG_W_NAME(png_wadd)(acc, v);
         i += PNG_W_BYTES;
      }
      while (end-i >= PNG_W_BYTES);

      if (limit != 0)
      {
         sum += PNG_W_NAME(png_wsum)(acc);
         if (sum >= limit)
            return sum;
      }
   }

   if (i < n)
   {
      /* The last vector ends exactly at the row boundary. Overlapping
       * stores repeat identical bytes. Mask the overlap out of the score.
       */
      PNG_W_VECTOR v = PNG_W_NAME(png_wresidual)(row, prev, bpp,
          n-PNG_W_BYTES, type);
      if (type != PNG_FILTER_VALUE_NONE)
         PNG_W_STORE(out + n-PNG_W_BYTES, v);
      if (limit != 0)
      {
         PNG_W_VECTOR mask = PNG_W_LOAD(png_wtail + 64-PNG_W_BYTES + (n-i));
         sum += PNG_W_NAME(png_wsum)(PNG_W_NAME(png_wadd)(PNG_W_ZERO(),
             PNG_W_AND(v, mask)));
      }
   }
   return sum;
}

static PNG_W_INLINE void
PNG_W_NAME(png_wscore5)(PNG_W_ACC *s, PNG_W_VECTOR v, PNG_W_VECTOR a,
    PNG_W_VECTOR b, PNG_W_VECTOR c)
{
   s[0] = PNG_W_NAME(png_wadd)(s[0], v);
   s[1] = PNG_W_NAME(png_wadd)(s[1], PNG_W_SUB(v, a));
   s[2] = PNG_W_NAME(png_wadd)(s[2], PNG_W_SUB(v, b));
   s[3] = PNG_W_NAME(png_wadd)(s[3], PNG_W_SUB(v,
       PNG_W_NAME(png_wavg)(a, b)));
   s[4] = PNG_W_NAME(png_wadd)(s[4], PNG_W_SUB(v,
       PNG_W_NAME(png_wpaeth)(a, b, c)));
}

/* Score the full mask in one pass. No trial output is needed here.
 * The caller has already scored the first pixel.
 */
static PNG_W_TARGET void
PNG_W_NAME(png_wscore_all)(png_struct *pp, size_t n, unsigned int bpp,
    size_t *sums)
{
   const png_byte *row = pp->row_buf + 1, *prev = pp->prev_row + 1;
   size_t i = bpp;
   int type;

   /* At most 129 vectors including the tail. NEON accumulates two bytes
    * per 16-bit lane per vector, so even 129*2*128 fits. The full image
    * width need not fit the vector accumulators.
    */
   while (i < n)
   {
      PNG_W_ACC acc[5];
      size_t count = (n-i)/PNG_W_BYTES;
      if (count > 128)
         count = 128;
      for (type = 0; type < 5; ++type)
         acc[type] = PNG_W_ZERO();

      while (count != 0)
      {
         PNG_W_NAME(png_wscore5)(acc, PNG_W_LOAD(row+i),
             PNG_W_LOAD(row+i-bpp), PNG_W_LOAD(prev+i),
             PNG_W_LOAD(prev+i-bpp));
         i += PNG_W_BYTES;
         --count;
      }

      if (i < n && n-i < PNG_W_BYTES)
      {
         size_t j = n-PNG_W_BYTES;
         PNG_W_VECTOR m = PNG_W_LOAD(png_wtail+64-PNG_W_BYTES+(n-i));
         PNG_W_NAME(png_wscore5)(acc, PNG_W_AND(PNG_W_LOAD(row+j), m),
             PNG_W_AND(PNG_W_LOAD(row+j-bpp), m),
             PNG_W_AND(PNG_W_LOAD(prev+j), m),
             PNG_W_AND(PNG_W_LOAD(prev+j-bpp), m));
         i = n;
      }

      for (type = 0; type < 5; ++type)
         sums[type] += PNG_W_NAME(png_wsum)(acc[type]);
   }
}

static PNG_W_TARGET size_t
PNG_W_NAME(png_write_filter)(png_struct *pp, size_t n, unsigned int bpp,
    int type, size_t limit, png_byte *dst)
{
   size_t sum = 0;

   if (type != PNG_FILTER_VALUE_NONE)
      dst[0] = (png_byte)type;

   /* Only predictors with a left dependency need a scalar prefix. */
   if (type != PNG_FILTER_VALUE_NONE && type != PNG_FILTER_VALUE_UP)
   {
      unsigned int i;
      for (i = 1; i <= bpp; ++i)
      {
         int p = type == PNG_FILTER_VALUE_SUB ? 0 :
             type == PNG_FILTER_VALUE_AVG ? pp->prev_row[i]/2 :
             pp->prev_row[i];
         unsigned int v = dst[i] = (png_byte)(pp->row_buf[i] - p);
         if (limit != 0)
            sum += v < 128 ? v : 256-v;
      }
   }

   /* Specialize the predictor outside the loop. */
   switch (type)
   {
      case PNG_FILTER_VALUE_NONE:
         return PNG_W_NAME(png_wfilter)(pp, n, bpp, PNG_FILTER_VALUE_NONE,
             limit, sum, dst);
      case PNG_FILTER_VALUE_SUB:
         return PNG_W_NAME(png_wfilter)(pp, n, bpp, PNG_FILTER_VALUE_SUB,
             limit, sum, dst);
      case PNG_FILTER_VALUE_UP:
         return PNG_W_NAME(png_wfilter)(pp, n, bpp, PNG_FILTER_VALUE_UP,
             limit, sum, dst);
      case PNG_FILTER_VALUE_AVG:
         return PNG_W_NAME(png_wfilter)(pp, n, bpp, PNG_FILTER_VALUE_AVG,
             limit, sum, dst);
      default:
         return PNG_W_NAME(png_wfilter)(pp, n, bpp, PNG_FILTER_VALUE_PAETH,
             limit, sum, dst);
   }
}

static const png_write_filters PNG_W_NAME(png_write_filters) =
{
   PNG_W_NAME(png_write_filter),
   PNG_W_NAME(png_wscore_all)
};

#undef PNG_W_BYTES
#undef PNG_W_NAME
#undef PNG_W_VECTOR
#undef PNG_W_ACC
#undef PNG_W_LOAD
#undef PNG_W_STORE
#undef PNG_W_ZERO
#undef PNG_W_AND
#undef PNG_W_SUB
#undef PNG_W_TARGET
