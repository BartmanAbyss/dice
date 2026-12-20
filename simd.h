#ifndef SIMD_H
#define SIMD_H

// The few vector instructions that are needed, for x64 (SSE2) and ARM64 (NEON).
// Both must calculate exactly the same. So don't use fused multiply-add: the compiler isn't allowed to either, see
// -ffp-contract in the Makefile.

#if defined(_M_X64) || defined(__x86_64__)

#include <emmintrin.h>

namespace simd {

typedef __m128 Float4;
typedef __m128d Double2;
typedef __m128d Mask2; // for Double2

inline Float4 load(const float* p) { return _mm_loadu_ps(p); }
inline Float4 set(float a, float b, float c, float d) { return _mm_setr_ps(a, b, c, d); }
inline Float4 set(float f) { return _mm_set1_ps(f); }
inline Float4 add(Float4 a, Float4 b) { return _mm_add_ps(a, b); }
inline Float4 mul(Float4 a, Float4 b) { return _mm_mul_ps(a, b); }
inline void store(float* p, Float4 v) { _mm_storeu_ps(p, v); }

inline Double2 load(const double* p) { return _mm_loadu_pd(p); }
inline Double2 set(double d) { return _mm_set1_pd(d); }
inline Double2 add(Double2 a, Double2 b) { return _mm_add_pd(a, b); }
inline Double2 mul(Double2 a, Double2 b) { return _mm_mul_pd(a, b); }
inline void store(double* p, Double2 v) { _mm_storeu_pd(p, v); }

inline Mask2 no_mask() { return _mm_setzero_pd(); }
inline Mask2 less(Double2 a, Double2 b) { return _mm_cmplt_pd(a, b); }
inline Mask2 either(Mask2 a, Mask2 b) { return _mm_or_pd(a, b); }
inline bool any(Mask2 m) { return _mm_movemask_pd(m) != 0; }

inline void prefetch(const void* p) { _mm_prefetch((const char*)p, _MM_HINT_T0); }
inline void pause() { _mm_pause(); } // in loops that wait for another thread

}

#elif defined(__aarch64__)

#include <arm_neon.h>

namespace simd {

typedef float32x4_t Float4;
typedef float64x2_t Double2;
typedef uint64x2_t Mask2; // for Double2

inline Float4 load(const float* p) { return vld1q_f32(p); }
inline Float4 set(float a, float b, float c, float d) { const float f[] = { a, b, c, d }; return vld1q_f32(f); }
inline Float4 set(float f) { return vdupq_n_f32(f); }
inline Float4 add(Float4 a, Float4 b) { return vaddq_f32(a, b); }
inline Float4 mul(Float4 a, Float4 b) { return vmulq_f32(a, b); }
inline void store(float* p, Float4 v) { vst1q_f32(p, v); }

inline Double2 load(const double* p) { return vld1q_f64(p); }
inline Double2 set(double d) { return vdupq_n_f64(d); }
inline Double2 add(Double2 a, Double2 b) { return vaddq_f64(a, b); }
inline Double2 mul(Double2 a, Double2 b) { return vmulq_f64(a, b); }
inline void store(double* p, Double2 v) { vst1q_f64(p, v); }

inline Mask2 no_mask() { return vdupq_n_u64(0); }
inline Mask2 less(Double2 a, Double2 b) { return vcltq_f64(a, b); }
inline Mask2 either(Mask2 a, Mask2 b) { return vorrq_u64(a, b); }
inline bool any(Mask2 m) { return vmaxvq_u32(vreinterpretq_u32_u64(m)) != 0; }

inline void prefetch(const void* p) { __builtin_prefetch(p); }
inline void pause() { __asm__ volatile("yield"); } // in loops that wait for another thread

}

#else
	#error "simd.h not implemented for this processor"
#endif

#endif
