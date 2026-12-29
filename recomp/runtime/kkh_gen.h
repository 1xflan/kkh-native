/* Included by every generated file: instruction semantics. */
#ifndef KKH_GEN_H
#define KKH_GEN_H
#include "kkh_cpu.h"
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef unsigned __int128 u128; typedef __int128 s128;
#define VT(n, t) typedef t n __attribute__((vector_size(16)))
VT(v16u8, u8); VT(v8u16, u16); VT(v4u32, u32); VT(v2u64, u64);
VT(v16s8, s8); VT(v8s16, s16); VT(v4s32, s32); VT(v2s64, s64); VT(v4f, float); VT(v2d, double);
typedef v2u64 V;
#if defined(__APPLE__) || defined(__linux__)
#define HIDDEN __attribute__((visibility("hidden")))
#else
#define HIDDEN
#endif
extern HIDDEN u8 kkh_image[];
#define G(off) ((u64)(uintptr_t)(kkh_image + (off)))
#define INL static inline __attribute__((always_inline, unused))
#define COLD __attribute__((cold, noinline))
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define BAR __asm__ volatile("" ::: "memory")

/* ---- memory: unaligned, may alias anything */
#define MT(n, t) typedef t n __attribute__((may_alias, aligned(1)))
MT(mu8, u8); MT(mu16, u16); MT(mu32, u32); MT(mu64, u64); MT(mv, V);
#define P(t, a) ((t *)(uintptr_t)(a))
#define LD8(a) (*P(mu8, a))
#define LD16(a) (*P(mu16, a))
#define LD32(a) (*P(mu32, a))
#define LD64(a) (*P(mu64, a))
#define LDV(a) (*P(mv, a))
#define ST8(a, x) (*P(mu8, a) = (u8)(x))
#define ST16(a, x) (*P(mu16, a) = (u16)(x))
#define ST32(a, x) (*P(mu32, a) = (u32)(x))
#define ST64(a, x) (*P(mu64, a) = (u64)(x))
#define STV(a, x) (*P(mv, a) = (V)(x))
/* ordered accesses; the architecture requires natural alignment here */
#define LA(n, t) INL t LDA##n(u64 a) { return __atomic_load_n((t *)(uintptr_t)a, __ATOMIC_SEQ_CST); } \
    INL void STL##n(u64 a, t x) { __atomic_store_n((t *)(uintptr_t)a, x, __ATOMIC_SEQ_CST); } \
    INL int CAS##n(u64 a, u64 e, u64 x) { t o = (t)e; \
        return __atomic_compare_exchange_n((t *)(uintptr_t)a, &o, (t)x, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
LA(8, u8) LA(16, u16) LA(32, u32) LA(64, u64)
#define FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define FENCE_LD() __atomic_thread_fence(__ATOMIC_ACQUIRE)
#define FENCE_ST() __atomic_thread_fence(__ATOMIC_RELEASE)

/* ---- integer */
INL u32 ror32(u32 a, u32 n) { n &= 31; return a >> n | a << (-n & 31); }
INL u64 ror64(u64 a, u32 n) { n &= 63; return a >> n | a << (-n & 63); }
INL u32 udiv32(u32 a, u32 b) { return b ? a / b : 0; }
INL u64 udiv64(u64 a, u64 b) { return b ? a / b : 0; }
INL u32 sdiv32(u32 a, u32 b) { return !b ? 0 : b == ~0u ? 0u - a : (u32)((s32)a / (s32)b); }
INL u64 sdiv64(u64 a, u64 b) { return !b ? 0 : b == ~0ull ? 0ull - a : (u64)((s64)a / (s64)b); }
INL u32 clz32(u32 a) { return a ? (u32)__builtin_clz(a) : 32; }
INL u64 clz64(u64 a) { return a ? (u64)__builtin_clzll(a) : 64; }
INL u32 cls32(u32 a) { return clz32((a ^ (u32)((s32)a >> 31)) << 1 | 1); }
INL u64 cls64(u64 a) { return clz64((a ^ (u64)((s64)a >> 63)) << 1 | 1); }
INL u64 rbit64(u64 a) {
    a = (a >> 1 & 0x5555555555555555ull) | (a & 0x5555555555555555ull) << 1;
    a = (a >> 2 & 0x3333333333333333ull) | (a & 0x3333333333333333ull) << 2;
    a = (a >> 4 & 0x0f0f0f0f0f0f0f0full) | (a & 0x0f0f0f0f0f0f0f0full) << 4;
    return __builtin_bswap64(a);
}
INL u32 rbit32(u32 a) { return (u32)(rbit64(a) >> 32); }
INL u64 rev16_64(u64 a) { return (a >> 8 & 0x00ff00ff00ff00ffull) | (a & 0x00ff00ff00ff00ffull) << 8; }
INL u64 rev32_64(u64 a) { a = __builtin_bswap64(a); return a >> 32 | a << 32; }

/* flags written in full only when they leave the block */
#define NZ_(r, sh) (fN = (u32)((r) >> sh), fZ = (r) == 0)
#define FL_SUB(T, sh, a, b) do { T a_ = (a), b_ = (b), r_ = (T)(a_ - b_); NZ_(r_, sh); fC = a_ >= b_; fV = (u32)(((a_ ^ b_) & (a_ ^ r_)) >> sh); } while (0)
#define FL_ADD(T, sh, a, b) do { T a_ = (a), b_ = (b), r_ = (T)(a_ + b_); NZ_(r_, sh); fC = r_ < a_; fV = (u32)((~(a_ ^ b_) & (a_ ^ r_)) >> sh); } while (0)
#define FL_LOG(T, sh, r) do { T r_ = (r); NZ_(r_, sh); fC = 0; fV = 0; } while (0)
#define FL_FCMP(a, b) do { int lt_ = (a) < (b), eq_ = (a) == (b), gt_ = (a) > (b); fN = (u32)lt_; fZ = (u32)eq_; fC = (u32)!lt_; fV = (u32)!(lt_ | eq_ | gt_); } while (0)
#define FL_IMM(n) (fN = (n) >> 3 & 1, fZ = (n) >> 2 & 1, fC = (n) >> 1 & 1, fV = (n) & 1)
#define ADC_(T, sh, d, a, b, ci) do { T a_ = (a), b_ = (b); u32 ci_ = (ci); u128 s_ = (u128)a_ + b_ + ci_; T q_ = (T)s_; \
    NZ_(q_, sh); fC = (u32)(s_ >> (sh + 1)) & 1; fV = (u32)((~(a_ ^ b_) & (a_ ^ q_)) >> sh); d = q_; } while (0)

/* ---- floating point: NaN results follow the ARM rules (first signalling, then first quiet, else default) */
INL u32 f2u(float f) { u32 u; memcpy(&u, &f, 4); return u; }
INL float u2f(u32 u) { float f; memcpy(&f, &u, 4); return f; }
INL u64 d2u(double f) { u64 u; memcpy(&u, &f, 8); return u; }
INL double u2d(u64 u) { double f; memcpy(&f, &u, 8); return f; }
INL int nan32(u32 a) { return (a & 0x7fffffff) > 0x7f800000; }
INL int nan64(u64 a) { return (a & 0x7fffffffffffffffull) > 0x7ff0000000000000ull; }
/* The operand bits are passed as integers so that no compiler folding can change a NaN. */
static COLD __attribute__((unused)) u32 pnan32(u32 a, u32 b) {
    if (nan32(a) && !(a & 0x400000)) return a | 0x400000;
    if (nan32(b) && !(b & 0x400000)) return b | 0x400000;
    return nan32(a) ? a : nan32(b) ? b : 0x7fc00000u;
}
static COLD __attribute__((unused)) u64 pnan64(u64 a, u64 b) {
    const u64 q = 1ull << 51;
    if (nan64(a) && !(a & q)) return a | q;
    if (nan64(b) && !(b & q)) return b | q;
    return nan64(a) ? a : nan64(b) ? b : 0x7ff8000000000000ull;
}
#define FOP2(n, op) INL u32 n##s(u32 a, u32 b) { u32 r = f2u(u2f(a) op u2f(b)); return UNLIKELY(nan32(r)) ? pnan32(a, b) : r; } \
    INL u64 n##d(u64 a, u64 b) { u64 r = d2u(u2d(a) op u2d(b)); return UNLIKELY(nan64(r)) ? pnan64(a, b) : r; }
FOP2(fadd, +) FOP2(fsub, -) FOP2(fmul, *) FOP2(fdiv, /)
INL float FR(float r, float a, float b) { return UNLIKELY(r != r) ? u2f(pnan32(f2u(a), f2u(b))) : r; }
INL double DR(double r, double a, double b) { return UNLIKELY(r != r) ? u2d(pnan64(d2u(a), d2u(b))) : r; }
INL float FNEG(float a) { return u2f(f2u(a) ^ 0x80000000u); }
INL double DNEG(double a) { return u2d(d2u(a) ^ 1ull << 63); }
INL float FABS(float a) { return u2f(f2u(a) & 0x7fffffffu); }
INL double DABS(double a) { return u2d(d2u(a) & ~(1ull << 63)); }
INL float FSQRT(float a) { return FR(__builtin_sqrtf(a), a, a); }
INL double DSQRT(double a) { return DR(__builtin_sqrt(a), a, a); }
INL float FMAX(float a, float b) { return UNLIKELY(a != a || b != b) ? FR(a + b, a, b) : a == b ? u2f(f2u(a) & f2u(b)) : a > b ? a : b; }
INL float FMIN(float a, float b) { return UNLIKELY(a != a || b != b) ? FR(a + b, a, b) : a == b ? u2f(f2u(a) | f2u(b)) : a < b ? a : b; }
INL double DMAX(double a, double b) { return UNLIKELY(a != a || b != b) ? DR(a + b, a, b) : a == b ? u2d(d2u(a) & d2u(b)) : a > b ? a : b; }
INL double DMIN(double a, double b) { return UNLIKELY(a != a || b != b) ? DR(a + b, a, b) : a == b ? u2d(d2u(a) | d2u(b)) : a < b ? a : b; }
INL int qnan32(u32 a) { return nan32(a) && (a & 0x400000); }
INL int qnan64(u64 a) { return nan64(a) && (a >> 51 & 1); }
#define NMF(n, base) INL float F##n(float a, float b) { int qa = qnan32(f2u(a)), qb = qnan32(f2u(b)); \
        return UNLIKELY(qa != qb) ? (qa ? (b != b ? u2f(f2u(b) | 0x400000) : b) : (a != a ? u2f(f2u(a) | 0x400000) : a)) : F##base(a, b); } \
    INL double D##n(double a, double b) { int qa = qnan64(d2u(a)), qb = qnan64(d2u(b)); \
        return UNLIKELY(qa != qb) ? (qa ? (b != b ? u2d(d2u(b) | 1ull << 51) : b) : (a != a ? u2d(d2u(a) | 1ull << 51) : a)) : D##base(a, b); }
NMF(MAXNM, MAX) NMF(MINNM, MIN)
INL double CVT_SD(float a) { return UNLIKELY(a != a) ? u2d((u64)(f2u(a) >> 31) << 63 | 0x7ff8000000000000ull | (u64)(f2u(a) & 0x3fffff) << 29) : (double)a; }
INL float CVT_DS(double a) { return UNLIKELY(a != a) ? u2f((u32)(d2u(a) >> 63) << 31 | 0x7fc00000u | (u32)(d2u(a) >> 29 & 0x3fffff)) : (float)a; }
/* rounding to integral, NaN quieted */
#define RND(n, f, g) INL float F##n(float a) { return UNLIKELY(a != a) ? u2f(f2u(a) | 0x400000) : __builtin_##g(a); } \
    INL double D##n(double a) { return UNLIKELY(a != a) ? u2d(d2u(a) | 1ull << 51) : __builtin_##f(a); }
RND(FLOOR, floor, floorf) RND(CEIL, ceil, ceilf) RND(TRUNC, trunc, truncf) RND(NEAREST, rint, rintf) RND(ROUNDA, round, roundf)
/* saturating conversions; a float is exact as a double */
INL u32 D2S32(double a) { return a >= 2147483648.0 ? 0x7fffffffu : a > -2147483649.0 ? (u32)(s32)a : a != a ? 0 : 0x80000000u; }
INL u32 D2U32(double a) { return a >= 4294967296.0 ? 0xffffffffu : a > -1.0 ? (u32)(s64)a : 0; }
INL u64 D2S64(double a) { return a >= 9223372036854775808.0 ? 0x7fffffffffffffffull : a >= -9223372036854775808.0 ? (u64)(s64)a : a != a ? 0 : 1ull << 63; }
INL u64 D2U64(double a) { return a >= 18446744073709551616.0 ? ~0ull : a >= 9223372036854775808.0 ? (u64)(s64)(a - 9223372036854775808.0) ^ 1ull << 63 : a > -1.0 ? (u64)(s64)a : 0; }

/* ---- vector register views */
#define RB(v) (((v16u8)(v))[0])
#define RH(v) (((v8u16)(v))[0])
#define RS(v) (((v4u32)(v))[0])
#define RD(v) ((v)[0])
#define RF(v) (((v4f)(v))[0])
#define RDF(v) (((v2d)(v))[0])
#define WB(e) ((V){(u8)(e), 0})
#define WH(e) ((V){(u16)(e), 0})
#define WS(e) ((V){(u32)(e), 0})
#define WD(e) ((V){(u64)(e), 0})
#define WF(e) ((V)(v4f){(e), 0, 0, 0})
#define WDF(e) ((V)(v2d){(e), 0})
#define LOW(e) LOW_((V)(e))
INL V LOW_(V a) { return (V){a[0], 0}; }
INL V HI2(V d, V r) { return (V){d[0], r[0]}; }              /* xtn2-style: keep low half of d */
INL V UP(V a) { return (V){a[1], 0}; }
#define EACH(n) for (int i = 0; i < (n); i++)
#define ACC(T, v) ((T)(v))
#define LANEW(n, Vt, t, N) INL V INS##n(V a, int k, t x) { Vt r = (Vt)a; r[k] = x; return (V)r; } \
    INL V DUP##n(t x) { Vt r; EACH(N) r[i] = x; return (V)r; }
LANEW(8, v16u8, u8, 16) LANEW(16, v8u16, u16, 8) LANEW(32, v4u32, u32, 4) LANEW(64, v2u64, u64, 2)
/* lane-wise helpers for each element size: n bits, unsigned/signed vector types, lane count */
#define SHL_U(n, x, s) ((s) >= 0 ? ((s) < n ? (x) << (s) : 0) : ((s) > -n ? (x) >> -(s) : 0))
#define PERLANE(n, U, S, u, s, N) \
    INL V USHL##n(V a, V b) { U r = (U)a; EACH(N) { int k = (s8)((U)b)[i]; r[i] = (u)SHL_U(n, r[i], k); } return (V)r; } \
    INL V SSHL##n(V a, V b) { U r = (U)a; EACH(N) { int k = (s8)((U)b)[i]; r[i] = k >= 0 ? (u)(k < n ? r[i] << k : 0) : (u)((s)r[i] >> (k > -n ? -k : n - 1)); } return (V)r; } \
    INL V ADDP##n(V a, V b) { U r; EACH(N / 2) { r[i] = (u)(((U)a)[2 * i] + ((U)a)[2 * i + 1]); r[i + N / 2] = (u)(((U)b)[2 * i] + ((U)b)[2 * i + 1]); } return (V)r; } \
    INL V UMAX##n(V a, V b) { U m = (U)((U)a > (U)b); return (V)(((U)a & m) | ((U)b & ~m)); } \
    INL V UMIN##n(V a, V b) { U m = (U)((U)a < (U)b); return (V)(((U)a & m) | ((U)b & ~m)); } \
    INL V SMAX##n(V a, V b) { U m = (U)((S)a > (S)b); return (V)(((U)a & m) | ((U)b & ~m)); } \
    INL V SMIN##n(V a, V b) { U m = (U)((S)a < (S)b); return (V)(((U)a & m) | ((U)b & ~m)); } \
    INL V ZIP1_##n(V a, V b) { U r; EACH(N / 2) { r[2 * i] = ((U)a)[i]; r[2 * i + 1] = ((U)b)[i]; } return (V)r; } \
    INL V ZIP2_##n(V a, V b) { U r; EACH(N / 2) { r[2 * i] = ((U)a)[i + N / 2]; r[2 * i + 1] = ((U)b)[i + N / 2]; } return (V)r; } \
    INL V UZP1_##n(V a, V b) { U r; EACH(N / 2) { r[i] = ((U)a)[2 * i]; r[i + N / 2] = ((U)b)[2 * i]; } return (V)r; } \
    INL V UZP2_##n(V a, V b) { U r; EACH(N / 2) { r[i] = ((U)a)[2 * i + 1]; r[i + N / 2] = ((U)b)[2 * i + 1]; } return (V)r; } \
    INL V TRN1_##n(V a, V b) { U r; EACH(N / 2) { r[2 * i] = ((U)a)[2 * i]; r[2 * i + 1] = ((U)b)[2 * i]; } return (V)r; } \
    INL V TRN2_##n(V a, V b) { U r; EACH(N / 2) { r[2 * i] = ((U)a)[2 * i + 1]; r[2 * i + 1] = ((U)b)[2 * i + 1]; } return (V)r; } \
    INL u64 ADDV##n(V a, int m) { u r = 0; EACH(m) r = (u)(r + ((U)a)[i]); return r; }
PERLANE(8, v16u8, v16s8, u8, s8, 16) PERLANE(16, v8u16, v8s16, u16, s16, 8)
PERLANE(32, v4u32, v4s32, u32, s32, 4) PERLANE(64, v2u64, v2s64, u64, s64, 2)
/* widening and narrowing between n and 2n bits; the source half has already been moved to the bottom */
#define WIDE(n, w, U, S, W, WS_, u, s, wu, ws, N) \
    INL V UXTL##n(V a) { W r; EACH(N) r[i] = ((U)a)[i]; return (V)r; } \
    INL V SXTL##n(V a) { WS_ r; EACH(N) r[i] = ((S)a)[i]; return (V)r; } \
    INL V UMULL##n(V a, V b) { W r; EACH(N) r[i] = (wu)((wu)((U)a)[i] * (wu)((U)b)[i]); return (V)r; } \
    INL V SMULL##n(V a, V b) { WS_ r; EACH(N) r[i] = (ws)((ws)((S)a)[i] * (ws)((S)b)[i]); return (V)r; } \
    INL V XTN##n(V a, int sh) { U r = {0}; EACH(N) r[i] = (u)(((W)a)[i] >> sh); return (V)r; }
WIDE(8, 16, v16u8, v16s8, v8u16, v8s16, u8, s8, u16, s16, 8)
WIDE(16, 32, v8u16, v8s16, v4u32, v4s32, u16, s16, u32, s32, 4)
WIDE(32, 64, v4u32, v4s32, v2u64, v2s64, u32, s32, u64, s64, 2)
INL V EXT(V a, V b, int k) { v16u8 r; EACH(16) r[i] = i + k < 16 ? ((v16u8)a)[i + k] : ((v16u8)b)[i + k - 16]; return (V)r; }
INL V EXT8(V a, V b, int k) { return (V){k ? a[0] >> 8 * k | b[0] << (64 - 8 * k) : a[0], 0}; }
INL V TBL(const V *t, int n, V ix, V old, int tbx) { v16u8 r; u8 m[64]; memcpy(m, t, (size_t)n * 16);
    EACH(16) { u8 k = ((v16u8)ix)[i]; r[i] = k < n * 16 ? m[k] : tbx ? ((v16u8)old)[i] : 0; } return (V)r; }
INL V REV64_8(V a) { return (V){__builtin_bswap64(a[0]), __builtin_bswap64(a[1])}; }
INL V REV64_16(V a) { a = REV64_8(a); return (V){rev16_64(a[0]), rev16_64(a[1])}; }
INL V REV64_32(V a) { return (V){a[0] >> 32 | a[0] << 32, a[1] >> 32 | a[1] << 32}; }
INL V REV32_8(V a) { return (V){rev32_64(a[0]), rev32_64(a[1])}; }
INL V REV32_16(V a) { v4u32 r = (v4u32)a; r = r >> 16 | r << 16; return (V)r; }
INL V REV16_8(V a) { return (V){rev16_64(a[0]), rev16_64(a[1])}; }
INL V CNT8(V a) { v16u8 r; EACH(16) r[i] = (u8)__builtin_popcount(((v16u8)a)[i]); return (V)r; }
#define FV2(n, F, D) INL V n##_S(V a, V b) { v4f r; EACH(4) { float x = ((v4f)a)[i], y = ((v4f)b)[i]; r[i] = F; } return (V)r; } \
    INL V n##_D(V a, V b) { v2d r; EACH(2) { double x = ((v2d)a)[i], y = ((v2d)b)[i]; r[i] = D; } return (V)r; }
/* fast path vectorised, NaN lanes redone */
#define FVA(n, op) INL V n##_S(V a, V b) { v4f r = (v4f)a op (v4f)b; v4s32 u = r != r; if (UNLIKELY(((V)u)[0] | ((V)u)[1])) \
        EACH(4) if (u[i]) r[i] = u2f(pnan32(((v4u32)a)[i], ((v4u32)b)[i])); return (V)r; } \
    INL V n##_D(V a, V b) { v2d r = (v2d)a op (v2d)b; v2s64 u = r != r; if (UNLIKELY(u[0] | u[1])) \
        EACH(2) if (u[i]) r[i] = u2d(pnan64(a[i], b[i])); return (V)r; }
FVA(VFADD, +) FVA(VFSUB, -) FVA(VFMUL, *) FVA(VFDIV, /)
FV2(VFMAX, FMAX(x, y), DMAX(x, y)) FV2(VFMIN, FMIN(x, y), DMIN(x, y))
FV2(VFMAXNM, FMAXNM(x, y), DMAXNM(x, y)) FV2(VFMINNM, FMINNM(x, y), DMINNM(x, y))
#define FV1(n, T, t, N, R, e) INL V n(V a) { R r; EACH(N) { t x = ((T)a)[i]; r[i] = e; } return (V)r; }
FV1(VFCVTZS_S, v4f, float, 4, v4u32, D2S32(x)) FV1(VFCVTZU_S, v4f, float, 4, v4u32, D2U32(x))
FV1(VFCVTZS_D, v2d, double, 2, v2u64, D2S64(x)) FV1(VFCVTZU_D, v2d, double, 2, v2u64, D2U64(x))
FV1(VSCVTF_S, v4s32, s32, 4, v4f, (float)x) FV1(VUCVTF_S, v4u32, u32, 4, v4f, (float)x)
FV1(VSCVTF_D, v2s64, s64, 2, v2d, (double)x) FV1(VUCVTF_D, v2u64, u64, 2, v2d, (double)x)
FV1(VFSQRT_S, v4f, float, 4, v4f, FSQRT(x)) FV1(VFSQRT_D, v2d, double, 2, v2d, DSQRT(x))
INL V FCVTL_(V a) { return (V)(v2d){CVT_SD(((v4f)a)[0]), CVT_SD(((v4f)a)[1])}; }
INL V FCVTN_(V a) { return (V)(v4f){CVT_DS(((v2d)a)[0]), CVT_DS(((v2d)a)[1]), 0, 0}; }

/* ---- crypto extension (kkh_crypto.c) */
u128 kkh_pmull64(u64 a, u64 b);
V kkh_pmull8(V a, V b);
V kkh_aese(V d, V n), kkh_aesd(V d, V n), kkh_aesmc(V n), kkh_aesimc(V n);
V kkh_sha1(V d, V n, V m, int op), kkh_sha1su0(V d, V n, V m), kkh_sha1su1(V d, V n);
V kkh_sha256h(V d, V n, V m), kkh_sha256h2(V d, V n, V m), kkh_sha256su0(V d, V n), kkh_sha256su1(V d, V n, V m);
V kkh_sha512h(V d, V n, V m), kkh_sha512h2(V d, V n, V m), kkh_sha512su0(V d, V n), kkh_sha512su1(V d, V n, V m);
INL V PMULL64(u64 a, u64 b) { u128 r = kkh_pmull64(a, b); return (V){(u64)r, (u64)(r >> 64)}; }

/* ---- control flow. Translated functions return 0 normally, 1 while unwinding. */
typedef int (*KkhFn)(Cpu *);
#define TEXT_LO KKH_TEXT_LO
extern HIDDEN const KkhFn *kkh_funcs;
extern HIDDEN u16 kkh_index[];
int kkh_call_slow(Cpu *c, u64 a);
void kkh_trap(Cpu *c, u64 off, const char *what) __attribute__((noreturn, cold));
INL int CALLR(Cpu *c, u64 a) {
    u64 o = a - G(0);
    if (__builtin_expect(o < KKH_TEXT_HI && !(o & 3), 1)) { u32 k = kkh_index[o >> 2]; if (__builtin_expect(k, 1)) return kkh_funcs[k](c); }
    return kkh_call_slow(c, a);
}
INL int CALLI(Cpu *c, u64 slot) { ((KkhHostFn)(uintptr_t)LD64(slot))(c); return (int)c->unwinding; }
/* return of _Unwind_Resume & co.: ordinary return, or resume at c->x[30] with c->sp in some caller's frame */
INL int EHRET(Cpu *c, u64 sp0, u64 lr0) { if (c->x[30] == lr0 && c->sp == sp0) return 0; c->pc = c->x[30]; c->unwinding = 1; return 1; }
u64 kkh_cntvct(void);
#define LX(n) (c->x[n])
#define LV(n) (*P(mv, &c->v[n]))
#endif
