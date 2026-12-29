/* The crypto extension instructions. OpenSSL only reaches them if the host's getauxval-style probe reports them,
   so clarity matters more than speed here. */
#include "kkh_layout.h"
#include "kkh_gen.h"

u128 kkh_pmull64(u64 a, u64 b) { u128 r = 0; for (int i = 0; i < 64; i++) if (b >> i & 1) r ^= (u128)a << i; return r; }
V kkh_pmull8(V a, V b) {
    v8u16 r; EACH(8) { u16 x = 0; for (int k = 0; k < 8; k++) if (((v16u8)b)[i] >> k & 1) x ^= (u16)(((v16u8)a)[i] << k); r[i] = x; } return (V)r;
}
/* ---- AES; tables are derived once */
static u8 sb[256], ib[256]; static volatile int ready;
static u8 xt(u8 a) { return (u8)(a << 1 ^ (a >> 7) * 0x1b); }
static u8 gm(u8 a, u8 b) { u8 r = 0; for (; b; b >>= 1, a = xt(a)) if (b & 1) r ^= a; return r; }
static void tables(void) {
    if (ready) return;
    for (int i = 0; i < 256; i++) {
        u8 v = 0; if (i) for (int j = 1; j < 256; j++) if (gm((u8)i, (u8)j) == 1) { v = (u8)j; break; }
        u8 s = v; for (int k = 0; k < 4; k++) { v = (u8)(v << 1 | v >> 7); s ^= v; }
        s ^= 0x63; sb[i] = s; ib[s] = (u8)i;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST); ready = 1;
}
V kkh_aese(V d, V n) { tables(); v16u8 s = (v16u8)(d ^ n), r; EACH(16) r[i] = sb[s[(i + 4 * (i & 3)) & 15]]; return (V)r; }
V kkh_aesd(V d, V n) { tables(); v16u8 s = (v16u8)(d ^ n), r; EACH(16) r[i] = ib[s[(i - 4 * (i & 3)) & 15]]; return (V)r; }
static V mix(V n, u8 a, u8 b, u8 c, u8 e) {
    v16u8 s = (v16u8)n, r; EACH(16) { int k = i & 12; r[i] = gm(s[i], a) ^ gm(s[k | ((i + 1) & 3)], b) ^ gm(s[k | ((i + 2) & 3)], c) ^ gm(s[k | ((i + 3) & 3)], e); } return (V)r;
}
V kkh_aesmc(V n) { return mix(n, 2, 3, 1, 1); }
V kkh_aesimc(V n) { return mix(n, 14, 11, 13, 9); }
/* ---- SHA-1, SHA-256, SHA-512 */
V kkh_sha1(V d, V n, V m, int op) {
    v4u32 x = (v4u32)d, w = (v4u32)m; u32 y = ((v4u32)n)[0];
    EACH(4) {
        u32 t = op == 0 ? ((x[2] ^ x[3]) & x[1]) ^ x[3] : op == 1 ? x[1] ^ x[2] ^ x[3] : (x[1] & x[2]) | ((x[1] | x[2]) & x[3]);
        y += ror32(x[0], 27) + t + w[i]; u32 z = y; y = x[3]; x = (v4u32){z, x[0], ror32(x[1], 2), x[2]};
    }
    return (V)x;
}
V kkh_sha1su0(V d, V n, V m) { return (V){d[1], n[0]} ^ d ^ m; }
V kkh_sha1su1(V d, V n) {
    v4u32 a = (v4u32)d, b = (v4u32)n; v4u32 t = a ^ (v4u32){b[1], b[2], b[3], 0};
    return (V)(v4u32){ror32(t[0], 31), ror32(t[1], 31), ror32(t[2], 31), ror32(t[3], 31) ^ ror32(t[0], 30)};
}
static void sha256rounds(v4u32 *px, v4u32 *py, v4u32 w) {
    v4u32 x = *px, y = *py;
    EACH(4) {
        u32 ch = ((y[1] ^ y[2]) & y[0]) ^ y[2], mj = (x[0] & x[1]) | ((x[0] | x[1]) & x[2]);
        u32 t = y[3] + (ror32(y[0], 6) ^ ror32(y[0], 11) ^ ror32(y[0], 25)) + ch + w[i];
        u32 e = t + x[3], a = t + (ror32(x[0], 2) ^ ror32(x[0], 13) ^ ror32(x[0], 22)) + mj;
        x = (v4u32){a, x[0], x[1], x[2]}; y = (v4u32){e, y[0], y[1], y[2]};
    }
    *px = x; *py = y;
}
V kkh_sha256h(V d, V n, V m) { v4u32 x = (v4u32)d, y = (v4u32)n; sha256rounds(&x, &y, (v4u32)m); return (V)x; }
V kkh_sha256h2(V d, V n, V m) { v4u32 x = (v4u32)n, y = (v4u32)d; sha256rounds(&x, &y, (v4u32)m); return (V)y; }
V kkh_sha256su0(V d, V n) {
    v4u32 a = (v4u32)d, b = (v4u32)n, t = {a[1], a[2], a[3], b[0]}, r; EACH(4) r[i] = a[i] + (ror32(t[i], 7) ^ ror32(t[i], 18) ^ t[i] >> 3); return (V)r;
}
V kkh_sha256su1(V d, V n, V m) {
    v4u32 a = (v4u32)d, b = (v4u32)n, c = (v4u32)m, r; u32 t0[4] = {b[1], b[2], b[3], c[0]};
    EACH(4) { u32 e = i < 2 ? c[i + 2] : r[i - 2]; r[i] = a[i] + t0[i] + (ror32(e, 17) ^ ror32(e, 19) ^ e >> 10); }
    return (V)r;
}
#define S512(x, a, b, c) (ror64(x, a) ^ ror64(x, b) ^ ror64(x, c))
V kkh_sha512h(V w, V x, V y) {
    u64 hi = w[1] + S512(y[1], 14, 18, 41) + ((y[1] & x[0]) ^ (~y[1] & x[1]));
    u64 t = hi + y[0], lo = w[0] + S512(t, 14, 18, 41) + ((t & y[1]) ^ (~t & x[0]));
    return (V){lo, hi};
}
V kkh_sha512h2(V w, V x, V y) {
    u64 hi = w[1] + S512(y[0], 28, 34, 39) + ((x[0] & y[1]) ^ (x[0] & y[0]) ^ (y[1] & y[0]));
    u64 lo = w[0] + S512(hi, 28, 34, 39) + ((hi & y[0]) ^ (hi & y[1]) ^ (y[1] & y[0]));
    return (V){lo, hi};
}
#define G0(x) (ror64(x, 1) ^ ror64(x, 8) ^ (x) >> 7)
#define G1(x) (ror64(x, 19) ^ ror64(x, 61) ^ (x) >> 6)
V kkh_sha512su0(V d, V n) { return (V){d[0] + G0(d[1]), d[1] + G0(n[0])}; }
V kkh_sha512su1(V d, V n, V m) { return (V){d[0] + G1(n[0]) + m[0], d[1] + G1(n[1]) + m[1]}; }
