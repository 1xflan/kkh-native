/* insn_test write FILE  (Apple Silicon only) run every instruction on the CPU, store a hash of the results
   insn_test check FILE  run the translated C on the same inputs, compare
   insn_test show N      print the first differing case of test N (Apple Silicon only) */
#include "kkh_layout.h"
#include "kkh_gen.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
typedef struct { void (*fn)(Cpu *); u32 w[2]; u8 hold, base; int off; u8 idx, ext, amt, excl; } Test;
#include "itab.h"
#define NT ((int)(sizeof tests / sizeof *tests))
#define ITER 96
#define MEM 0x20000000000ull
#define MEMSZ 0x80000
static u64 seed; static u64 rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed * 0x2545f4914f6cdd1dull; }
static u64 ival(void) {
    static const u64 e[] = {0, 1, 2, ~0ull, 0x7fffffff, 0x80000000, 0xffffffff, 0x100000000ull, 0x7fffffffffffffffull, 0x8000000000000000ull, 0xffffffff80000000ull, 31, 32, 63, 64, 0xff, 0x80};
    u64 r = rnd(); switch (r & 7) { case 0: case 1: return e[(r >> 8) % 17]; case 2: return rnd() & 0xff; case 3: return (u64)(s64)(s32)rnd(); case 4: return rnd() >> (r >> 8 & 63); default: return rnd(); }
}
static u32 fval(void) {
    static const u32 e[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc12345, 0x7f800001, 0xff923456, 1, 0x807fffff, 0x00800000, 0x7f7fffff, 0x4f000000, 0xcf000000, 0x4effffff, 0x4f800000, 0x5f000000, 0xdf000000, 0x5f800000, 0x3f000000, 0xbf000000, 0x3effffff};
    u64 r = rnd(); switch (r & 3) { case 0: return e[(r >> 8) % 24]; case 1: return f2u((float)(s32)rnd() / (float)(1 << (r >> 8 & 30))); case 2: return f2u((float)(s16)rnd() * 0.5f); default: return (u32)rnd(); }
}
static u64 dval(void) {
    static const u64 e[] = {0, 1ull << 63, 0x3ff0000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000000ull, 0xfff8000012345678ull, 0x7ff0000000000001ull, 0xfff4000000000001ull, 1, 0x43e0000000000000ull, 0xc3e0000000000000ull, 0x43f0000000000000ull, 0x41e0000000000000ull, 0xc1e0000000200000ull, 0x41f0000000000000ull, 0x47efffffe0000000ull, 0x36a0000000000000ull, 0x3810000000000000ull, 0x3fe0000000000000ull, 0x41dfffffffffffffull};
    u64 r = rnd(); switch (r & 3) { case 0: return e[(r >> 8) % 21]; case 1: return d2u((double)(s64)rnd() / (double)(1ull << (r >> 8 & 62))); case 2: return d2u((double)(float)u2f((u32)rnd() & 0xbfffffff)); default: return rnd(); }
}
static u8 *mem; static u64 wlo, wlen; static u8 save[16384], got[16384];
static void input(Cpu *c, const Test *t) {
    for (int i = 0; i < 31; i++) c->x[i] = ival();
    for (int i = 0; i < 32; i++) {
        u64 r = rnd();
        if (r & 1) { c->v[i].d[0] = fval() | (u64)fval() << 32; c->v[i].d[1] = fval() | (u64)fval() << 32; }
        else if (r & 2) { c->v[i].d[0] = dval(); c->v[i].d[1] = dval(); } else { c->v[i].d[0] = ival(); c->v[i].d[1] = rnd(); }
    }
    c->nzcv = (u32)(rnd() >> 60) << 28; c->sp = MEM + MEMSZ / 2; wlen = 0;
    if (t->base != 255) {
        u64 b = MEM + MEMSZ / 2 + (rnd() & 0xff0); if (t->base != 31 && !t->excl) b += rnd() & 15;
        s64 ix = 0;
        if (t->idx != 31) {
            ix = (s64)(rnd() & 0x7f);
            if (t->ext >= 6 && rnd() & 1) ix = -ix;
            c->x[t->idx] = (t->ext & 3) == 2 ? (u32)ix | rnd() << 32 : (u64)ix;
        }
        if (t->base == 31) c->sp = b; else c->x[t->base] = b;
        if (t->idx != 31 && t->base == t->idx) ix = 0;
        wlo = b + (u64)(s64)t->off + ((u64)ix << t->amt) - 128; wlen = 384;
    }
}
static u64 mix(u64 h, const void *p, size_t n) { const u8 *b = p; for (; n >= 8; n -= 8, b += 8) { h = (h ^ LD64((uintptr_t)b)) * 0x9e3779b97f4a7c15ull; h ^= h >> 29; } return h; }
static u64 result(u64 h, Cpu *c, const Test *t) {
    c->x[18] = 0; c->x[t->hold] = 0; h = mix(h, c->x, 256); h = mix(h, c->v, 512); h = (h ^ c->nzcv) * 0x100000001b3ull;
    return wlen ? mix(h, P(u8, wlo), wlen) : h;
}
#if defined(__aarch64__) && defined(__APPLE__)
#include <pthread.h>
#include <libkern/OSCacheControl.h>
static u32 *code;
static int branchy(u32 w) { return w >> 24 == 0x54 || (w & 0x7c000000) == 0x34000000; }
#define E(w) (*p++ = (w))
static void native(Cpu *c, const Test *t) {
    pthread_jit_write_protect_np(0);
    u32 *p = code, h = t->hold, s = h == 1 ? 2 : 1;                      /* h holds the Cpu, s is scratch */
    E(0xd10303ffu); for (u32 i = 0; i < 6; i++) E(0xa9000000u | i << 16 | (20 + 2 * i) << 10 | 31 << 5 | (19 + 2 * i));
    for (u32 i = 0; i < 4; i++) E(0x6d000000u | (6 + i) << 16 | (9 + 2 * i) << 10 | 31 << 5 | (8 + 2 * i));
    E(0x910003e9u); E(0xf9000000u | 102 << 10 | 0 << 5 | 9);              /* mov x9, sp ; str x9, [x0, #0x330] */
    E(0xaa0003e0u | h);
    E(0xb9400000u | 192 << 10 | h << 5 | s); E(0xd51b4200u | s);
    for (u32 i = 0; i < 32; i++) E(0x3dc00000u | (16 + i) << 10 | h << 5 | i);
    E(0xf9400000u | 31 << 10 | h << 5 | s); E(0x9100001fu | s << 5);
    for (u32 i = 0; i < 31; i++) if (i != 18 && i != h) E(0xf9400000u | i << 10 | h << 5 | i);
    E(t->w[0]); int br = branchy(t->w[0]);
    if (t->w[1]) { E(t->w[1]); br = branchy(t->w[1]); }
    if (br) E(0x910043ffu);
    for (u32 i = 0; i < 31; i++) if (i != 18 && i != h) E(0xf9000000u | i << 10 | h << 5 | i);
    for (u32 i = 0; i < 32; i++) E(0x3d800000u | (16 + i) << 10 | h << 5 | i);
    E(0x91000000u | 31 << 5 | s); E(0xf9000000u | 31 << 10 | h << 5 | s); E(0xd53b4200u | s); E(0xb9000000u | 192 << 10 | h << 5 | s);
    E(0xf9400000u | 102 << 10 | h << 5 | s); E(0x9100001fu | s << 5);
    for (u32 i = 0; i < 6; i++) E(0xa9400000u | i << 16 | (20 + 2 * i) << 10 | 31 << 5 | (19 + 2 * i));
    for (u32 i = 0; i < 4; i++) E(0x6d400000u | (6 + i) << 16 | (9 + 2 * i) << 10 | 31 << 5 | (8 + 2 * i));
    E(0x910303ffu); E(0xd65f03c0u);
    pthread_jit_write_protect_np(1); sys_icache_invalidate(code, (size_t)((u8 *)p - (u8 *)code));
}
static void run_native(Cpu *c) { static struct { Cpu c; u64 hostsp[2]; } s; s.c = *c; ((void (*)(void *))code)(&s); *c = s.c; }
#endif
int main(int n, char **a) {
#ifdef _WIN32
    mem = VirtualAlloc((void *)MEM, MEMSZ, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    mem = mmap((void *)MEM, MEMSZ, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0);
#endif
    if (mem != (u8 *)MEM) { printf("no memory at the fixed address\n"); return 2; }
    seed = 12345; for (int i = 0; i < MEMSZ / 8; i++) ((u64 *)mem)[i] = i & 1 ? rnd() : i & 2 ? dval() : fval() | (u64)fval() << 32;
    int nat = 0, show = -1; FILE *f = 0; static u64 h[1 << 20];
#if defined(__aarch64__) && defined(__APPLE__)
    code = mmap(0, 65536, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
    nat = n == 3 && !strcmp(a[1], "write"); if (n == 3 && !strcmp(a[1], "show")) show = atoi(a[2]);
#endif
    if (n != 3) return 2;
    if (!nat && show < 0) { f = fopen(a[2], "rb"); if (!f || fread(h, 8, NT, f) != (size_t)NT) { printf("bad file\n"); return 2; } fclose(f); }
    int bad = 0;
    for (int i = 0; i < NT; i++) {
        const Test *t = tests + i; if (show >= 0 && i != show) continue;
        u64 r = 0; seed = 0x9e3779b97f4a7c15ull * (u64)(i + 1);
#if defined(__aarch64__) && defined(__APPLE__)
        if (nat || show >= 0) native(0, t);
#endif
        for (int k = 0; k < ITER; k++) {
            Cpu c; memset(&c, 0, sizeof c); input(&c, t);
            if (wlen) memcpy(save, P(u8, wlo), wlen);
#if defined(__aarch64__) && defined(__APPLE__)
            if (show >= 0) {
                Cpu d = c, in = c; run_native(&d); u64 x = result(0, &d, t); if (wlen) { memcpy(got, P(u8, wlo), wlen); memcpy(P(u8, wlo), save, wlen); }
                t->fn(&c); if (result(0, &c, t) != x) {
                    printf("test %d words %08x %08x iteration %d nzcv in %x: cpu %x, translated %x\n", i, t->w[0], t->w[1], k, in.nzcv >> 28, d.nzcv >> 28, c.nzcv >> 28);
                    for (int j = 0; j < 32; j++) { if (d.x[j] != c.x[j]) printf(" x%d in %llx cpu %llx translated %llx\n", j, (long long)in.x[j], (long long)d.x[j], (long long)c.x[j]); if (memcmp(&d.v[j], &c.v[j], 16)) printf(" v%d in %016llx%016llx cpu %016llx%016llx translated %016llx%016llx\n", j, (long long)in.v[j].d[1], (long long)in.v[j].d[0], (long long)d.v[j].d[1], (long long)d.v[j].d[0], (long long)c.v[j].d[1], (long long)c.v[j].d[0]); }
                    if (wlen && memcmp(got, P(u8, wlo), wlen)) printf(" memory differs\n");
                    int R[4] = {t->w[0] >> 5 & 31, t->w[0] >> 16 & 31, t->w[1] >> 5 & 31, t->w[1] >> 16 & 31}; for (int j = 0; j < 4; j++) printf(" in r%d: x %llx v %016llx%016llx\n", R[j], (long long)in.x[R[j]], (long long)in.v[R[j]].d[1], (long long)in.v[R[j]].d[0]);
                    return 1; }
                if (wlen) memcpy(P(u8, wlo), save, wlen);
                continue;
            }
            if (nat) run_native(&c); else
#endif
            t->fn(&c);
            r = result(r, &c, t);
            if (wlen) memcpy(P(u8, wlo), save, wlen);
        }
        if (nat) h[i] = r; else if (show < 0 && h[i] != r) { if (bad++ < 200) printf("FAIL %d %08x %08x\n", i, t->w[0], t->w[1]); }
    }
    if (nat) { f = fopen(a[2], "wb"); fwrite(h, 8, NT, f); fclose(f); printf("%d tests x %d inputs recorded from the CPU\n", NT, ITER); }
    else if (show < 0) printf("%d tests x %d inputs, %d failed\n", NT, ITER, bad);
    return bad != 0;
}
