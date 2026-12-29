// The same calls into the library through either backend (../runtime/kkh_cpu.h), printing results to compare.
//   func_test lib.so run                    named library functions, exceptions, longjmp, threads
//   func_test lib.so bench                  timings
//   func_test lib.so fuzz-write|fuzz-check LIST FILE    leaf functions on generated inputs (LIST from gen_leaves.py)
#include "../runtime/kkh_cpu.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <csetjmp>
#include <csignal>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>
#endif
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64; typedef int64_t s64;
static const size_t STK = 2 << 20;
static thread_local Cpu cpu; static thread_local u8 *stk; static thread_local u64 tls[64];
static void thread_setup() { stk = (u8 *)calloc(1, STK); tls[5] = 0x5bd1e995c3a50000ull; }
static u64 base; static std::map<std::string, u64> symc; static std::mutex symm;
static u64 S(const char *n) { std::lock_guard<std::mutex> l(symm); auto i = symc.find(n); if (i != symc.end()) return i->second; u64 a = kkh_sym(n); if (!a) { printf("no symbol %s\n", n); exit(3); } return symc[n] = a; }

template <class... A> static u64 callx(Cpu *from, u64 fn, A... a) {
    Cpu n; memset(&n, 0, sizeof n); int g = 0, f = 0; u64 st[16]; size_t ns = 0;
    auto put = [&](auto v) {
        u64 u = 0;
        if constexpr (std::is_floating_point_v<decltype(v)>) { memcpy(&u, &v, sizeof v); n.v[f++].d[0] = u; }
        else { if constexpr (std::is_pointer_v<decltype(v)>) u = (u64)(uintptr_t)v; else if constexpr (std::is_signed_v<decltype(v)>) u = (u64)(s64)v; else u = (u64)v; if (g < 8) n.x[g++] = u; else st[ns++] = u; }
    };
    (put(a), ...);
    n.sp = ((from ? from->sp : (u64)(uintptr_t)stk + STK - 4096) - 512 - ns * 8) & ~15ull; n.tpidr = (u64)(uintptr_t)tls;
    memcpy((void *)(uintptr_t)n.sp, st, ns * 8);
    call_guest(&n, fn); if (!from) cpu = n;
    return n.x[0];
}
template <class... A> static u64 call(const char *n, A... a) { return callx(nullptr, S(n), a...); }

// ---- a small libc
struct Va { u64 stack, gr, vr; int32_t go, vo; };
struct Rd { Va v;
    u64 i() { u64 r; if (v.go < 0) { r = *(u64 *)(uintptr_t)(v.gr + (s64)v.go); v.go += 8; } else { r = *(u64 *)(uintptr_t)v.stack; v.stack += 8; } return r; }
    double d() { double r; if (v.vo < 0) { memcpy(&r, (void *)(uintptr_t)(v.vr + (s64)v.vo), 8); v.vo += 16; } else { memcpy(&r, (void *)(uintptr_t)v.stack, 8); v.stack += 8; } return r; } };
static std::string fmt(const char *f, Rd &r) {
    std::string o; char b[512];
    while (*f) {
        if (*f != '%') { o += *f++; continue; }
        std::string s = "%"; f++; int l = 0;
        while (*f && strchr("-+ #0123456789.*", *f)) { if (*f == '*') s += std::to_string((int)r.i()); else s += *f; f++; }
        while (*f && strchr("hlzjtq", *f)) { if (*f != 'h' && *f != 'q') l = 1; f++; }
        char c = *f++;
        if (c == '%') o += '%';
        else if (strchr("diuxXoc", c)) {
            u64 v = r.i(); if (c == 'c') { s += c; snprintf(b, sizeof b, s.c_str(), (int)v); }
            else { s += "ll"; s += c; if (!l) v = c == 'd' || c == 'i' ? (u64)(s64)(int)v : (u32)v; snprintf(b, sizeof b, s.c_str(), (long long)v); }
            o += b; }
        else if (strchr("eEfFgGaA", c)) { s += c; snprintf(b, sizeof b, s.c_str(), r.d()); o += b; }
        else if (c == 's') { const char *p = (const char *)(uintptr_t)r.i(); s += c; std::vector<char> t(strlen(p) + 600); snprintf(t.data(), t.size(), s.c_str(), p); o += t.data(); }
        else if (c == 'p') { r.i(); o += "ptr"; } else { printf("format %c\n", c); exit(3); }
    }
    return o;
}
static u64 put(char *d, u64 n, const std::string &s) { if (n) { size_t k = s.size() < n - 1 ? s.size() : n - 1; memcpy(d, s.data(), k); d[k] = 0; } return s.size(); }
static Rd here(Cpu *c, int g) { return {{c->sp, (u64)(uintptr_t)&c->x[8], (u64)(uintptr_t)&c->v[8], -8 * (8 - g), -128}}; }
#define X(k) (c->x[k])
#define PT(k) ((char *)(uintptr_t)c->x[k])
#define H(n, ...) {#n, [](Cpu *c) { __VA_ARGS__; }}
#define SGN(e) int r = e; X(0) = (u64)(s64)((r > 0) - (r < 0))
static void rf(Cpu *c, float f) { c->v[0].d[0] = c->v[0].d[1] = 0; memcpy(&c->v[0], &f, 4); }
static void rd(Cpu *c, double f) { c->v[0].d[1] = 0; memcpy(&c->v[0], &f, 8); }
static float flt(Cpu *c, int k) { float d; memcpy(&d, &c->v[k], 4); return d; }
static thread_local u64 tsd[256]; static std::atomic<int> nkeys{1}; static thread_local int gerr; static thread_local u64 u8loc;
static u64 rs = 88172645463325252ull; static std::recursive_mutex big;
static u64 jbuf; static int jumped;                 // longjmp test: see sigaction
static const struct { const char *n; KkhHostFn f; } imp[] = {
    H(malloc, X(0) = (u64)(uintptr_t)malloc(X(0))), H(calloc, X(0) = (u64)(uintptr_t)calloc(X(0), X(1))), H(realloc, X(0) = (u64)(uintptr_t)realloc(PT(0), X(1))), H(free, free(PT(0))),
    H(memcpy, memcpy(PT(0), PT(1), X(2))), H(memmove, memmove(PT(0), PT(1), X(2))), H(memset, memset(PT(0), (int)X(1), X(2))), H(memcmp, SGN(memcmp(PT(0), PT(1), X(2)))),
    H(memchr, X(0) = (u64)(uintptr_t)memchr(PT(0), (int)X(1), X(2))), H(strlen, X(0) = strlen(PT(0))), H(strcmp, SGN(strcmp(PT(0), PT(1)))), H(strncmp, SGN(strncmp(PT(0), PT(1), X(2)))), H(strcoll, SGN(strcmp(PT(0), PT(1)))),
    H(strchr, X(0) = (u64)(uintptr_t)strchr(PT(0), (int)X(1))), H(strrchr, X(0) = (u64)(uintptr_t)strrchr(PT(0), (int)X(1))), H(strstr, X(0) = (u64)(uintptr_t)strstr(PT(0), PT(1))),
    H(strcpy, strcpy(PT(0), PT(1))), H(strcat, strcat(PT(0), PT(1))), H(strdup, X(0) = (u64)(uintptr_t)strdup(PT(0))), H(strncpy, strncpy(PT(0), PT(1), X(2))),
    H(__memcpy_chk, memcpy(PT(0), PT(1), X(2))), H(__memmove_chk, memmove(PT(0), PT(1), X(2))), H(__strlen_chk, X(0) = strlen(PT(0))), H(__strcpy_chk, strcpy(PT(0), PT(1))), H(__strcat_chk, strcat(PT(0), PT(1))),
    H(pthread_mutex_lock, big.lock(); X(0) = 0), H(pthread_mutex_unlock, big.unlock(); X(0) = 0), H(pthread_mutex_init, X(0) = 0), H(pthread_mutex_destroy, X(0) = 0),
    H(pthread_mutexattr_init, X(0) = 0), H(pthread_mutexattr_settype, X(0) = 0), H(pthread_mutexattr_destroy, X(0) = 0),
    H(pthread_rwlock_init, X(0) = 0), H(pthread_rwlock_wrlock, big.lock(); X(0) = 0), H(pthread_rwlock_rdlock, big.lock(); X(0) = 0), H(pthread_rwlock_unlock, big.unlock(); X(0) = 0), H(pthread_rwlock_destroy, X(0) = 0),
    H(pthread_cond_init, X(0) = 0), H(pthread_cond_broadcast, X(0) = 0), H(pthread_cond_signal, X(0) = 0), H(pthread_self, X(0) = (u64)(uintptr_t)tls), H(pthread_equal, X(0) = X(0) == X(1)), H(pthread_atfork, X(0) = 0),
    H(pthread_key_create, *(u32 *)PT(0) = (u32)nkeys++; X(0) = 0), H(pthread_getspecific, X(0) = tsd[(u32)X(0)]), H(pthread_setspecific, tsd[(u32)X(0)] = X(1); X(0) = 0),
    H(pthread_once, std::lock_guard<std::recursive_mutex> l(big); u32 *o = (u32 *)PT(0); if (!*o) { callx(c, X(1)); *o = 2; } X(0) = 0),
    H(getenv, X(0) = 0), H(__cxa_atexit, X(0) = 0), H(__errno, X(0) = (u64)(uintptr_t)&gerr), H(getpid, X(0) = 7), H(getuid, X(0) = 1), H(geteuid, X(0) = 1), H(getgid, X(0) = 1), H(getegid, X(0) = 1),
    H(getentropy, for (u64 i = 0; i < X(1); i++) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; PT(0)[i] = (char)rs; } X(0) = 0),
    H(syscall, X(0) = ~0ull; gerr = 38), H(time, X(0) = 1700000000), H(gettimeofday, ((u64 *)PT(0))[0] = 1700000000; ((u64 *)PT(0))[1] = 0; X(0) = 0), H(clock_gettime, ((u64 *)PT(1))[0] = 1700000000; ((u64 *)PT(1))[1] = 0; X(0) = 0),
    // OPENSSL_cpuid_setup probes instructions between sigsetjmp and sigaction. Once, sigaction jumps back as a SIGILL would.
    H(sigsetjmp, jbuf = X(0); ((KkhHostFn)(uintptr_t)kkh_builtin("sigsetjmp"))(c)),
    H(sigaction, if (jbuf && !jumped) { jumped = 1; X(0) = jbuf; X(1) = 1; ((KkhHostFn)(uintptr_t)kkh_builtin("siglongjmp"))(c); } else X(0) = 0),
    H(sigprocmask, X(0) = 0), H(sigfillset, X(0) = 0), H(sigdelset, X(0) = 0), H(sched_yield, X(0) = 0), H(mlock, X(0) = 0), H(madvise, X(0) = 0),
    H(strerror_r, X(0) = put(PT(1), X(2), "error " + std::to_string((int)X(0))) * 0), H(strerror, X(0) = (u64)(uintptr_t)"error"), H(isalnum, X(0) = isalnum((int)X(0)) != 0),
    H(posix_memalign, void *m = malloc(X(2)); memset(m, 0, X(2)); *(u64 *)PT(0) = (u64)(uintptr_t)m; X(0) = 0),
    H(newlocale, X(0) = 1), H(uselocale, u64 o = u8loc; u8loc = X(0); X(0) = o), H(freelocale, ), H(__ctype_get_mb_cur_max, X(0) = 1),
    H(vsnprintf, Rd r; memcpy(&r, PT(3), 32); X(0) = put(PT(0), X(1), fmt(PT(2), r))), H(__vsnprintf_chk, Rd r; memcpy(&r, PT(5), 32); X(0) = put(PT(0), X(1), fmt(PT(4), r))),
    H(__vsprintf_chk, Rd r; memcpy(&r, PT(4), 32); X(0) = put(PT(0), 1 << 20, fmt(PT(3), r))), H(vasprintf, Rd r; memcpy(&r, PT(2), 32); std::string s = fmt(PT(1), r); *(u64 *)PT(0) = (u64)(uintptr_t)strdup(s.c_str()); X(0) = s.size()),
    H(snprintf, Rd r = here(c, 3); X(0) = put(PT(0), X(1), fmt(PT(2), r))), H(sprintf, Rd r = here(c, 2); X(0) = put(PT(0), 1 << 20, fmt(PT(1), r))),
    H(strtod, rd(c, strtod(PT(0), (char **)PT(1)))), H(atof, rd(c, atof(PT(0)))), H(strtof, rf(c, strtof(PT(0), (char **)PT(1)))),
    H(strtol, X(0) = (u64)strtoll(PT(0), (char **)PT(1), (int)X(2))), H(strtoll, X(0) = (u64)strtoll(PT(0), (char **)PT(1), (int)X(2))), H(strtoul, X(0) = strtoull(PT(0), (char **)PT(1), (int)X(2))), H(strtoull, X(0) = strtoull(PT(0), (char **)PT(1), (int)X(2))), H(atoi, X(0) = (u64)(s64)atoi(PT(0))),
    H(isspace, X(0) = X(0) == 32 || X(0) - 9 < 5), H(isxdigit, X(0) = (u32)X(0) < 128 && isxdigit((int)X(0)) != 0), H(tolower, X(0) = (u64)tolower((int)X(0))), H(toupper, X(0) = (u64)toupper((int)X(0))), H(isupper, X(0) = X(0) - 'A' < 26), H(islower, X(0) = X(0) - 'a' < 26),
    H(sinf, rf(c, (float)sin((double)flt(c, 0)))), H(cosf, rf(c, (float)cos((double)flt(c, 0)))), H(rand, X(0) = 4), H(srand, ), H(sysconf, X(0) = 4096), H(fwrite, X(0) = X(2)), H(fflush, X(0) = 0), H(__android_log_print, X(0) = 0),
    H(qsort, u8 *b = (u8 *)PT(0); u64 n = X(1); u64 z = X(2); u64 f = X(3); std::vector<u8> t(z);           /* insertion sort: the same order of calls everywhere */
        for (u64 i = 1; i < n; i++) for (u64 j = i; j && (int)callx(c, f, b + (j - 1) * z, b + j * z) > 0; j--) { memcpy(t.data(), b + j * z, z); memcpy(b + j * z, b + (j - 1) * z, z); memcpy(b + (j - 1) * z, t.data(), z); }),
    H(__android_log_vprint, X(0) = 0), H(android_set_abort_message, printf("abort message: %s\n", PT(0))), H(abort, printf("guest abort\n"); exit(4)), H(__stack_chk_fail, printf("stack smashed\n"); exit(4)),
};
static u8 zero[4096];
static u64 resolve(void *, const char *n, int fn) {
    for (auto &i : imp) if (!strcmp(i.n, n)) return (u64)(uintptr_t)i.f;
    if (u64 b = kkh_builtin(n)) return b;
    return fn && strcmp(n, "__sF") ? 0 : (u64)(uintptr_t)zero;
}

// ---- named functions
static u64 fnv(const void *p, size_t n) { u64 h = 0xcbf29ce484222325ull; for (size_t i = 0; i < n; i++) h = (h ^ ((const u8 *)p)[i]) * 0x100000001b3ull; return h; }
static void out(const char *n, const void *p, size_t l) { printf("%-24s ", n); for (size_t i = 0; i < l && i < 32; i++) printf("%02x", ((const u8 *)p)[i]); printf(" %016llx\n", (unsigned long long)fnv(p, l)); }
static std::vector<u8> blob(size_t n, int kind) {
    std::vector<u8> v(n); u64 s = 1234567; static const char *w[] = {"kim ", "fashion ", "energy ", "dressed to ", "party", ", ", "<tag id=3/>", "\n"};
    for (size_t i = 0; i < n;) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; if (!kind) v[i++] = (u8)(s >> 20); else for (const char *p = w[s >> 30 & 7]; *p && i < n; p++) v[i++] = (u8)*p; }
    return v;
}
static std::string bn(u64 b) { return (const char *)(uintptr_t)call("BN_bn2hex", b); }
static std::string bigjson() { std::string j = "{\"name\":\"Kim \\u00e9 \\\"K\\\"\",\"n\":[1,2.5,-3e2,true,false,null],\"o\":{\"a\":{\"b\":[[],{}]}},\"list\":["; for (int i = 0; i < 300; i++) j += std::to_string(i * 7919 % 1000) + ".25,"; return j + "0]}"; }
static void run(const std::vector<u8> &so) {
    auto d = blob(300000, 0), t = blob(200000, 1);
    printf("longjmp taken %d, armcap %x\n", jumped, *(u32 *)(uintptr_t)S("OPENSSL_armcap_P"));
    for (int pass = 0; pass < 2; pass++) {                       // second pass: the generic code without crypto instructions
        static const struct { const char *i, *u, *f; int n; } h[] = {{"SHA1_Init", "SHA1_Update", "SHA1_Final", 20}, {"SHA256_Init", "SHA256_Update", "SHA256_Final", 32}, {"SHA512_Init", "SHA512_Update", "SHA512_Final", 64}, {"MD5_Init", "MD5_Update", "MD5_Final", 16}, {"RIPEMD160_Init", "RIPEMD160_Update", "RIPEMD160_Final", 20}};
        for (auto &x : h) { alignas(16) u8 ctx[512] = {}, md[64]; call(x.i, ctx); call(x.u, ctx, d.data(), d.size() - 3); call(x.u, ctx, d.data(), (u64)77); call(x.f, md, ctx); out(x.u, md, (size_t)x.n); }
        for (const char *e : {"EVP_sha3_256", "EVP_sha3_512", "EVP_sha384", "EVP_sha512_256"}) { u8 md[64] = {}; u32 n = 0; call("HMAC", call(e), "secret key", 10, d.data(), (u64)5000, md, &n); out(e, md, n); }
        std::vector<u8> o(8192); int n = 0, m = 0;
        for (const char *cn : {"EVP_aes_128_gcm", "EVP_aes_256_ctr", "EVP_chacha20_poly1305", "EVP_aes_128_cbc", "EVP_des_ede3_cbc"}) {
            u64 c = call("EVP_CIPHER_CTX_new"); call("EVP_EncryptInit_ex", c, call(cn), 0, d.data(), d.data() + 64); call("EVP_EncryptUpdate", c, o.data(), &n, d.data(), 7001); call("EVP_EncryptFinal_ex", c, o.data() + n, &m);
            u8 tag[16] = {}; call("EVP_CIPHER_CTX_ctrl", c, 0x10, 16, tag); out(cn, o.data(), (size_t)(n + m)); out("  tag", tag, 16); call("EVP_CIPHER_CTX_free", c); }
        *(u32 *)(uintptr_t)S("OPENSSL_armcap_P") = 1;
    }
    {   alignas(16) u8 k[256] = {}, b[16] = {1, 2, 3}, iv[16] = {9}; std::vector<u8> o(4096);
        for (int bits : {128, 192, 256}) { call("AES_set_encrypt_key", d.data(), bits, k); for (int i = 0; i < 200; i++) call("AES_encrypt", b, b, k); out("AES_encrypt", b, 16); call("AES_set_decrypt_key", d.data(), bits, k); for (int i = 0; i < 200; i++) call("AES_decrypt", b, b, k); out("AES_decrypt", b, 16); }
        call("AES_set_encrypt_key", d.data(), 256, k); call("AES_cbc_encrypt", d.data(), o.data(), (u64)4096, k, iv, 1); out("AES_cbc_encrypt", o.data(), 4096); }
    {   u8 o[64], p[32], q[32]; call("X25519_public_from_private", p, d.data()); out("X25519 public", p, 32); call("X25519", o, d.data() + 50, p); out("X25519 shared", o, 32);
        call("ED25519_public_from_private", q, d.data()); call("ED25519_sign", o, d.data(), (u64)500, q, d.data()); out("ED25519_sign", o, 64);
        printf("ED25519_verify good %d", (int)call("ED25519_verify", d.data(), (u64)500, o, q)); o[5] ^= 1; printf(" bad %d\n", (int)call("ED25519_verify", d.data(), (u64)500, o, q)); }
    {   u64 cx = call("BN_CTX_new"), a = 0, e = 0, m = 0, r = call("BN_new"); std::string h = "F1"; for (int i = 0; i < 127; i++) { char b[3]; snprintf(b, 3, "%02X", d[(size_t)i] | (i == 126)); h += b; }
        call("BN_hex2bn", &a, "123456789ABCDEF00112233445566778899AABBCCDDEEFF"); call("BN_hex2bn", &e, h.substr(8, 128).c_str()); call("BN_hex2bn", &m, h.c_str()); call("BN_mod_exp", r, a, e, m, cx); printf("BN_mod_exp %s\n", bn(r).c_str());
        call("BN_mul", a, m, m, cx); call("BN_div", r, 0, a, e, cx); printf("BN_mul/BN_div %s\n", bn(r).c_str());
        for (int nid : {415, 714, 715, 716}) { u64 g = call("EC_GROUP_new_by_curve_name", nid), P = call("EC_POINT_new", g), k = 0; call("BN_hex2bn", &k, "7234567890ABCDEF1234567890ABCDEF1234567890ABCDEF1234567890ABCDE"); int ok = (int)call("EC_POINT_mul", g, P, k, 0, 0, cx); printf("EC %d %d %s\n", nid, ok, (const char *)(uintptr_t)call("EC_POINT_point2hex", g, P, 4, cx)); } }
    {   std::vector<u8> z(300000), b(200000); u8 props[5]; u64 zl = z.size(), pl = 5, bl = b.size(), sl;
        int r = (int)call("LzmaCompress", z.data(), &zl, t.data(), t.size(), props, &pl, 5, 1 << 16, 3, 0, 2, 32, 1); printf("LzmaCompress %d %llu ", r, (unsigned long long)zl); out("", z.data(), zl);
        sl = zl; r = (int)call("LzmaUncompress", b.data(), &bl, z.data(), &sl, props, pl); printf("LzmaUncompress %d %llu same %d\n", r, (unsigned long long)bl, b == t); }
    {   // demangle the names the library exports: a large C++ workload with many strings and allocations
        u64 h = 0; int n = 0; std::string last; const char *p = (const char *)so.data(), *e = p + so.size();
        for (const char *q = p; q < e - 3 && n < 12000; q++) if (q[0] == 0 && q[1] == '_' && q[2] == 'Z') { int st = 9; u64 s = call("__cxa_demangle", q + 1, 0, 0, &st); if (s) { last = (const char *)(uintptr_t)s; h = h * 31 + fnv(last.data(), last.size()); call("free_", s); } else h = h * 31 + (u64)(s64)st; n++; }
        printf("__cxa_demangle %d names %016llx last %s\n", n, (unsigned long long)h, last.c_str()); }
    {   // libjson throws and catches inside the library
        std::string j = bigjson();
        for (std::string s : {j, std::string("{\"a\":[1,2"), std::string("{\"a\":}"), std::string("nonsense"), std::string("[1,2,3]")}) printf("json_is_valid %d\n", (int)(u8)call("json_is_valid", s.c_str()));
        for (std::string s : {j, std::string("{\"a\":[1,2"), std::string("[}"), std::string("[1,{\"b\":[true,null,\"x\\ty\"]}]")}) { u64 r = call("json_parse", s.c_str()); printf("json_parse %d", r != 0); if (r) { std::string x = (const char *)(uintptr_t)call("json_write_formatted", r); printf(" %zu %016llx size %d", x.size(), (unsigned long long)fnv(x.data(), x.size()), (int)call("json_size", r)); if (x.size() < 200) printf(" %s", x.c_str()); call("json_delete", r); } puts(""); } }
    {   char b[256]; call("_Z12BlStrToUpperPcPKcj", b, "Dressed To Impress 123 xyz", 200); printf("BlStrToUpper %s\n", b); call("_Z12BlStrToLowerPcPKcj", b, "Dressed To Impress 123 XYZ", 200); printf("BlStrToLower %s\n", b);
        call("_Z13BlRandom_Seedj", 42); printf("BlRandom"); for (int i = 0; i < 12; i++) printf(" %d", (int)call("_Z16BlRandom_NextIntii", -50, 1000)); for (int i = 0; i < 6; i++) { call("_Z18BlRandom_NextFloatff", -1.5f, 2.5f); printf(" %a", (double)flt(&cpu, 0)); } puts("");
        printf("strhash %08x\n", (u32)call("OPENSSL_LH_strhash", "commonName"));
        for (const char *n : {"15", "-7000", "2147483647"}) { alignas(8) u8 s[24] = {}; s[0] = (u8)(strlen(n) << 1); strcpy((char *)s + 1, n); printf("std::stoi %d\n", (int)call("_ZNSt6__ndk14stoiERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEEPmi", s, 0, 10)); } }
    {   // eight threads on one reference counter, each also hashing and throwing
        static u64 vt[8]; for (auto &v : vt) v = S("Poly1305_ctx_size");      // harmless target for on_zero_shared
        struct { u64 *vt; std::atomic<s64> own, weak; } o = {vt, {0}, {0}}; std::atomic<int> bad{0}, locked{0}; std::string j = bigjson(); std::vector<std::thread> th;
        u8 want[32]; alignas(16) u8 c0[256]; call("SHA256_Init", c0); call("SHA256_Update", c0, d.data(), (u64)20000); call("SHA256_Final", want, c0);
        static std::mutex jm;            // libjson itself is not thread safe: the original code crashes too, see jsonstress
        for (int k = 0; k < 8; k++) th.emplace_back([&, k] {
            thread_setup(); u64 add = S("_ZNSt6__ndk114__shared_count12__add_sharedEv"), lock = S("_ZNSt6__ndk119__shared_weak_count4lockEv"), rel = S("_ZNSt6__ndk114__shared_count16__release_sharedEv");
            for (int i = 0; i < 100000; i++) { callx(nullptr, add, &o); if (callx(nullptr, lock, &o)) { locked++; callx(nullptr, rel, &o); } callx(nullptr, rel, &o); if (i % 3 == 0) callx(nullptr, add, &o); }
            for (int i = 0; i < 30; i++) { alignas(16) u8 cx[256]; u8 md[32]; call("SHA256_Init", cx); call("SHA256_Update", cx, d.data(), (u64)20000); call("SHA256_Final", md, cx); bad += memcmp(md, want, 32) != 0;
                std::lock_guard<std::mutex> l(jm); u64 r = call("json_parse", k & 1 ? "{\"a\":[1,2" : j.c_str()); bad += (r != 0) != !(k & 1); if (r) call("json_delete", r); } });
        for (auto &x : th) x.join();
        printf("threads: count %lld (expected %d) locks %d wrong %d\n", (long long)o.own, 8 * 33334, (int)locked, (int)bad); }
}
// jsonstress THREADS KIND: only libjson. KIND: 0 valid documents, 1 truncated ones, 2 both in turn
static void jsonstress(int threads, int kind) {
    std::string j = bigjson(); std::atomic<int> bad{0}; std::vector<std::thread> th;
    for (int k = 0; k < threads; k++) th.emplace_back([&, k] { thread_setup(); for (int i = 0; i < 400; i++) { int inv = kind == 2 ? i & 1 : kind; u64 r = call("json_parse", inv ? "{\"a\":[1,2" : j.c_str()); bad += (r != 0) != !inv; if (r) call("json_delete", r); } });
    for (auto &x : th) x.join();
    printf("jsonstress wrong %d\n", (int)bad);
}
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
template <class F> static void timeit(const char *n, double unit, const char *u, F f) { f(); double t = now(); int k = 0; do { f(); k++; } while (now() - t < 0.7); printf("%-26s %10.2f %s\n", n, unit * k / (now() - t), u); }
static void bench(const std::vector<u8> &so) {
    auto d = blob(1 << 20, 0), t = blob(1 << 19, 1); alignas(16) static u8 ctx[1024], md[64]; *(u32 *)(uintptr_t)S("OPENSSL_armcap_P") = 1;
    for (std::string s : {"SHA1", "SHA256", "SHA512", "MD5"}) timeit(s.c_str(), 1, "MB/s", [&] { call((s + "_Init").c_str(), ctx); call((s + "_Update").c_str(), ctx, d.data(), d.size()); call((s + "_Final").c_str(), md, ctx); });
    std::vector<u8> z(1 << 20), b(1 << 19); u8 props[5]; u64 zl = z.size(), pl = 5;
    timeit("LZMA compress", 0.5, "MB/s", [&] { zl = z.size(); pl = 5; call("LzmaCompress", z.data(), &zl, t.data(), t.size(), props, &pl, 5, 1 << 16, 3, 0, 2, 32, 1); });
    timeit("LZMA uncompress", 0.5, "MB/s", [&] { u64 bl = b.size(), sl = zl; call("LzmaUncompress", b.data(), &bl, z.data(), &sl, props, pl); });
    std::vector<const char *> names; const char *p = (const char *)so.data(); for (size_t i = 0; i + 3 < so.size() && names.size() < 4000; i++) if (!p[i] && p[i + 1] == '_' && p[i + 2] == 'Z') names.push_back(p + i + 1);
    timeit("demangle", (double)names.size() / 1000, "k names/s", [&] { for (auto n : names) { int st; call("free_", call("__cxa_demangle", n, 0, 0, &st)); } });
    std::string j = "{\"list\":["; for (int i = 0; i < 2000; i++) j += "{\"id\":" + std::to_string(i) + ",\"v\":[1.5,true,\"abc\"]},"; j += "0]}";
    timeit("libjson parse+write", (double)j.size() / 1e6, "MB/s", [&] { u64 r = call("json_parse", j.c_str()); call("json_free", call("json_write", r)); call("json_delete", r); });
    timeit("exception thrown+caught", 1, "per s", [&] { call("json_parse", "{\"a\":[1,2"); });
    timeit("X25519", 1, "ops/s", [&] { call("X25519_public_from_private", md, d.data()); });
    timeit("call from host", 0.1, "M/s", [&] { u64 f = S("Poly1305_ctx_size"); for (int i = 0; i < 100000; i++) callx(nullptr, f); });
}

// ---- leaf functions on generated inputs
#ifndef _WIN32
static sigjmp_buf jb; static void onsig(int s) { siglongjmp(jb, s); }
#endif
static u64 fs; static u64 fr() { fs ^= fs << 13; fs ^= fs >> 7; fs ^= fs << 17; return fs * 0x2545f4914f6cdd1dull; }
static const u64 FM = 0x20000000000ull, PG = 16384; static const int NP = 4; static u64 region(int k) { return FM + (u64)(4 * k + 4) * PG; }
static u32 f32r() { float f = (float)(int)(fr() % 4000) / (float)(1 + fr() % 64) - 20.f; u32 u; memcpy(&u, &f, 4); return u; }
static u64 word() { u64 r = fr(); switch (r % 10) { case 0: case 1: case 2: return region((int)(r >> 8 & 3)) + (r >> 16 & 0x1ff8); case 3: case 4: case 5: { u64 a = f32r(); return a | (u64)f32r() << 32; } case 6: case 7: case 8: return (r >> 8 & 63) | (r >> 20 & 63) << 32; default: return fr(); } }
static int fuzz(bool write, const char *list, const char *file) {
    std::vector<u32> L; if (FILE *f = fopen(list, "r")) { unsigned a; while (fscanf(f, "%x", &a) == 1) L.push_back(a); fclose(f); } else return 2;
    u64 slo = (u64)(uintptr_t)stk, shi = slo + STK;
#ifdef _WIN32
    for (int k = 0; k < NP; k++) if (!VirtualAlloc((void *)region(k), PG, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) { printf("no fixed memory\n"); return 2; }
#else
    for (int k = 0; k < NP; k++) if (mmap((void *)region(k), PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED) { printf("no fixed memory\n"); return 2; }
#ifdef DIRECT
    shi = (u64)(uintptr_t)pthread_get_stackaddr_np(pthread_self()); slo = shi - (8 << 20);
#endif
    static u8 alt[1 << 16]; stack_t ss = {}; ss.ss_sp = alt; ss.ss_size = sizeof alt; sigaltstack(&ss, 0);
    struct sigaction sa = {}; sa.sa_handler = onsig; sa.sa_flags = SA_ONSTACK | SA_NODEFER; for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE, SIGALRM, SIGABRT}) sigaction(s, &sa, 0);
    // the library's writable data stays as loaded: a function that writes to it faults and is left out
    if (write && mprotect((void *)(base + 0xaa4000), 0x13a4000, PROT_READ)) { perror("mprotect"); return 2; }
#endif
    static const int IT = 24; std::vector<u64> h(L.size() * IT); long ran = 0, bad = 0, fault = 0, fns = 0;
    if (!write) { FILE *f = fopen(file, "rb"); if (!f || fread(h.data(), 8, h.size(), f) != h.size()) { printf("bad file\n"); return 2; } fclose(f); }
    static std::vector<u64> tmpl[8]; fs = 99; for (auto &t : tmpl) { t.resize(NP * PG / 8); for (auto &x : t) x = word(); }
    static volatile size_t i; static volatile int k, late, badhere, any;
    for (i = 0; i < L.size(); i++) {
        any = late = badhere = 0;
        for (k = 0; k < IT; k++) {
            size_t at = i * IT + (size_t)k; if (!write && !h[at]) continue;
            fs = 0x9e3779b97f4a7c15ull * (at + 1); auto &t = tmpl[k & 7];
            for (int p = 0; p < NP; p++) memcpy((void *)region(p), t.data() + (size_t)p * PG / 8, PG);
            static Cpu c; memset(&c, 0, sizeof c); c.sp = (u64)(uintptr_t)stk + STK - 4096; c.tpidr = (u64)(uintptr_t)tls;
            for (int r = 0; r < 9; r++) { u64 v = fr(); c.x[r] = v % 10 < (u64)(r < 3 ? 8 : 5) ? region((int)(v >> 8 & 3)) + (v >> 16 & 0x7f0) : v % 10 == 9 ? fr() : v >> 32 & 63; }
            for (int r = 0; r < 8; r++) { c.v[r].d[0] = f32r(); if (k & 1) { double q = (double)(int)(fr() % 2000) / 8 - 100; memcpy(&c.v[r], &q, 8); } }
#ifndef _WIN32
            if (int s = sigsetjmp(jb, 1)) {
                at = i * IT + (size_t)k;
                if (write) { h[at] = 0; fault++; if (s == SIGALRM && ++late > 1) break; }
                else { bad++; if (!badhere++) printf("FAIL lib+%x case %d: signal %d\n", L[i], (int)k, s); }
                continue;
            }
            itimerval tv = {{0, 0}, {write ? 0 : 3, write ? 5000 : 0}}; setitimer(ITIMER_REAL, &tv, 0);
#endif
            call_guest(&c, base + L[i]);
#ifndef _WIN32
            itimerval off = {}; setitimer(ITIMER_REAL, &off, 0);
#endif
            u64 g = 0xcbf29ce484222325ull; auto mx = [&](u64 v) { v = v - base < 0x2000000 ? 0x1234000000000000ull + (v - base) : v >= slo && v < shi ? 0x5555 : v; g = (g ^ v) * 0x9e3779b97f4a7c15ull; g ^= g >> 31; };
            mx(c.x[0]); mx(c.x[1]); for (int r = 0; r < 4; r++) { mx(c.v[r].d[0]); mx(c.v[r].d[1]); }
            for (int p = 0; p < NP; p++) for (u64 a = region(p); a < region(p) + PG; a += 8) mx(*(u64 *)(uintptr_t)a);
            g |= 1; ran++; any = 1;
            if (write) h[at] = g; else if (h[at] != g) { bad++; if (!badhere++) printf("FAIL lib+%x case %d\n", L[i], (int)k); }
        }
        fns += any;
    }
    if (write) { FILE *f = fopen(file, "wb"); fwrite(h.data(), 8, h.size(), f); fclose(f); printf("%ld calls of %ld functions recorded, %ld faulting or endless calls left out\n", ran, fns, fault); }
    else printf("%ld calls of %ld functions, %ld failed\n", ran, fns, bad);
    return bad != 0;
}
int main(int n, char **a) {
    setvbuf(stdout, 0, _IONBF, 0);
    if (n < 3) return 2;
    std::vector<u8> so; FILE *f = fopen(a[1], "rb"); if (!f) return 2; fseek(f, 0, SEEK_END); so.resize((size_t)ftell(f)); fseek(f, 0, SEEK_SET); if (fread(so.data(), 1, so.size(), f) != so.size()) return 2; fclose(f);
    thread_setup();
    double t0 = now(); base = kkh_load(so.data(), so.size(), resolve, 0); if (!base) { printf("load: %s\n", kkh_error()); return 1; }
    fprintf(stderr, "loaded in %.0f ms\n", (now() - t0) * 1000);
#ifdef DIRECT
    symc["free_"] = (u64)(uintptr_t)free;
#else
    for (auto &i : imp) if (!strcmp(i.n, "free")) symc["free_"] = (u64)(uintptr_t)i.f;
#endif
    if (!strncmp(a[2], "fuzz", 4)) return fuzz(!strcmp(a[2], "fuzz-write"), a[3], a[4]);
    static Cpu c; c.sp = (u64)(uintptr_t)stk + STK - 4096; c.tpidr = (u64)(uintptr_t)tls;
    kkh_run_init_array(&c); printf("init_array done\n");
    if (!strcmp(a[2], "exit")) {             // leave while threads run translated code
        static auto d = blob(20000, 0);
        for (int k = 0; k < 8; k++) std::thread([] { thread_setup(); for (;;) { alignas(16) u8 x[256]; u8 md[32]; call("SHA256_Init", x); call("SHA256_Update", x, d.data(), (u64)20000); call("SHA256_Final", md, x); } }).detach();
        std::this_thread::sleep_for(std::chrono::milliseconds(30)); puts("leaving"); fflush(stdout);
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 0);
#else
        _exit(0);
#endif
    }
    if (!strcmp(a[2], "jsonstress")) jsonstress(atoi(a[3]), atoi(a[4])); else if (!strcmp(a[2], "run")) run(so); else bench(so);
    return 0;
}
