// Runs the game's ARM64 code as it is, on an Apple Silicon Mac. Implements ../../recomp/runtime/kkh_cpu.h.
#if defined(__aarch64__) && defined(__APPLE__)
#include "host.h"
#include "x18_sites.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <pthread.h>
#include <unistd.h>
#include <sys/mman.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <libkern/OSCacheControl.h>

static uint8_t *g_img; static size_t g_len; static char g_err[256];
static uint32_t g_phnum; static uint64_t g_ph, g_text_end;
struct Sym { uint64_t at; const char *name; };
static std::vector<Sym> g_syms; static std::map<std::string, uint64_t> g_by_name;
static std::vector<uint64_t> g_init;
void (*kkh_fatal)(Cpu *, uint64_t, const char *);
const char *kkh_error() { return g_err; }
uint64_t kkh_base() { return (uint64_t)g_img; }

// ---- stubs: guest code calls one, the common part saves the registers in a Cpu and calls the handler
extern "C" { void kkh_stub_entry(); void kkh_call_asm(Cpu *, uint64_t, const uint64_t *, uint64_t); }
static const int MAX_STUBS = 4096;
static struct { KkhHostFn fn; const char *name; } g_stub[MAX_STUBS]; static int g_nstub;
static uint32_t *g_stubs; static std::mutex g_stub_lock; static std::map<KkhHostFn, uint64_t> g_stub_of;
extern "C" void kkh_dispatch(Cpu *c, uint64_t i) { c->nzcv = 0; c->host = nullptr; static const bool trace = getenv("KKH_TRACE"); if (trace) logf_("call %s from %llx", g_stub[i].name, (unsigned long long)(c->x[30] - kkh_base())); static const char *bt = getenv("KKH_TRACE_AT"); if (bt && !strcmp(bt, g_stub[i].name)) { logf_("call %s", bt); guest_backtrace(c); } g_stub[i].fn(c); }
uint64_t guest_fn(KkhHostFn f, const char *name) {
    std::lock_guard<std::mutex> l(g_stub_lock);
    auto it = g_stub_of.find(f); if (it != g_stub_of.end()) return it->second;
    if (!g_stubs) {             // stubs are the same for all; made once, then executable for good
        g_stubs = (uint32_t *)mmap(nullptr, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        uint32_t *w = g_stubs; uint64_t e = (uint64_t)kkh_stub_entry;
        for (int i = 0; i < MAX_STUBS; i++) { *w++ = 0x52800011 | i << 5; *w = 0x14000000 | ((uint32_t)((g_stubs + 2 * MAX_STUBS) - w) & 0x3ffffff); w++; }
        *w++ = 0x58000050; *w++ = 0xd61f0200; memcpy(w, &e, 8);         // ldr x16, +8 ; br x16
        mprotect(g_stubs, 65536, PROT_READ | PROT_EXEC); sys_icache_invalidate(g_stubs, 65536);
    }
    if (g_nstub == MAX_STUBS) { logf_("too many stubs"); abort(); }
    int i = g_nstub++; g_stub[i] = {f, name};
    return g_stub_of[f] = (uint64_t)(g_stubs + 2 * i);
}
void call_guest(Cpu *c, uint64_t addr) { kkh_call_asm(c, addr, (const uint64_t *)c->sp, 16); }

// Cpu layout: x at 0, sp 0xf8, v 0x100, nzcv 0x300, size 0x330 (checked below)
static_assert(sizeof(Cpu) == 0x330 && offsetof(Cpu, v) == 0x100 && offsetof(Cpu, tpidr) == 0x310);
__asm__(R"(
.text
.p2align 2
.globl _kkh_stub_entry
_kkh_stub_entry:
    sub sp, sp, #0x340
    stp x29, x30, [sp]
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    stp x8, x9, [sp, #0x50]
    stp x19, x20, [sp, #0xa8]
    stp x21, x22, [sp, #0xb8]
    stp x23, x24, [sp, #0xc8]
    stp x25, x26, [sp, #0xd8]
    stp x27, x28, [sp, #0xe8]
    stp x29, x30, [sp, #0xf8]
    add x16, sp, #0x340
    str x16, [sp, #0x108]
    stp q0, q1, [sp, #0x110]
    stp q2, q3, [sp, #0x130]
    stp q4, q5, [sp, #0x150]
    stp q6, q7, [sp, #0x170]
    stp q8, q9, [sp, #0x190]
    stp q10, q11, [sp, #0x1b0]
    stp q12, q13, [sp, #0x1d0]
    stp q14, q15, [sp, #0x1f0]
    mov x29, sp
    add x0, sp, #0x10
    mov w1, w17
    bl _kkh_dispatch
    ldp x0, x1, [sp, #0x10]
    ldp q0, q1, [sp, #0x110]
    ldp q2, q3, [sp, #0x130]
    ldp q8, q9, [sp, #0x190]
    ldp q10, q11, [sp, #0x1b0]
    ldp q12, q13, [sp, #0x1d0]
    ldp q14, q15, [sp, #0x1f0]
    ldp x19, x20, [sp, #0xa8]
    ldp x21, x22, [sp, #0xb8]
    ldp x23, x24, [sp, #0xc8]
    ldp x25, x26, [sp, #0xd8]
    ldp x27, x28, [sp, #0xe8]
    ldr x16, [sp, #0x108]
    ldp x29, x30, [sp, #0xf8]
    mov sp, x16
    ret

.globl _kkh_call_asm
_kkh_call_asm:
    stp x29, x30, [sp, #-0xb0]!
    mov x29, sp
    stp x19, x20, [sp, #0x10]
    stp x21, x22, [sp, #0x20]
    stp x23, x24, [sp, #0x30]
    stp x25, x26, [sp, #0x40]
    stp x27, x28, [sp, #0x50]
    stp d8, d9, [sp, #0x60]
    stp d10, d11, [sp, #0x70]
    stp d12, d13, [sp, #0x80]
    stp d14, d15, [sp, #0x90]
    str x0, [sp, #0xa0]
    mov x19, x0
    mov x16, x1
    cbz x2, 2f
    sub sp, sp, x3, lsl #3
    mov x9, #0
1:  ldr x10, [x2, x9, lsl #3]
    str x10, [sp, x9, lsl #3]
    add x9, x9, #1
    cmp x9, x3
    b.lo 1b
2:  ldp q0, q1, [x19, #0x100]
    ldp q2, q3, [x19, #0x120]
    ldp q4, q5, [x19, #0x140]
    ldp q6, q7, [x19, #0x160]
    ldp x0, x1, [x19]
    ldp x2, x3, [x19, #0x10]
    ldp x4, x5, [x19, #0x20]
    ldp x6, x7, [x19, #0x30]
    ldr x8, [x19, #0x40]
    blr x16
    ldr x19, [x29, #0xa0]
    stp x0, x1, [x19]
    stp q0, q1, [x19, #0x100]
    stp q2, q3, [x19, #0x120]
    mov sp, x29
    ldp d14, d15, [sp, #0x90]
    ldp d12, d13, [sp, #0x80]
    ldp d10, d11, [sp, #0x70]
    ldp d8, d9, [sp, #0x60]
    ldp x27, x28, [sp, #0x50]
    ldp x25, x26, [sp, #0x40]
    ldp x23, x24, [sp, #0x30]
    ldp x21, x22, [sp, #0x20]
    ldp x19, x20, [sp, #0x10]
    ldp x29, x30, [sp], #0xb0
    ret
)");

// ---- needs of the backend
void kkh_sigsetjmp(Cpu *c) {            // bionic's sigjmp_buf has 32 longs
    uint64_t *b = (uint64_t *)c->x[0]; memcpy(b, &c->x[19], 12 * 8); b[12] = c->sp;
    for (int i = 0; i < 8; i++) b[13 + i] = c->v[8 + i].d[0];
    c->x[0] = 0;
}
void kkh_siglongjmp(Cpu *c) {
    uint64_t *b = (uint64_t *)c->x[0], v = (uint32_t)c->x[1]; memcpy(&c->x[19], b, 12 * 8); c->sp = b[12];
    for (int i = 0; i < 8; i++) c->v[8 + i].d[0] = b[13 + i];
    c->x[0] = v ? v : 1;
}
struct GPhdrInfo { uint64_t addr; const char *name; uint64_t ph; uint16_t n; uint64_t adds, subs, tls, tlsd; };
void kkh_dl_iterate_phdr(Cpu *c) {
    GPhdrInfo i{(uint64_t)g_img, "libstardomkim.so", g_ph, (uint16_t)g_phnum, 1, 0, 0, 0};
    set_ret(c, (int)guest_call(c, c->x[0], &i, (uint64_t)sizeof i, c->x[1]));
}
uint64_t kkh_builtin(const char *n) {
    return !strcmp(n, "sigsetjmp") ? (uint64_t)kkh_sigsetjmp : !strcmp(n, "siglongjmp") ? (uint64_t)kkh_siglongjmp : !strcmp(n, "dl_iterate_phdr") ? (uint64_t)kkh_dl_iterate_phdr : 0;
}
static void missing(Cpu *c) { logf_("the game called a function that is not provided"); guest_backtrace(c); _exit(134); }

// ---- calls with the same meaning and register use on both systems skip the Cpu
static const struct { const char *n; void *f; } g_fast[] = {
#define Q(n) {#n, (void *)::n},
    Q(memcpy) Q(memmove) Q(memset) Q(memcmp) Q(strlen) Q(strcmp) Q(strncmp) Q(strcpy) Q(malloc) Q(calloc) Q(realloc) Q(free)
    Q(sinf) Q(cosf) Q(tanf) Q(powf) Q(fmodf) Q(strcasecmp)
#undef Q
    {"strstr", (void *)(char *(*)(char *, const char *))::strstr}, {"__memcpy_chk", (void *)memcpy}, {"__memmove_chk", (void *)memmove}, {"__strlen_chk", (void *)strlen},
};

struct Ehdr { uint8_t id[16]; uint16_t type, mach; uint32_t ver; uint64_t entry, phoff, shoff; uint32_t flags; uint16_t ehs, phes, phn, shes, shn, shs; };
struct Phdr { uint32_t type, flags; uint64_t off, va, pa, fsz, msz, al; };
struct ESym { uint32_t name; uint8_t info, other; uint16_t sh; uint64_t val, size; };
struct Rela { uint64_t off, info; int64_t add; };

uint64_t kkh_load(const void *so, size_t size, KkhResolve resolve, void *user) {
    const uint8_t *f = (const uint8_t *)so; auto *e = (const Ehdr *)f;
    if (size < sizeof *e || memcmp(e->id, "\177ELF\2\1", 6) || e->mach != 183) { snprintf(g_err, sizeof g_err, "not an arm64 ELF library"); return 0; }
    auto *ph = (const Phdr *)(f + e->phoff); uint64_t top = 0;
    for (int i = 0; i < e->phn; i++) if (ph[i].type == 1) top = std::max(top, ph[i].va + ph[i].msz);
    const uint64_t P = 16384; top = (top + P - 1) & ~(P - 1);
    // After the image: one page read in place of bionic's TLS block, then room for the x18 detours.
    uint64_t tls = top, det = top + P, det_len = (sizeof g_x18 / sizeof *g_x18 * 40 + P - 1) & ~(P - 1); g_len = det + det_len;
    g_img = (uint8_t *)mmap(nullptr, g_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (g_img == MAP_FAILED) { g_img = nullptr; snprintf(g_err, sizeof g_err, "no memory for the library"); return 0; }
    uint64_t dyn = 0, rx = 0;
    for (int i = 0; i < e->phn; i++) {
        if (ph[i].type == 1) { memcpy(g_img + ph[i].va, f + ph[i].off, ph[i].fsz); if (ph[i].flags & 1) rx = std::max(rx, ph[i].va + ph[i].msz); }
        if (ph[i].type == 2) dyn = ph[i].va;
    }
    g_ph = (uint64_t)g_img + e->phoff; g_phnum = e->phn; g_text_end = rx;
    uint64_t D[40]{}, dv; for (auto *d = (uint64_t *)(g_img + dyn); (dv = d[0]); d += 2) if (dv < 40) D[dv] = d[1];
    const char *str = (char *)g_img + D[5]; auto *sym = (ESym *)(g_img + D[6]);
    // In this library the string table follows the symbols, so their number is known without the hash table.
    size_t ns = (D[5] - D[6]) / sizeof(ESym);
    for (size_t i = 1; i < ns; i++) if (sym[i].sh) { const char *n = str + sym[i].name; g_by_name[n] = sym[i].val; if ((sym[i].info & 15) <= 2 && *n) g_syms.push_back({sym[i].val, n}); }
    std::sort(g_syms.begin(), g_syms.end(), [](auto &a, auto &b) { return a.at < b.at; });
    for (auto [tab, len] : {std::pair{D[7], D[8]}, {D[23], D[2]}})
        for (auto *r = (Rela *)(g_img + tab); r < (Rela *)(g_img + tab + len); r++) {
            uint32_t t = (uint32_t)r->info; uint64_t *at = (uint64_t *)(g_img + r->off);
            if (t == 1027) { *at = (uint64_t)g_img + r->add; continue; }
            if (t != 257 && t != 1025 && t != 1026) { snprintf(g_err, sizeof g_err, "relocation %u is not supported", t); return 0; }
            ESym &s = sym[r->info >> 32]; const char *n = str + s.name; uint64_t v = 0;
            if (s.sh) v = (uint64_t)g_img + s.val;
            else {
                for (auto &q : g_fast) if (!strcmp(q.n, n)) v = (uint64_t)q.f;
                bool data = (s.info & 15) == 1 || !strncmp(n, "SL_IID_", 7) || !strcmp(n, "__sF");
                if (!v) { v = resolve(user, n, !data); if (v && !data) v = guest_fn((KkhHostFn)v, n); }
                if (!v && (s.info >> 4) != 2) { logf_("missing import %s", n); v = guest_fn(missing, n); }
            }
            *at = v + r->add;
        }
    // The stack guard: "mrs xN, tpidr_el0" becomes "adrp xN, page", because macOS changes tpidr_el0 at will.
    uint64_t text = 0x1ef000; int nt = 0;
    for (uint64_t a = text; a < rx; a += 4) {
        uint32_t &w = *(uint32_t *)(g_img + a);
        if ((w & ~31u) == 0xd53bd040) { int64_t d = (int64_t)(tls >> 12) - (int64_t)(a >> 12); w = 0x90000000 | (w & 31) | (uint32_t)(d & 3) << 29 | (uint32_t)(d >> 2 & 0x7ffff) << 5; nt++; }
    }
    *(uint64_t *)(g_img + tls + 0x28) = 0x5bd1e995c3a50000ull;
    // x18 belongs to macOS, which clears it when a thread is interrupted. The game's OpenSSL uses it as an ordinary
    // register: every such instruction goes through a detour that keeps the value in thread-specific memory instead.
    static pthread_key_t key; pthread_key_create(&key, nullptr); uint32_t slot = (uint32_t)key * 8;
    uint32_t *o = (uint32_t *)(g_img + det);
    for (auto &x : g_x18) {
        uint32_t &w = *(uint32_t *)(g_img + x.at);
        if (w != x.old) { snprintf(g_err, sizeof g_err, "unexpected instruction at %x", x.at); return 0; }
        uint32_t t = x.t, u = x.u; uint32_t *s = o;
        *o++ = 0xa93f0000 | u << 10 | 31 << 5 | t;                      // stp t, u, [sp, #-16]
        *o++ = 0xd53bd060 | u;                                          // mrs u, tpidrro_el0
        *o++ = 0x927df000 | u << 5 | u;                                 // and u, u, #~7
        *o++ = 0xf9400000 | slot / 8 << 10 | u << 5 | t;                // ldr t, [u, slot]
        *o++ = x.now;
        *o++ = 0xf9000000 | slot / 8 << 10 | u << 5 | t;                // str t, [u, slot]
        *o++ = 0xa97f0000 | u << 10 | 31 << 5 | t;                      // ldp t, u, [sp, #-16]
        *o = 0x14000000 | ((uint32_t)(&w + 1 - o) & 0x3ffffff); o++;
        w = 0x14000000 | ((uint32_t)(s - &w) & 0x3ffffff);
    }
    if (mprotect(g_img, (rx + P - 1) & ~(P - 1), PROT_READ | PROT_EXEC) || mprotect(g_img + det, det_len, PROT_READ | PROT_EXEC)) { snprintf(g_err, sizeof g_err, "macOS refused to make the game code executable"); return 0; }
    sys_icache_invalidate(g_img, rx); sys_icache_invalidate(g_img + det, det_len);
    for (uint64_t i = 0; i < D[27] / 8; i++) { uint64_t fn = ((uint64_t *)(g_img + D[25]))[i]; if (fn && fn + 1) g_init.push_back(fn); }
    LOG("library at %p, %d stack-guard reads and %zu x18 uses adapted, %zu constructors", g_img, nt, sizeof g_x18 / sizeof *g_x18, g_init.size());
    return (uint64_t)g_img;
}
void kkh_run_init_array(Cpu *c) { for (uint64_t f : g_init) guest_call(c, f); }
uint64_t kkh_sym(const char *n) { auto i = g_by_name.find(n); return i == g_by_name.end() ? 0 : (uint64_t)g_img + i->second; }
const char *kkh_addr_name(uint64_t a, uint64_t *off) {
    uint64_t v = a - (uint64_t)g_img; if (off) *off = v;
    if (!g_img || v >= g_len) return nullptr;
    auto i = std::upper_bound(g_syms.begin(), g_syms.end(), v, [](uint64_t x, const Sym &s) { return x < s.at; });
    if (i == g_syms.begin()) return "?";
    --i; if (off) *off = v - i->at; return i->name;
}
static bool peek(uint64_t at, uint64_t *out, int n) { vm_size_t got = 0; return !(at & 7) && !vm_read_overwrite(mach_task_self(), at, (vm_size_t)n * 8, (vm_address_t)out, &got) && got == (vm_size_t)n * 8; }
void guest_backtrace(Cpu *c) {          // reads memory carefully: after a crash the registers may hold anything
    if (!c) return;
    auto line = [](uint64_t pc, const char *how) {
        uint64_t o = 0; const char *n = kkh_addr_name(pc, &o); Dl_info d;
        if (n) logf_("  %s %llx %s+0x%llx", how, (unsigned long long)(pc - (uint64_t)g_img), n, (unsigned long long)o);
        else if (dladdr((void *)pc, &d) && d.dli_sname) logf_("  %s host %s+0x%llx", how, d.dli_sname, (unsigned long long)(pc - (uint64_t)d.dli_saddr));
        else logf_("  %s host %llx", how, (unsigned long long)pc);
        return n || d.dli_sname; };
    uint64_t fp = c->x[29], q[2]; line(c->x[30], "from"); int good = 0;
    for (int i = 0; i < 40 && fp && peek(fp, q, 2) && q[1]; i++) { good += line(q[1], "from"); if (q[0] <= fp) break; fp = q[0]; }
    if (good > 2) return;
    logf_("  the chain of frames is broken; return addresses found on the stack at %llx:", (unsigned long long)c->sp);
    for (int i = 0, k = 0; i < 2048 && k < 40 && peek(c->sp + (uint64_t)i * 8, q, 1); i++) {
        uint64_t v = q[0] - (uint64_t)g_img, w; if (v >= g_text_end || v < 4 || (v & 3) || !peek((q[0] - 4) & ~7ull, &w, 1)) continue;
        uint32_t op = (uint32_t)((q[0] - 4) & 4 ? w >> 32 : w); if (op >> 26 != 0x25 && (op & 0xfffffc1f) != 0xd63f0000) continue;      // only after a bl or blr
        char h[24]; snprintf(h, sizeof h, "sp+%x", i * 8); line(q[0], h); k++;
    }
}
#endif
