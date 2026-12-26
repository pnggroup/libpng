/* Private AArch64 write filter primitives.
 * Distributed under the libpng license, see png.h.
 */
#if defined(_MSC_VER) && !defined(__clang__) && defined(_M_ARM64)
#  include <arm64_neon.h>
#else
#  include <arm_neon.h>
#endif

#define PNG_W_BYTES 16
#define PNG_W_NAME(name) name##_neon
#define PNG_W_VECTOR uint8x16_t
#define PNG_W_ACC uint16x8_t
#define PNG_W_LOAD(p) vld1q_u8(p)
#define PNG_W_STORE(p,v) vst1q_u8(p,v)
#define PNG_W_ZERO() vdupq_n_u16(0)
#define PNG_W_AND(a,b) vandq_u8(a,b)
#define PNG_W_SUB(a,b) vsubq_u8(a,b)
#define png_wavg_neon vhaddq_u8

static PNG_W_INLINE uint8x16_t
png_wpaeth_neon(uint8x16_t a, uint8x16_t b, uint8x16_t c)
{
   /* See intel/filter_write.h for the endpoint tests. Use unsigned
    * halving in place of doubling, including ties at either endpoint.
    */
   uint8x16_t lo = vminq_u8(a, b);
   uint8x16_t hi = vmaxq_u8(a, b);
   uint8x16_t x = vsubq_u8(c, vminq_u8(c, lo));
   uint8x16_t y = vsubq_u8(hi, vminq_u8(c, hi));
   uint8x16_t v = vbslq_u8(vcleq_u8(x, vshrq_n_u8(y, 1)), hi, c);
   return vbslq_u8(vcleq_u8(y, vshrq_n_u8(x, 1)), lo, v);
}

static PNG_W_INLINE uint16x8_t
png_wadd_neon(uint16x8_t sum, uint8x16_t v)
{
   return vpadalq_u8(sum, vreinterpretq_u8_s8(vabsq_s8(
       vreinterpretq_s8_u8(v))));
}

static PNG_W_INLINE unsigned int
png_wsum_neon(uint16x8_t sum)
{
   return vaddlvq_u16(sum);
}

#include "../pngwfilter.h"

#undef png_wavg_neon
