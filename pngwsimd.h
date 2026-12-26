/* pngwsimd.h - private write filter dispatch for pngwutil.c.
 * Distributed under the libpng license, see png.h.
 */

/* Use the existing CPU switches but keep write dispatch independent of
 * read support. No new png_struct members or public option values.
 */
#if PNG_INTEL_SSE_IMPLEMENTATION > 0 && !defined(PNG_NO_HARDWARE) && \
    !defined(_M_ARM64EC)
#  define PNG_W_X86
#elif PNG_ARM_NEON_OPT > 0 && !defined(PNG_NO_HARDWARE) && \
    (defined(__aarch64__) || defined(_M_ARM64))
#  define PNG_W_NEON
#endif

#if defined(PNG_W_X86) || defined(PNG_W_NEON)
#  define PNG_W_SIMD
#  if defined(__GNUC__) || defined(__clang__)
#     define PNG_W_INLINE PNG_W_TARGET __inline__ __attribute__((always_inline))
#  elif defined(_MSC_VER)
#     define PNG_W_INLINE __forceinline
#  else
#     define PNG_W_INLINE
#  endif

/* An unaligned load straddling the midpoint selects the last k bytes. */
static const png_byte png_wtail[128] =
{
#  define PNG_W_16(x) x,x,x,x,x,x,x,x,x,x,x,x,x,x,x,x
   PNG_W_16(0), PNG_W_16(0), PNG_W_16(0), PNG_W_16(0),
   PNG_W_16(255), PNG_W_16(255), PNG_W_16(255), PNG_W_16(255)
#  undef PNG_W_16
};

#  ifdef PNG_W_X86
#     include <emmintrin.h>
#     define PNG_W_BYTES 16
#     define PNG_W_NAME(name) name##_sse2
#     define PNG_W_TARGET
#     include "intel/filter_write.h"
#  else
#     define PNG_W_TARGET
#     include "arm/filter_write.h"
#  endif
#  undef PNG_W_INLINE

static const png_write_filters *
png_get_write_filter(png_struct *pp, size_t n, unsigned int bpp)
{
   if (bpp == 0 || bpp > 8)
      return NULL;

   /* A vector and its left pixel must fit in the row. The x86
    * short-row path pads in registers and requires all five filters.
    * The first row can have a locally reduced mask.
    */
   if (n < 16 + bpp)
   {
#  ifdef PNG_W_X86
      if (n < 2 || n > 16 || pp->do_filter != PNG_ALL_FILTERS ||
          pp->row_number == 0)
#  endif
         return NULL;
   }

#  if defined(PNG_W_NEON) && defined(PNG_ARM_NEON_API_SUPPORTED)
   if (((pp->options >> PNG_ARM_NEON) & 3) != PNG_OPTION_ON)
      return NULL;
#  endif

#  ifdef PNG_W_X86
   return &png_write_filters_sse2;
#  else
   return &png_write_filters_neon;
#  endif
}
#endif /* PNG_W_SIMD */
