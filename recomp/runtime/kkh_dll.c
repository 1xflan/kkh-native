/* Only for engine.dll: the few things the engine needs from a C library, so that it links without one. Zig would otherwise first compile
   the whole MinGW runtime (some 900 files) on the player's computer. The DLL imports nothing; the program hands it the clock. */
#ifdef KKH_DLL
#include <stdarg.h>
#include "kkh_cpu.h"
/* thread-local variables: what tlssup.c of the runtime does. Kept so the image still has a TLS directory, but
   LoadLibrary of this nostdlib DLL leaves _tls_index at 0, so the Cpu pointer uses TlsAlloc below instead. */
unsigned _tls_index;
__attribute__((section(".tls"), used)) char kkh_tls_first; __attribute__((section(".tls$ZZZ"), used)) char kkh_tls_last;
static void *const no_callbacks[1];
__attribute__((used)) const struct { const void *first, *last, *index, *callbacks; unsigned zero, flags; } _tls_used = {&kkh_tls_first, &kkh_tls_last, &_tls_index, no_callbacks, 0, 0};

/* The DLL imports nothing, so TlsAlloc and friends are found through the PEB. Implicit TLS cannot be used here:
   after LoadLibrary, Windows leaves this module's _tls_index at 0 and kkh_current() then reads another module's slot. */
static unsigned tls_slot = 0xFFFFFFFFu;
static unsigned (__stdcall *pTlsAlloc)(void);
static void *(__stdcall *pTlsGetValue)(unsigned);
static int (__stdcall *pTlsSetValue)(unsigned, void *);
static int same_dll(const unsigned short *s, unsigned bytes, const char *ascii) {
    unsigned n = bytes / 2, i = 0; if (!s) return 0;
    for (; i < n && ascii[i]; i++) { unsigned a = s[i], b = (unsigned char)ascii[i]; if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; if (a != b) return 0; }
    return i == n && !ascii[i];
}
static void *peb_module(const char *name) {
    unsigned char *peb, *ldr, *head, *e, *base; unsigned short *bn; unsigned bl;
    __asm__ volatile("mov %%gs:0x60, %0" : "=r"(peb));
    ldr = *(unsigned char **)(peb + 0x18); head = ldr + 0x10; e = *(unsigned char **)head;
    for (; e != head; e = *(unsigned char **)e) {
        base = *(unsigned char **)(e + 0x30); bl = *(unsigned short *)(e + 0x58); bn = *(unsigned short **)(e + 0x60);
        if (base && same_dll(bn, bl, name)) return base;
    }
    return 0;
}
static unsigned pe_rva(unsigned char *m, unsigned off) { return *(unsigned *)(m + off); }
static void *mod_export(void *mod, const char *name, int depth) {
    unsigned char *m = mod, *exp, *names, *ords, *funcs, *s; unsigned e_lfanew, magic, dd, exp_rva, exp_sz, nnames, i, j, rva, nlen;
    if (!m || depth > 4) return 0;
    e_lfanew = pe_rva(m, 0x3C); magic = *(unsigned short *)(m + e_lfanew + 24); dd = e_lfanew + 24 + (magic == 0x20B ? 112 : 96);
    exp_rva = pe_rva(m, dd); exp_sz = pe_rva(m, dd + 4); if (!exp_rva) return 0;
    exp = m + exp_rva; nnames = pe_rva(exp, 24); names = m + pe_rva(exp, 32); ords = m + pe_rva(exp, 36); funcs = m + pe_rva(exp, 28);
    for (i = 0; i < nnames; i++) {
        s = m + pe_rva(names, i * 4); for (j = 0; name[j] && s[j] == (unsigned char)name[j]; j++);
        if (name[j] || s[j]) continue;
        rva = pe_rva(funcs, *(unsigned short *)(ords + i * 2) * 4);
        if (rva >= exp_rva && rva < exp_rva + exp_sz) {     /* forwarder: MODULE.Function */
            char dll[80], fn[80]; unsigned k = 0, t; s = m + rva;
            while (s[k] && s[k] != '.' && k < 70) { dll[k] = (char)s[k]; k++; } dll[k] = 0;
            if (s[k] != '.') return 0; for (t = 0; dll[t]; t++) if (dll[t] >= 'a' && dll[t] <= 'z') dll[t] -= 32;
            if (!(dll[0] && dll[t - 1] == 'L' && t >= 4 && dll[t - 4] == '.')) { if (t + 4 < sizeof dll) { dll[t] = '.'; dll[t + 1] = 'D'; dll[t + 2] = 'L'; dll[t + 3] = 'L'; dll[t + 4] = 0; } }
            s += k + 1; for (k = 0; s[k] && k < 79; k++) fn[k] = (char)s[k]; fn[k] = 0; if (fn[0] == '#') return 0;
            return mod_export(peb_module(dll), fn, depth + 1);
        }
        return m + rva;
    }
    return 0;
}
Cpu *kkh_tls_current(void) { return pTlsGetValue && tls_slot != 0xFFFFFFFFu ? pTlsGetValue(tls_slot) : 0; }
void kkh_tls_set(Cpu *c) { if (pTlsSetValue && tls_slot != 0xFFFFFFFFu) pTlsSetValue(tls_slot, c); }
int DllMainCRTStartup(void *m, unsigned long why, void *r) {
    (void)m; (void)r;
    if (why == 1) {
        void *k32 = peb_module("kernel32.dll");
        pTlsAlloc = mod_export(k32, "TlsAlloc", 0); pTlsGetValue = mod_export(k32, "TlsGetValue", 0); pTlsSetValue = mod_export(k32, "TlsSetValue", 0);
        if (!pTlsAlloc || !pTlsGetValue || !pTlsSetValue) return 0;
        tls_slot = pTlsAlloc(); if (tls_slot == 0xFFFFFFFFu) return 0;
    }
    return 1;
}

/* the names under which the compiler looks for functions of another DLL */
void *__imp_QueryPerformanceCounter, *__imp_QueryPerformanceFrequency;
__declspec(dllexport) void kkh_clock(void *counter, void *frequency) { __imp_QueryPerformanceCounter = counter; __imp_QueryPerformanceFrequency = frequency; }

void *memcpy(void *to, const void *from, size_t n) { void *d = to; __asm__ volatile("rep movsb" : "+D"(d), "+S"(from), "+c"(n) : : "memory"); return to; }
void *memset(void *to, int c, size_t n) { void *d = to; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return to; }
/* called at the start of functions with more than a page of variables, size in rax: touches every page of the stack on the way, changes no register */
__asm__(".globl ___chkstk_ms\n___chkstk_ms:\n push %rcx\n push %rax\n cmp $0x1000, %rax\n lea 24(%rsp), %rcx\n jb 2f\n"
        "1: sub $0x1000, %rcx\n orq $0, (%rcx)\n sub $0x1000, %rax\n cmp $0x1000, %rax\n ja 1b\n"
        "2: sub %rax, %rcx\n orq $0, (%rcx)\n pop %rax\n pop %rcx\n ret\n");
__attribute__((noreturn)) void abort(void) { __builtin_trap(); }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (unsigned char)*a - (unsigned char)*b; }
/* %s, %u, %x, %08x, %#llx */
int snprintf(char *out, size_t size, const char *f, ...) {
    va_list v; va_start(v, f); size_t n = 0;
#define PUT(ch) do { char c_ = (ch); if (n + 1 < size) out[n] = c_; n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        int alt = 0, wide = 0, width = 0; f++;
        if (*f == '#') { alt = 1; f++; } if (*f == '0') f++; while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0'; while (*f == 'l') { wide++; f++; }
        if (*f == 's') { const char *s = va_arg(v, const char *); for (s = s ? s : "(null)"; *s; s++) PUT(*s); continue; }
        if (*f != 'x' && *f != 'u') { PUT(*f); if (!*f) break; continue; }
        unsigned long long x = wide > 1 ? va_arg(v, unsigned long long) : va_arg(v, unsigned); unsigned base = *f == 'x' ? 16 : 10; char d[24]; int k = 0;
        if (alt && x) { PUT('0'); PUT('x'); }
        do d[k++] = "0123456789abcdef"[x % base]; while (x /= base); while (k < width && k < 24) d[k++] = '0'; while (k) PUT(d[--k]);
    }
    va_end(v); if (size) out[n < size ? n : size - 1] = 0;
    return (int)n;
}
/* messages of the default kkh_fatal; the program always sets its own */
static void *no_file(unsigned i) { (void)i; return 0; }
void *(*__imp___acrt_iob_func)(unsigned) = no_file;
int fprintf(void *file, const char *f, ...) { (void)file; (void)f; return 0; }
int fflush(void *file) { (void)file; return 0; }
#else
typedef int kkh_dll_unused;
#endif
