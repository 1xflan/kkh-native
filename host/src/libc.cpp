// The part of bionic (Android's libc) the game imports, for guests with LP64 Linux/arm64 layouts.
#include "host.h"
#include "os.h"
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cctype>
#include <cwchar>
#include <cwctype>
#include <climits>
#include <atomic>
#include <mutex>
#include <regex>
#include <string>
#include <unordered_map>
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
// The engine reads some memory it never filled in (a texture layer's place in its shader). macOS hands out zeroed memory, Windows does not
#ifdef _WIN32
static void *guest_malloc(size_t n) { return calloc(1, n); }
#else
static void *guest_malloc(size_t n) { return malloc(n); }
#endif
using std::string;

thread_local int guest_errno;
int linux_errno(int e) {
    switch (e) {
    case 0: return 0;
#define M(n, v) case n: return v;
    M(EAGAIN, 11) M(EDEADLK, 35) M(ENAMETOOLONG, 36) M(ENOSYS, 38) M(ENOTEMPTY, 39) M(ELOOP, 40)
    M(EINPROGRESS, 115) M(EALREADY, 114) M(ENOTSOCK, 88) M(EDESTADDRREQ, 89) M(EMSGSIZE, 90) M(EPROTOTYPE, 91)
    M(ENOPROTOOPT, 92) M(EPROTONOSUPPORT, 93) M(EOPNOTSUPP, 95) M(EAFNOSUPPORT, 97) M(EADDRINUSE, 98)
    M(EADDRNOTAVAIL, 99) M(ENETDOWN, 100) M(ENETUNREACH, 101) M(ECONNABORTED, 103) M(ECONNRESET, 104)
    M(ENOBUFS, 105) M(EISCONN, 106) M(ENOTCONN, 107) M(ETIMEDOUT, 110) M(ECONNREFUSED, 111) M(EHOSTUNREACH, 113)
    M(EOVERFLOW, 75) M(EILSEQ, 84)
#undef M
    }
    return e < 35 ? e : 5;
}
void take_errno() { guest_errno = linux_errno(errno); }
static const char *errno_text(int e) {
    switch (e) {
    case 0: return "Success"; case 2: return "No such file or directory"; case 11: return "Try again"; case 13: return "Permission denied";
    case 17: return "File exists"; case 28: return "No space left on device"; case 110: return "Connection timed out"; case 111: return "Connection refused";
    }
    return "Error";
}

// ---- stdio: the guest's stdin/stdout/stderr are elements of bionic's __sF array
static char g_sF[3 * 152];
static FILE *hf(FILE *f) {
    size_t i = ((char *)f - g_sF) / 152;
    return (char *)f >= g_sF && (char *)f < g_sF + sizeof g_sF ? (i == 0 ? stdin : i == 1 ? stdout : stderr) : f;
}
static int out_str(const string &s, char *b, size_t n) {
    if (n) { size_t k = s.size() < n - 1 ? s.size() : n - 1; memcpy(b, s.data(), k); b[k] = 0; }
    return (int)s.size();
}
#define SHAPE(name, nint, body) static void name(Cpu *c) { body }
#define X(i) c->x[i]
#define PS(i) ((char *)c->x[i])

static void h_snprintf(Cpu *c) { VaArgs a(c, 3); set_ret(c, out_str(guest_format(PS(2), a), PS(0), X(1))); }
static void h_sprintf(Cpu *c) { VaArgs a(c, 2); set_ret(c, out_str(guest_format(PS(1), a), PS(0), SIZE_MAX)); }
static void h_vsnprintf(Cpu *c) { VaArgs a((VaList *)X(3)); set_ret(c, out_str(guest_format(PS(2), a), PS(0), X(1))); }
static void h_vsnprintf_chk(Cpu *c) { VaArgs a((VaList *)X(5)); set_ret(c, out_str(guest_format(PS(4), a), PS(0), X(1))); }
static void h_vsprintf_chk(Cpu *c) { VaArgs a((VaList *)X(4)); set_ret(c, out_str(guest_format(PS(3), a), PS(0), SIZE_MAX)); }
static void h_vasprintf(Cpu *c) {
    VaArgs a((VaList *)X(2)); string s = guest_format(PS(1), a);
    char *p = (char *)malloc(s.size() + 1); memcpy(p, s.c_str(), s.size() + 1); *(char **)X(0) = p; set_ret(c, (int)s.size());
}
static void put(Cpu *c, FILE *f, const string &s) { fwrite(s.data(), 1, s.size(), f); set_ret(c, (int)s.size()); }
static void h_printf(Cpu *c) { VaArgs a(c, 1); put(c, stdout, guest_format(PS(0), a)); }
static void h_fprintf(Cpu *c) { VaArgs a(c, 2); put(c, hf((FILE *)X(0)), guest_format(PS(1), a)); }
static void h_vfprintf(Cpu *c) { VaArgs a((VaList *)X(2)); put(c, hf((FILE *)X(0)), guest_format(PS(1), a)); }
static void h_sscanf(Cpu *c) { VaArgs a(c, 2); set_ret(c, guest_scan(PS(0), PS(1), a)); }
static void h_vsscanf(Cpu *c) { VaArgs a((VaList *)X(2)); set_ret(c, guest_scan(PS(0), PS(1), a)); }
static void h_android_log_print(Cpu *c) {
    if (g_verbose) { VaArgs a(c, 3); logf_("[%s] %s", PS(1), guest_format(PS(2), a).c_str()); }
    set_ret(c, 1);
}
static void h_android_log_vprint(Cpu *c) {
    if (g_verbose) { VaArgs a((VaList *)X(3)); logf_("[%s] %s", PS(1), guest_format(PS(2), a).c_str()); }
    set_ret(c, 1);
}
static void h_swprintf(Cpu *c) {        // ASCII results only (libc++ number to wstring)
    string f; for (uint32_t *p = (uint32_t *)X(2); *p; p++) f += (char)*p;
    VaArgs a(c, 3); string s = guest_format(f.c_str(), a); uint32_t *o = (uint32_t *)X(0);
    if (s.size() + 1 > X(1)) return set_ret(c, -1);
    for (size_t i = 0; i <= s.size(); i++) o[i] = i < s.size() ? (uint8_t)s[i] : 0;
    set_ret(c, (int)s.size());
}
static void h_syslog(Cpu *) {}

// ---- struct stat of Linux/arm64
struct GStat {
    uint64_t dev, ino; uint32_t mode, nlink, uid, gid; uint64_t rdev, pad; int64_t size; int32_t blksize, pad2;
    int64_t blocks, at, atn, mt, mtn, ct, ctn; uint32_t u4, u5;
};
static_assert(sizeof(GStat) == 128);
static int to_gstat(const OsStat &s, GStat *g) {
    memset(g, 0, sizeof *g);
    g->dev = 1; g->ino = s.ino; g->mode = s.mode; g->nlink = 1; g->size = s.size; g->blksize = 4096; g->blocks = (s.size + 511) / 512;
    g->at = g->mt = g->ct = s.mtime;
    return 0;
}
static int open_flags(int f) {
    int r = f & 3;
    if (f & 0x40) r |= O_CREAT; if (f & 0x80) r |= O_EXCL; if (f & 0x200) r |= O_TRUNC; if (f & 0x400) r |= O_APPEND;
    return r;
}
struct GDir { void *h; struct { uint64_t ino; int64_t off; uint16_t len; uint8_t type; char name[256]; } e; };

// ---- time
struct GTimespec { int64_t s, ns; };
struct GTimeval { int64_t s, us; };
struct GTm { int sec, min, hour, mday, mon, year, wday, yday, isdst; int64_t gmtoff; const char *zone; };
static void tm_out(const struct tm &t, GTm *g, long off) {
    memset(g, 0, sizeof *g);
    g->sec = t.tm_sec; g->min = t.tm_min; g->hour = t.tm_hour; g->mday = t.tm_mday; g->mon = t.tm_mon; g->year = t.tm_year;
    g->wday = t.tm_wday; g->yday = t.tm_yday; g->isdst = t.tm_isdst; g->gmtoff = off; g->zone = "UTC";
}
static struct tm tm_in(const GTm *g) {
    struct tm t{}; t.tm_sec = g->sec; t.tm_min = g->min; t.tm_hour = g->hour; t.tm_mday = g->mday; t.tm_mon = g->mon; t.tm_year = g->year;
    t.tm_wday = g->wday; t.tm_yday = g->yday; t.tm_isdst = g->isdst; return t;
}

// ---- random numbers: 31 bits as on bionic
static std::atomic<uint64_t> g_seed{1};
static int next_rand() { uint64_t x = g_seed.fetch_add(0x9E3779B97F4A7C15ull) + 0x9E3779B97F4A7C15ull; x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9ull; x = (x ^ x >> 27) * 0x94D049BB133111EBull; return (int)((x ^ x >> 31) >> 33); }

// ---- sorting with a guest comparator
static thread_local struct { Cpu *c; uint64_t fn; } g_cmp;
static int cmp_tramp(const void *a, const void *b) { auto s = g_cmp; int r = (int)guest_call(s.c, s.fn, a, b); g_cmp = s; return r; }
static void h_qsort(Cpu *c) { auto old = g_cmp; g_cmp = {c, X(3)}; qsort((void *)X(0), X(1), X(2), cmp_tramp); g_cmp = old; }

// ---- exit handlers: never run; the process ends without tearing the game down
static void h_exit(Cpu *c) { logf_("game called exit(%d)", (int)X(0)); os_exit((int)X(0)); }
static void h_abort(Cpu *c) { logf_("game called abort()"); guest_backtrace(c); os_exit(134); }
static void h_stack_fail(Cpu *c) { logf_("stack guard damaged"); guest_backtrace(c); os_exit(134); }

// ---- quad results
static void ret_quad(Cpu *c, double d) { uint64_t q[2]; double_to_quad(d, q); c->v[0].d[0] = q[0]; c->v[0].d[1] = q[1]; }
static void h_strtold(Cpu *c) { ret_quad(c, strtod(PS(0), (char **)X(1))); }
static string narrow(const uint32_t *w) { string s; while (*w) s += *w < 128 ? (char)*w : '?', w++; return s; }
template <class T, class Fn> static T wnum(const uint32_t *w, const uint32_t **end, Fn f) {
    string s = narrow(w); char *e; T r = (T)f(s.c_str(), &e); if (end) *end = w + (e - s.c_str()); return r;
}
static void h_wcstold(Cpu *c) { ret_quad(c, wnum<double>((uint32_t *)X(0), (const uint32_t **)X(1), [](const char *s, char **e) { return strtod(s, e); })); }

// ---- UTF-8 (every bionic locale is UTF-8 here); the state keeps a partial character
static int64_t dec(uint32_t *w, const char *s, size_t n, uint32_t *st) {
    if (!s) { if (st) *st = 0; return 0; }
    if (!n) return -2;
    uint8_t c = s[0]; int len = c < 0x80 ? 1 : c < 0xc2 ? 0 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : c < 0xf5 ? 4 : 0;
    if (!len) { guest_errno = 84; return -1; }
    uint32_t v = len == 1 ? c : c & (0x7f >> len);
    for (int i = 1; i < len; i++) { if ((size_t)i >= n) return -2; if ((s[i] & 0xc0) != 0x80) { guest_errno = 84; return -1; } v = v << 6 | (s[i] & 63); }
    if (w) *w = v;
    return v ? len : 0;
}
static int enc(char *s, uint32_t c) {
    if (c < 0x80) { s[0] = (char)c; return 1; }
    if (c < 0x800) { s[0] = (char)(0xc0 | c >> 6); s[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) { s[0] = (char)(0xe0 | c >> 12); s[1] = (char)(0x80 | (c >> 6 & 63)); s[2] = (char)(0x80 | (c & 63)); return 3; }
    if (c < 0x110000) { s[0] = (char)(0xf0 | c >> 18); s[1] = (char)(0x80 | (c >> 12 & 63)); s[2] = (char)(0x80 | (c >> 6 & 63)); s[3] = (char)(0x80 | (c & 63)); return 4; }
    guest_errno = 84; return -1;
}
static uint64_t mbsn(uint32_t *d, const char **ps, uint64_t nms, uint64_t len) {
    const char *s = *ps; uint64_t n = 0;
    while (!d || n < len) {
        uint32_t w; int64_t k = dec(&w, s, nms, nullptr);
        if (k == -1) { if (d) *ps = s; return (uint64_t)-1; }
        if (k == -2) break;
        if (d) d[n] = w;
        if (k == 0) { if (d) *ps = nullptr; return n; }
        s += k; nms -= k; n++;
    }
    if (d) *ps = s;
    return n;
}
static uint64_t wcsn(char *d, const uint32_t **ps, uint64_t nwc, uint64_t len) {
    const uint32_t *s = *ps; uint64_t n = 0;
    while (nwc--) {
        char b[4]; int k = enc(b, *s); if (k < 0) return (uint64_t)-1;
        if (d && n + k > len) break;
        if (d) memcpy(d + n, b, k);
        if (!*s) { if (d) *ps = nullptr; return n; }
        n += k; s++;
    }
    if (d) *ps = s;
    return n;
}
struct GLconv { const char *p[10]; char c[14]; };
static GLconv g_lconv = {{".", "", "", "", "", "", "", "", "", ""}, {127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127}};
static int g_locale;

// ---- shell-style matching and regular expressions
static bool glob(const char *p, const char *s) {
    for (; *p; p++, s++) {
        if (*p == '*') { while (*p == '*') p++; if (!*p) return true; for (; *s; s++) if (glob(p, s)) return true; return false; }
        if (!*s) return false;
        if (*p == '?') continue;
        if (*p == '[') {
            const char *q = p + 1; bool neg = *q == '!' || *q == '^'; if (neg) q++; bool hit = false;
            do { char lo = *q++; char hi = lo; if (*q == '-' && q[1] != ']') { hi = q[1]; q += 2; } hit |= *s >= lo && *s <= hi; } while (*q && *q != ']');
            if (hit == neg) return false; p = q; continue;
        }
        if (*p == '\\' && p[1]) p++;
        if (*p != *s) return false;
    }
    return !*s;
}

#define SIMD_CLAMP(d, n) d
static const Import libc_tab[] = {
    // strings and memory
    F(memcpy, (void *d, const void *s, size_t n)->void *, return memcpy(d, s, n);)
    F(__memcpy_chk, (void *d, const void *s, size_t n)->void *, return memcpy(d, s, n);)
    F(memmove, (void *d, const void *s, size_t n)->void *, return memmove(d, s, n);)
    F(__memmove_chk, (void *d, const void *s, size_t n)->void *, return memmove(d, s, n);)
    F(memset, (void *d, int v, size_t n)->void *, return memset(d, v, n);)
    F(memcmp, (const void *a, const void *b, size_t n)->int, return memcmp(a, b, n);)
    F(memchr, (const void *a, int v, size_t n)->const void *, return memchr(a, v, n);)
    F(memrchr, (const uint8_t *a, int v, size_t n)->const uint8_t *, while (n--) if (a[n] == (uint8_t)v) return a + n; return nullptr;)
    F(strlen, (const char *s)->size_t, return strlen(s);)
    F(__strlen_chk, (const char *s)->size_t, return strlen(s);)
    F(strcmp, (const char *a, const char *b)->int, return strcmp(a, b);)
    F(strncmp, (const char *a, const char *b, size_t n)->int, return strncmp(a, b, n);)
    F(strcasecmp, (const char *a, const char *b)->int, return strcasecmp(a, b);)
    F(strncasecmp, (const char *a, const char *b, size_t n)->int, return strncasecmp(a, b, n);)
    F(strcoll, (const char *a, const char *b)->int, return strcmp(a, b);)
    F(strcpy, (char *d, const char *s)->char *, return strcpy(d, s);)
    F(__strcpy_chk, (char *d, const char *s)->char *, return strcpy(d, s);)
    F(strncpy, (char *d, const char *s, size_t n)->char *, return strncpy(d, s, n);)
    F(strcat, (char *d, const char *s)->char *, return strcat(d, s);)
    F(__strcat_chk, (char *d, const char *s)->char *, return strcat(d, s);)
    F(__strncat_chk, (char *d, const char *s, size_t n)->char *, return strncat(d, s, n);)
    F(strlcat, (char *d, const char *s, size_t n)->size_t, size_t l = strnlen(d, n), k = strlen(s); if (l < n) { size_t m = k < n - l - 1 ? k : n - l - 1; memcpy(d + l, s, m); d[l + m] = 0; } return l + k;)
    F(__strlcat_chk, (char *d, const char *s, size_t n)->size_t, size_t l = strnlen(d, n), k = strlen(s); if (l < n) { size_t m = k < n - l - 1 ? k : n - l - 1; memcpy(d + l, s, m); d[l + m] = 0; } return l + k;)
    F(strchr, (const char *s, int v)->const char *, return strchr(s, v);)
    F(__strchr_chk, (const char *s, int v)->const char *, return strchr(s, v);)
    F(strrchr, (const char *s, int v)->const char *, return strrchr(s, v);)
    F(strstr, (const char *s, const char *t)->const char *, return strstr(s, t);)
    F(strpbrk, (const char *s, const char *t)->const char *, return strpbrk(s, t);)
    F(strspn, (const char *s, const char *t)->size_t, return strspn(s, t);)
    F(strcspn, (const char *s, const char *t)->size_t, return strcspn(s, t);)
    F(strdup, (const char *s)->char *, size_t n = strlen(s) + 1; char *d = (char *)malloc(n); return d ? (char *)memcpy(d, s, n) : d;)
    F(strtok, (char *s, const char *d)->char *, static thread_local char *st; if (!s) s = st; if (!s) return nullptr; s += strspn(s, d); if (!*s) { st = nullptr; return nullptr; } char *e = s + strcspn(s, d); if (*e) { *e = 0; st = e + 1; } else st = nullptr; return s;)
    F(strtok_r, (char *s, const char *d, char **st)->char *, if (!s) s = *st; if (!s) return nullptr; s += strspn(s, d); if (!*s) { *st = nullptr; return nullptr; } char *e = s + strcspn(s, d); if (*e) { *e = 0; *st = e + 1; } else *st = nullptr; return s;)
    F(strxfrm, (char *d, const char *s, size_t n)->size_t, size_t l = strlen(s); if (n) { size_t m = l < n - 1 ? l : n - 1; memcpy(d, s, m); d[m] = 0; } return l;)
    F(strerror, (int e)->const char *, return errno_text(e);)
    F(strerror_r, (int e, char *b, size_t n)->int, snprintf(b, n, "%s", errno_text(e)); return 0;)
    F(basename, (const char *p)->const char *, const char *s = strrchr(p, '/'); return s ? s + 1 : p;)
    F(fnmatch, (const char *p, const char *s, int)->int, return glob(p, s) ? 0 : 1;)
    // allocation: host and guest share one heap
    F(malloc, (size_t n)->void *, return guest_malloc(n);)
    F(calloc, (size_t a, size_t b)->void *, return calloc(a, b);)
    F(realloc, (void *p, size_t n)->void *, return realloc(p, n);)
    F(free, (void *p)->void, free(p);)
    F(posix_memalign, (void **p, size_t al, size_t n)->int, return os_memalign(p, al, n);)
    // characters
    F(islower, (int c)->int, return c >= 'a' && c <= 'z';)
    F(isupper, (int c)->int, return c >= 'A' && c <= 'Z';)
    F(isspace, (int c)->int, return c == ' ' || (c >= 9 && c <= 13);)
    F(isxdigit, (int c)->int, return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'f');)
    F(tolower, (int c)->int, return c >= 'A' && c <= 'Z' ? c + 32 : c;)
    F(toupper, (int c)->int, return c >= 'a' && c <= 'z' ? c - 32 : c;)
    F(iswalpha, (uint32_t c)->int, return c < 0x10000 && iswalpha(c);)
    F(iswblank, (uint32_t c)->int, return c == ' ' || c == 9;)
    F(iswcntrl, (uint32_t c)->int, return c < 0x10000 && iswcntrl(c);)
    F(iswdigit, (uint32_t c)->int, return c >= '0' && c <= '9';)
    F(iswlower, (uint32_t c)->int, return c < 0x10000 && iswlower(c);)
    F(iswprint, (uint32_t c)->int, return c >= 0x10000 || iswprint(c);)
    F(iswpunct, (uint32_t c)->int, return c < 0x10000 && iswpunct(c);)
    F(iswspace, (uint32_t c)->int, return c < 0x10000 && iswspace(c);)
    F(iswupper, (uint32_t c)->int, return c < 0x10000 && iswupper(c);)
    F(iswxdigit, (uint32_t c)->int, return c < 128 && isxdigit(c);)
    F(towlower, (uint32_t c)->uint32_t, return c < 0x10000 ? towlower(c) : c;)
    F(towupper, (uint32_t c)->uint32_t, return c < 0x10000 ? towupper(c) : c;)
    F(btowc, (int c)->int, return c >= 0 && c < 128 ? c : -1;)
    F(wctob, (uint32_t c)->int, return c < 128 ? (int)c : -1;)
    // wide and multibyte
    F(wcslen, (const uint32_t *s)->size_t, size_t n = 0; while (s[n]) n++; return n;)
    F(wcscoll, (const uint32_t *a, const uint32_t *b)->int, while (*a && *a == *b) a++, b++; return *a < *b ? -1 : *a > *b;)
    F(wcsxfrm, (uint32_t *d, const uint32_t *s, size_t n)->size_t, size_t l = 0; while (s[l]) l++; for (size_t i = 0; i < n && i <= l; i++) d[i] = s[i]; return l;)
    F(wmemchr, (const uint32_t *s, uint32_t v, size_t n)->const uint32_t *, for (; n--; s++) if (*s == v) return s; return nullptr;)
    F(wmemcmp, (const uint32_t *a, const uint32_t *b, size_t n)->int, for (; n--; a++, b++) if (*a != *b) return *a < *b ? -1 : 1; return 0;)
    F(wmemcpy, (void *d, const void *s, size_t n)->void *, return memcpy(d, s, n * 4);)
    F(wmemmove, (void *d, const void *s, size_t n)->void *, return memmove(d, s, n * 4);)
    F(wmemset, (uint32_t *d, uint32_t v, size_t n)->uint32_t *, for (size_t i = 0; i < n; i++) d[i] = v; return d;)
    F(mbrtowc, (uint32_t *w, const char *s, size_t n, uint32_t *st)->int64_t, return dec(w, s, n, st);)
    F(mbrlen, (const char *s, size_t n, uint32_t *st)->int64_t, return dec(nullptr, s, n, st);)
    F(mbtowc, (uint32_t *w, const char *s, size_t n)->int, int64_t r = dec(w, s, n, nullptr); return r < 0 ? -1 : (int)r;)
    F(mbsrtowcs, (uint32_t *d, const char **s, size_t n)->uint64_t, return mbsn(d, s, SIZE_MAX, n);)
    F(mbsnrtowcs, (uint32_t *d, const char **s, size_t nms, size_t n)->uint64_t, return mbsn(d, s, nms, n);)
    F(wcrtomb, (char *s, uint32_t w)->int64_t, char b[4]; return s ? enc(s, w) : enc(b, 0);)
    F(wcsnrtombs, (char *d, const uint32_t **s, size_t nwc, size_t n)->uint64_t, return wcsn(d, s, nwc, n);)
    F(wcstol, (const uint32_t *s, const uint32_t **e, int b)->int64_t, return wnum<int64_t>(s, e, [b](const char *p, char **q) { return strtoll(p, q, b); });)
    F(wcstoll, (const uint32_t *s, const uint32_t **e, int b)->int64_t, return wnum<int64_t>(s, e, [b](const char *p, char **q) { return strtoll(p, q, b); });)
    F(wcstoul, (const uint32_t *s, const uint32_t **e, int b)->uint64_t, return wnum<uint64_t>(s, e, [b](const char *p, char **q) { return strtoull(p, q, b); });)
    F(wcstoull, (const uint32_t *s, const uint32_t **e, int b)->uint64_t, return wnum<uint64_t>(s, e, [b](const char *p, char **q) { return strtoull(p, q, b); });)
    F(wcstod, (const uint32_t *s, const uint32_t **e)->double, return wnum<double>(s, e, [](const char *p, char **q) { return strtod(p, q); });)
    F(wcstof, (const uint32_t *s, const uint32_t **e)->float, return wnum<float>(s, e, [](const char *p, char **q) { return strtof(p, q); });)
    {"wcstold", h_wcstold},
    // numbers
    F(atoi, (const char *s)->int, return (int)strtoll(s, nullptr, 10);)
    F(atoll, (const char *s)->int64_t, return strtoll(s, nullptr, 10);)
    F(atof, (const char *s)->double, return strtod(s, nullptr);)
    FE(strtol, (const char *s, char **e, int b)->int64_t, return strtoll(s, e, b);)
    FE(strtoll, (const char *s, char **e, int b)->int64_t, return strtoll(s, e, b);)
    FE(strtoll_l, (const char *s, char **e, int b)->int64_t, return strtoll(s, e, b);)
    FE(strtoul, (const char *s, char **e, int b)->uint64_t, return strtoull(s, e, b);)
    FE(strtoull, (const char *s, char **e, int b)->uint64_t, return strtoull(s, e, b);)
    FE(strtoull_l, (const char *s, char **e, int b)->uint64_t, return strtoull(s, e, b);)
    FE(strtod, (const char *s, char **e)->double, return strtod(s, e);)
    FE(strtof, (const char *s, char **e)->float, return strtof(s, e);)
    {"strtold", h_strtold}, {"strtold_l", h_strtold},
    F(div, (int a, int b)->uint64_t, return (uint32_t)(a / b) | (uint64_t)(uint32_t)(a % b) << 32;)
    F(rand, ()->int, return next_rand();)
    F(srand, (unsigned s)->void, g_seed = s;)
    // maths
    F(sinf, (float a)->float, return sinf(a);) F(cosf, (float a)->float, return cosf(a);) F(tanf, (float a)->float, return tanf(a);)
    F(sincosf, (float a, float *s, float *c)->void, *s = sinf(a); *c = cosf(a);)
    F(powf, (float a, float b)->float, return powf(a, b);) F(pow, (double a, double b)->double, return pow(a, b);)
    F(fmodf, (float a, float b)->float, return fmodf(a, b);)
    // stdio
    {"snprintf", h_snprintf}, {"sprintf", h_sprintf}, {"vsnprintf", h_vsnprintf}, {"__vsnprintf_chk", h_vsnprintf_chk},
    {"__vsprintf_chk", h_vsprintf_chk}, {"vasprintf", h_vasprintf}, {"printf", h_printf}, {"fprintf", h_fprintf}, {"vfprintf", h_vfprintf},
    {"sscanf", h_sscanf}, {"vsscanf", h_vsscanf}, {"swprintf", h_swprintf}, {"syslog", h_syslog}, {"openlog", h_syslog}, {"closelog", h_syslog},
    {"__android_log_print", h_android_log_print}, {"__android_log_vprint", h_android_log_vprint},
    F(android_set_abort_message, (const char *s)->void, logf_("abort message: %s", s);)
    FE(fopen, (const char *p, const char *m)->FILE *, FILE *f = os_fopen(p, m); LOG("fopen %s %s%s", p, m, f ? "" : " (none)"); return f;)
    FE(fdopen, (int fd, const char *m)->FILE *, return fdopen(fd, m);)
    F(fclose, (FILE *f)->int, return fclose(hf(f));)
    F(fread, (void *b, size_t s, size_t n, FILE *f)->size_t, return fread(b, s, n, hf(f));)
    FE(fwrite, (const void *b, size_t s, size_t n, FILE *f)->size_t, return fwrite(b, s, n, hf(f));)
    F(fseek, (FILE *f, int64_t o, int w)->int, return os_fseek(hf(f), o, w);)
    F(ftell, (FILE *f)->int64_t, return os_ftell(hf(f));)
    F(fflush, (FILE *f)->int, return fflush(f ? hf(f) : f);)
    F(feof, (FILE *f)->int, return feof(hf(f));)
    F(ferror, (FILE *f)->int, return ferror(hf(f));)
    F(clearerr, (FILE *f)->void, clearerr(hf(f));)
    F(fgets, (char *b, int n, FILE *f)->char *, return fgets(b, n, hf(f));)
    F(fputs, (const char *s, FILE *f)->int, return fputs(s, hf(f));)
    F(fputc, (int v, FILE *f)->int, return fputc(v, hf(f));)
    F(fileno, (FILE *f)->int, return fileno(hf(f));)
    F(puts, (const char *s)->int, return puts(s);)
    F(perror, (const char *s)->void, logf_("%s: %s", s, errno_text(guest_errno));)
    F(setbuf, (FILE *f, char *b)->void, (void)f; (void)b;)
    F(setvbuf, (FILE *, char *, int, size_t)->int, return 0;)
    // files
    FE(stat, (const char *p, GStat *g)->int, OsStat s; if (os_stat(p, s)) return -1; return to_gstat(s, g);)
    FE(fstat, (int fd, GStat *g)->int, OsStat s; if (os_fstat(fd, s)) return -1; return to_gstat(s, g);)
    FE(open, (const char *p, int f, int m)->int, return os_open(p, open_flags(f), m);)
    FE(lseek, (int fd, int64_t o, int w)->int64_t, return os_lseek(fd, o, w);)
    FE(access, (const char *p, int m)->int, OsStat s; (void)m; return os_stat(p, s);)
    FE(mkdir, (const char *p, int)->int, return os_mkdir(p);)
    FE(rmdir, (const char *p)->int, return os_rmdir(p);)
    FE(unlink, (const char *p)->int, return os_unlink(p);)
    FE(remove, (const char *p)->int, OsStat s; if (!os_stat(p, s) && (s.mode & 0170000) == 0040000) return os_rmdir(p); return os_unlink(p);)
    FE(rename, (const char *a, const char *b)->int, int r = os_rename(a, b); LOG("rename %s -> %s: %d", a, b, r); return r;)
    F(chmod, (const char *, int)->int, return 0;)
    FE(opendir, (const char *p)->GDir *, void *h = os_opendir(p); if (!h) return nullptr; GDir *d = new GDir(); d->h = h; return d;)
    F(readdir, (GDir *d)->void *, int type = 0; string n; if (!os_readdir(d->h, n, type)) return nullptr; d->e.ino = 1; d->e.off = 0; d->e.len = sizeof d->e; d->e.type = type ? 4 : 8; snprintf(d->e.name, 256, "%s", n.c_str()); return &d->e;)
    F(closedir, (GDir *d)->int, os_closedir(d->h); delete d; return 0;)
    // time
    F(time, (int64_t *p)->int64_t, int64_t t = ::time(nullptr); if (p) *p = t; return t;)
    F(gettimeofday, (GTimeval *t, void *)->int, int64_t ns = os_clock(0); t->s = ns / 1000000000; t->us = ns % 1000000000 / 1000; return 0;)
    F(clock_gettime, (int id, GTimespec *t)->int, int64_t ns = os_clock(id); t->s = ns / 1000000000; t->ns = ns % 1000000000; return 0;)
    F(gmtime_r, (const int64_t *t, GTm *g)->GTm *, struct tm h{}; if (!os_gmtime(*t, h)) return nullptr; tm_out(h, g, 0); return g;)
    F(localtime, (const int64_t *t)->GTm *, static thread_local GTm g; struct tm h{}; if (!os_localtime(*t, h)) return nullptr; struct tm u = h; tm_out(h, &g, (long)(os_timegm(u) - *t)); return &g;)
    F(mktime, (GTm *g)->int64_t, struct tm h = tm_in(g); int64_t t = ::mktime(&h); struct tm u = h; tm_out(h, g, (long)(os_timegm(u) - t)); return t;)
    F(difftime, (int64_t a, int64_t b)->double, return (double)(a - b);)
    F(strftime, (char *b, size_t n, const char *f, const GTm *g)->size_t, struct tm h = tm_in(g); return strftime(b, n, f, &h);)
    F(nanosleep, (const GTimespec *t, GTimespec *r)->int, os_sleep_ns(t->s * 1000000000 + t->ns); if (r) r->s = r->ns = 0; return 0;)
    F(usleep, (uint32_t us)->int, os_sleep_ns((int64_t)us * 1000); return 0;)
    F(sleep, (uint32_t s)->int, os_sleep_ns((int64_t)s * 1000000000); return 0;)
    // locale
    F(newlocale, (int, const char *, void *)->void *, return &g_locale;) F(freelocale, (void *)->void, ) F(uselocale, (void *)->void *, return &g_locale;)
    F(setlocale, (int, const char *)->const char *, return "C.UTF-8";) F(localeconv, ()->void *, return &g_lconv;)
    F(__ctype_get_mb_cur_max, ()->size_t, return 4;)
    // process
    F(__errno, ()->int *, return &guest_errno;)
    F(getpid, ()->int, return (int)getpid();) F(getuid, ()->int, return 10001;) F(geteuid, ()->int, return 10001;) F(getgid, ()->int, return 10001;) F(getegid, ()->int, return 10001;)
    F(getenv, (const char *)->const char *, return nullptr;)
    F(getpwuid_r, (int, void *, char *, size_t, void **r)->int, *r = nullptr; return 2;)
    F(sysconf, (int n)->int64_t, switch (n) { case 39: case 40: return 4096; case 96: case 97: return os_cpus(); case 98: return os_memory() / 4096; case 99: return os_memory() / 8192; case 6: return 100; case 4: return 1024; } return -1;)
    F(getentropy, (void *b, size_t n)->int, os_random(b, n); return 0;)
    {"exit", h_exit}, {"abort", h_abort}, {"__stack_chk_fail", h_stack_fail}, {"qsort", h_qsort},
    F(__cxa_atexit, (void *, void *, void *)->int, return 0;) F(__cxa_finalize, (void *)->void, )
    F(system, (const char *s)->int, logf_("ignored system(%s)", s); return -1;)
    F(fork, ()->int, guest_errno = 38; return -1;) F(execl, ()->int, guest_errno = 38; return -1;) F(waitpid, ()->int, guest_errno = 10; return -1;)
    F(kill, ()->int, guest_errno = 1; return -1;) F(dup2, ()->int, guest_errno = 38; return -1;)
    F(signal, (int, void *)->void *, return nullptr;) F(sigaction, (int, void *, void *o)->int, if (o) memset(o, 0, 32); return 0;)
    F(sigprocmask, (int, void *, uint64_t *o)->int, if (o) *o = 0; return 0;) F(sigfillset, (uint64_t *s)->int, *s = ~0ull; return 0;) F(sigdelset, (uint64_t *s, int n)->int, *s &= ~(1ull << (n - 1)); return 0;)
    F(dlopen, (const char *s, int)->void *, LOG("dlopen %s", s ? s : "(self)"); return nullptr;) F(dlsym, (void *, const char *s)->void *, LOG("dlsym %s", s); return nullptr;)
    F(dlclose, (void *)->int, return 0;) F(dlerror, ()->const char *, return "not available";)
    // memory
    FE(mmap, (void *, size_t n, int, int fl, int fd, int64_t)->void *, if (!(fl & 0x20) || fd >= 0) { errno = ENOSYS; return (void *)-1; } void *p = os_pages(n); return p ? p : (void *)-1;)
    F(munmap, (void *p, size_t n)->int, os_free_pages(p, n); return 0;)
    F(mprotect, (void *, size_t, int)->int, return 0;) F(madvise, (void *, size_t, int)->int, return 0;) F(mlock, (void *, size_t)->int, return 0;)
    // regular expressions: only yes or no is asked of them
    F(regcomp, (std::regex **r, const char *p, int fl)->int, try { *r = new std::regex(p, (fl & 1 ? std::regex::extended : std::regex::basic) | (fl & 2 ? std::regex::icase : std::regex::flag_type{})); return 0; } catch (...) { *r = nullptr; return 2; })
    F(regexec, (std::regex **r, const char *s, size_t n, int64_t *m, int)->int, std::cmatch cm; if (!*r || !std::regex_search(s, cm, **r)) return 1; for (size_t i = 0; m && i < n; i++) { bool ok = i < cm.size() && cm[i].matched; m[2 * i] = ok ? cm.position(i) : -1; m[2 * i + 1] = ok ? cm.position(i) + cm.length(i) : -1; } return 0;)
    F(regfree, (std::regex **r)->void, delete *r; *r = nullptr;)
};
IMPORTS(libc_tab);

// ---- raw system calls: libc++ guards and OpenSSL
static void h_syscall(Cpu *c) {
    switch (X(0)) {
    case 178: return set_ret(c, (int64_t)os_thread_id());
    case 278: os_random((void *)X(1), X(2)); return set_ret(c, (int64_t)X(2));
    case 98: {      // futex: waiters poll, so a wake needs no action
        int op = (int)X(2) & 127; if (op == 0 && *(volatile int *)X(1) == (int)X(3)) os_sleep_ns(500000);
        return set_ret(c, (int64_t)0); }
    }
    LOG("syscall %d is not provided", (int)X(0)); guest_errno = 38; set_ret(c, (int64_t)-1);
}
static const Import sys_tab[] = {{"syscall", h_syscall}};
IMPORTS(sys_tab);

// ---- registry
static std::unordered_map<string, KkhHostFn> &table() { static std::unordered_map<string, KkhHostFn> t; return t; }
void add_imports(const Import *t, size_t n) { while (n--) { table().emplace(t->name, t->fn); t++; } }
KkhHostFn import_find(const char *name) { auto i = table().find(name); return i == table().end() ? nullptr : i->second; }

static uint8_t g_iid[4][16] = {{1}, {2}, {3}, {4}};
static void *g_iid_ptr[4] = {g_iid[0], g_iid[1], g_iid[2], g_iid[3]};
uint64_t import_data(const char *n) {
    if (!strcmp(n, "__sF")) return (uint64_t)g_sF;
    const char *ids[] = {"SL_IID_ENGINE", "SL_IID_PLAY", "SL_IID_SEEK", "SL_IID_VOLUME"};
    for (int i = 0; i < 4; i++) if (!strcmp(n, ids[i])) return (uint64_t)&g_iid_ptr[i];
    return 0;
}
