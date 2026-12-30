/* Runtime of the recompiled backend: image loading, calls between host and guest, traps, setjmp, unwinder support. */
#include "kkh_layout.h"
#include "kkh_gen.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

__attribute__((aligned(4096))) u8 kkh_image[KKH_IMAGE_SIZE];
u16 kkh_index[KKH_TEXT_HI / 4 + 1];
extern const u32 kkh_func_off[];
extern const char kkh_so_sha256[];
extern const KkhHostFn kkh_missing_stubs[];     /* table.c, by dynamic symbol number of the import */
extern const u16 kkh_missing_sym[];

static char err[256];
const char *kkh_error(void) { return err; }
uint64_t kkh_base(void) { return G(0); }

static struct { const u8 *symtab; const char *strtab; u32 nsym; u64 init, ninit; u64 phdr; u16 phnum; } E;
typedef struct { u32 name; u8 info, other; u16 shndx; u64 value, size; } Sym;

static void default_fatal(Cpu *c, u64 a, const char *what) {
    u64 off = 0; const char *n = kkh_addr_name(a, &off);
    fprintf(stderr, "kkh: %s at %#llx (lib+%#llx, %s+%#llx) lr=lib+%#llx sp=%#llx\n", what, (unsigned long long)a, (unsigned long long)(a - G(0)),
            n ? n : "?", (unsigned long long)off, (unsigned long long)(c->x[30] - G(0)), (unsigned long long)c->sp);
    fflush(stderr); abort();
}
void (*kkh_fatal)(Cpu *, uint64_t, const char *) = default_fatal;
void kkh_trap(Cpu *c, u64 off, const char *what) { kkh_fatal(c, G(off), what); abort(); }

static Sym sym_at(u32 i) { Sym s; memcpy(&s, E.symtab + i * 24, 24); return s; }
void kkh_missing(Cpu *c, u32 k) {
    char m[200]; snprintf(m, sizeof m, "call of the unimplemented import %s", E.strtab + sym_at(kkh_missing_sym[k]).name);
    kkh_fatal(c, c->x[30], m); abort();
}

int kkh_call_slow(Cpu *c, u64 a) {
    if (a - G(0) < KKH_IMAGE_SIZE) { kkh_fatal(c, a, "indirect call to an address that is not a translated function"); abort(); }
    if (a < 0x10000) { kkh_fatal(c, a, "call of a null function pointer"); abort(); }
    ((KkhHostFn)(uintptr_t)a)(c);
    return (int)c->unwinding;
}

#ifdef KKH_DLL
Cpu *kkh_tls_current(void); void kkh_tls_set(Cpu *);     /* engine.dll: Windows does not give this LoadLibrary'd DLL its own implicit TLS slot */
#define CURRENT kkh_tls_current()
#define SET_CURRENT(c) kkh_tls_set(c)
#else
static __thread Cpu *current;
#define CURRENT current
#define SET_CURRENT(c) (current = (c))
#endif
Cpu *kkh_current(void) { return CURRENT; }
void call_guest(Cpu *c, uint64_t addr) {
    if (UNLIKELY(c->unwinding)) { kkh_fatal(c, addr, "host code called the guest while an exception was passing through it"); abort(); }
    u64 lr = c->x[30]; c->x[30] = 0;            /* no unwind data at 0: the guest unwinder stops here */
    Cpu *was = CURRENT; SET_CURRENT(c);
    if (!CALLR(c, addr)) c->x[30] = lr;
    SET_CURRENT(was);
}

u64 kkh_cntvct(void) {                           /* 1 GHz counter, cntfrq reads the same rate */
#ifdef _WIN32
    LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
    u64 n = (u64)t.QuadPart, d = (u64)f.QuadPart; return n / d * 1000000000u + n % d * 1000000000u / d;
#else
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000000000u + (u64)t.tv_nsec;
#endif
}

/* ---- sha256 of the library file, so that code and data can never be mismatched */
static void sha256_hex(const u8 *p, size_t n, char *out) {
    static const u32 K[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    u32 h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    size_t tot = (n + 9 + 63) / 64;
    for (size_t b = 0; b < tot; b++) {
        u8 m[64]; u32 w[64], s[8];
        for (int i = 0; i < 64; i++) { size_t o = b * 64 + (size_t)i; m[i] = o < n ? p[o] : o == n ? 0x80 : 0; }
        if (b == tot - 1) for (int i = 0; i < 8; i++) m[56 + i] = (u8)((u64)n * 8 >> (56 - 8 * i));
        for (int i = 0; i < 16; i++) w[i] = (u32)m[4 * i] << 24 | (u32)m[4 * i + 1] << 16 | (u32)m[4 * i + 2] << 8 | m[4 * i + 3];
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + w[i - 7] + (ror32(w[i - 15], 7) ^ ror32(w[i - 15], 18) ^ w[i - 15] >> 3) + (ror32(w[i - 2], 17) ^ ror32(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(s, h, 32);
        for (int i = 0; i < 64; i++) {
            u32 t1 = s[7] + (ror32(s[4], 6) ^ ror32(s[4], 11) ^ ror32(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
            u32 t2 = (ror32(s[0], 2) ^ ror32(s[0], 13) ^ ror32(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            memmove(s + 1, s, 28); s[4] += t1; s[0] = t1 + t2;
        }
        for (int i = 0; i < 8; i++) h[i] += s[i];
    }
    for (int i = 0; i < 8; i++) snprintf(out + 8 * i, 9, "%08x", h[i]);
}

/* ---- loader */
uint64_t kkh_load(const void *so, size_t size, KkhResolve resolve, void *user) {
    const u8 *d = so; char hex[65];
    sha256_hex(d, size, hex);
    if (strcmp(hex, kkh_so_sha256)) { snprintf(err, sizeof err, "libstardomkim.so is not the one this program was translated from (%s, expected %s)", hex, kkh_so_sha256); return 0; }
    u64 phoff = LD64((uintptr_t)d + 32); u16 phn = LD16((uintptr_t)d + 56);
    u64 dyn = 0, rela = 0, relasz = 0, jmprel = 0, pltsz = 0;
    for (u16 i = 0; i < phn; i++) {
        uintptr_t p = (uintptr_t)d + phoff + i * 56u; u32 ty = LD32(p); u64 off = LD64(p + 8), va = LD64(p + 16), fs = LD64(p + 32), ms = LD64(p + 40);
        if (ty == 1) { if (va + ms > KKH_IMAGE_SIZE || off + fs > size) { snprintf(err, sizeof err, "bad segment"); return 0; } memcpy(kkh_image + va, d + off, fs); }
        if (ty == 2) dyn = va;
    }
    for (u64 p = G(dyn); LD64(p); p += 16) {
        u64 v = LD64(p + 8);
        switch (LD64(p)) {
        case 5: E.strtab = (const char *)(uintptr_t)G(v); break;
        case 6: E.symtab = (const u8 *)(uintptr_t)G(v); break;
        case 4: E.nsym = LD32(G(v) + 4); break;
        case 7: rela = v; break; case 8: relasz = v; break; case 23: jmprel = v; break; case 2: pltsz = v; break;
        case 25: E.init = v; break; case 27: E.ninit = v / 8; break;
        }
    }
    E.phdr = G(phoff); E.phnum = phn;
    for (u32 k = 0; k < KKH_NFUNCS; k++) kkh_index[kkh_func_off[k + 1] >> 2] = (u16)(k + 1);
    for (int pass = 0; pass < 2; pass++) {
        u64 r = G(pass ? jmprel : rela), e = r + (pass ? pltsz : relasz);
        for (; r < e; r += 24) {
            u64 at = G(LD64(r)), inf = LD64(r + 8), add = LD64(r + 16), v; u32 ty = (u32)inf, si = (u32)(inf >> 32);
            if (ty == 1027) { ST64(at, G(add)); continue; }
            if (ty != 257 && ty != 1025 && ty != 1026) { snprintf(err, sizeof err, "relocation type %u", ty); return 0; }
            Sym s = sym_at(si);
            if (s.shndx) v = G(s.value);
            else {
                const char *n = E.strtab + s.name; int fn = (s.info & 15) != 1;
                v = resolve ? resolve(user, n, fn) : 0;
                if (!v) v = kkh_builtin(n);
                if (!v && fn && s.info >> 4 != 2) for (u32 k = 0; kkh_missing_stubs[k]; k++) if (kkh_missing_sym[k] == si) { v = (u64)(uintptr_t)kkh_missing_stubs[k]; break; }
            }
            ST64(at, v ? v + add : 0);
        }
    }
    return G(0);
}
void kkh_run_init_array(Cpu *c) {
    for (u64 i = 0; i < E.ninit; i++) { u64 f = LD64(G(E.init) + i * 8); if (f && f != ~0ull) call_guest(c, f); }
}
uint64_t kkh_sym(const char *name) {
    for (u32 i = 1; i < E.nsym; i++) { Sym s = sym_at(i); if (s.shndx && !strcmp(E.strtab + s.name, name)) return G(s.value); }
    return 0;
}
const char *kkh_addr_name(uint64_t a, uint64_t *off) {
    u64 best = 0; const char *n = 0; a -= G(0);
    if (!E.symtab || a >= KKH_IMAGE_SIZE) return 0;
    for (u32 i = 1; i < E.nsym; i++) { Sym s = sym_at(i); if (s.shndx && s.value <= a && s.value >= best) { best = s.value; n = E.strtab + s.name; } }
    if (off) *off = a - best;
    return n;
}

/* ---- built-in imports */
/* jmp_buf (bionic: 32 longs): x19..x30, sp, d8..d15 */
void kkh_sigsetjmp(Cpu *c) {
    u64 b = c->x[0];
    for (int i = 0; i < 12; i++) ST64(b + 8u * i, c->x[19 + i]);
    ST64(b + 96, c->sp);
    for (int i = 0; i < 8; i++) ST64(b + 104 + 8u * i, c->v[8 + i].d[0]);
    c->x[0] = 0;
}
void kkh_siglongjmp(Cpu *c) {
    u64 b = c->x[0]; u32 v = (u32)c->x[1];
    for (int i = 0; i < 12; i++) c->x[19 + i] = LD64(b + 8u * i);
    c->sp = LD64(b + 96);
    for (int i = 0; i < 8; i++) { c->v[8 + i].d[0] = LD64(b + 104 + 8u * i); c->v[8 + i].d[1] = 0; }
    c->x[0] = v ? v : 1; c->pc = c->x[30]; c->unwinding = 1;
}
void kkh_dl_iterate_phdr(Cpu *c) {
    u64 cb = c->x[0], data = c->x[1], sp = c->sp;
    c->sp -= 64; u64 i = c->sp;
    ST64(i, G(0)); ST64(i + 8, (uintptr_t)"libstardomkim.so"); ST64(i + 16, E.phdr); ST64(i + 24, E.phnum);
    ST64(i + 32, 1); ST64(i + 40, 0); ST64(i + 48, 0); ST64(i + 56, 0);
    c->x[0] = i; c->x[1] = 64; c->x[2] = data;
    call_guest(c, cb);
    if (!c->unwinding) c->sp = sp;
}
uint64_t kkh_builtin(const char *n) {
    if (!strcmp(n, "sigsetjmp")) return (uintptr_t)kkh_sigsetjmp;
    if (!strcmp(n, "siglongjmp")) return (uintptr_t)kkh_siglongjmp;
    if (!strcmp(n, "dl_iterate_phdr")) return (uintptr_t)kkh_dl_iterate_phdr;
    return 0;
}
