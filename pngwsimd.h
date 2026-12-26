/* pngwsimd.h - private write filter dispatch for pngwutil.c.
 * Distributed under the libpng license, see png.h.
 */

/* Keep write dispatch independent of the decoder, including on write-only
 * builds. No new png_struct members or public option values.
 */
#if defined(PNG_TARGET_SPECIFIC_CODE_SUPPORTED) && \
    !defined(PNG_NO_TARGET_SPECIFIC_CODE) && !defined(PNG_NO_HARDWARE)
#  if !defined(_M_ARM64EC) && (defined(__SSE2__) || defined(_M_X64) || \
       (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#     define PNG_W_X86
#  elif (defined(__aarch64__) || defined(_M_ARM64)) && \
       (defined(__ARM_NEON) || defined(__ARM_NEON__) || defined(_M_ARM64))
#     define PNG_W_NEON
#  endif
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

/* Per-function targets keep AVX out of the baseline code. */
#     if (defined(__i386__) || defined(__x86_64__)) && \
         ((defined(__clang__) && __clang_major__ >= 7 && \
          !defined(_MSC_VER)) || (defined(__GNUC__) && __GNUC__ >= 8 && \
          !defined(__clang__) && !defined(__INTEL_COMPILER)))
#        include <immintrin.h>
#        define PNG_W_MULTIVERSION
#        define PNG_W_BYTES 32
#        define PNG_W_NAME(name) name##_avx2
#        define PNG_W_TARGET __attribute__((target("avx2")))
#        include "intel/filter_write.h"
#        define PNG_W_BYTES 64
#        define PNG_W_NAME(name) name##_avx512
#        if defined(__clang__) && __clang_major__ >= 19
#           define PNG_W_TARGET \
               __attribute__((target("avx512f,avx512bw,evex512")))
#        else
#           define PNG_W_TARGET __attribute__((target("avx512f,avx512bw")))
#        endif
#        include "intel/filter_write.h"
#     endif
#  else
#     define PNG_W_TARGET
#     include "arm/filter_write.h"
#  endif
#  undef PNG_W_INLINE

#  ifdef PNG_W_MULTIVERSION
#     include <cpuid.h>

/* Only execute XGETBV if CPUID says that the OS has enabled XSAVE. */
static __attribute__((target("xsave"))) unsigned int
png_write_xcr0(void)
{
   /* Clang expands the intrinsic to a long long cast in C90 mode. */
   return __extension__ (unsigned int)_xgetbv(0);
}

static unsigned int
png_write_cpuid(void)
{
   unsigned int a, b, c, d;
   unsigned int flags = PNG_FLAG_WRITE_CPU_CHECKED;

   if (__get_cpuid_max(0, NULL) < 7)
      return flags;
   __cpuid(1, a, b, c, d);
   if ((c & (bit_OSXSAVE | bit_AVX)) != (bit_OSXSAVE | bit_AVX))
      return flags;

   __cpuid_count(7, 0, a, b, c, d);
   if ((b & bit_AVX2) != 0)
   {
      flags |= PNG_FLAG_WRITE_AVX2;
      if ((b & (bit_AVX512F | bit_AVX512BW)) == (bit_AVX512F | bit_AVX512BW))
         flags |= PNG_FLAG_WRITE_AVX512;
   }
   return flags;
}

static png_uint_32
png_write_cpu(void)
{
#     if defined(__GCC_ATOMIC_INT_LOCK_FREE) && __GCC_ATOMIC_INT_LOCK_FREE == 2
   /* CPUID can trap to a hypervisor. Cache just its feature bits, using
    * one lock-free word. Concurrent first calls may repeat the probe.
    * No other data is published, so relaxed ordering suffices.
    */
   static unsigned int features;
   unsigned int flags = __atomic_load_n(&features, __ATOMIC_RELAXED);
   if (flags == 0)
   {
      flags = png_write_cpuid();
      __atomic_store_n(&features, flags, __ATOMIC_RELAXED);
   }
#     else
   unsigned int flags = png_write_cpuid();
#     endif

   /* Check the OS-enabled register state separately for each writer. */
   if ((flags & PNG_FLAG_WRITE_AVX2) != 0)
   {
      unsigned int xcr0 = png_write_xcr0();
      if ((xcr0 & 6U) != 6U)
         return PNG_FLAG_WRITE_CPU_CHECKED;
      if ((xcr0 & 0xe0U) != 0xe0U)
         flags &= ~PNG_FLAG_WRITE_AVX512;
   }
   return flags;
}
#  endif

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

   /* Honor an explicit opt-out, even after the first row. Keep the
    * writer's original UNSET value visible to png_set_option.
    */
   if (((pp->options >> PNG_TARGET_SPECIFIC_CODE) & 3) == PNG_OPTION_OFF)
      return NULL;

#  ifdef PNG_W_X86
#     ifdef PNG_W_MULTIVERSION
   /* Prefer shorter vectors on narrow rows. Detect wider extensions
    * at most once per writer, without changing png_set_option's state.
    */
   if (n >= 64)
   {
      if ((pp->flags & PNG_FLAG_WRITE_CPU_CHECKED) == 0)
         pp->flags |= png_write_cpu();
      if (n >= 256 && (pp->flags & PNG_FLAG_WRITE_AVX512) != 0)
         return &png_write_filters_avx512;
      if ((pp->flags & PNG_FLAG_WRITE_AVX2) != 0)
         return &png_write_filters_avx2;
   }
#     endif
   return &png_write_filters_sse2;
#  else
   return &png_write_filters_neon;
#  endif
}
#endif /* PNG_W_SIMD */
