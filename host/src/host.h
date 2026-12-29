// Shared declarations of the layer that stands in for Android.
// Guest code reaches the host only through handlers of type void(Cpu*); see ../../recomp/runtime/kkh_cpu.h.
#pragma once
#include "../../recomp/runtime/kkh_cpu.h"
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

// ---- backend (backend_direct.cpp or backend_recomp.cpp)
uint64_t guest_fn(KkhHostFn f, const char *name);   // address guest code can call to reach f
void guest_backtrace(Cpu *c);

// ---- arguments: AAPCS64 registers first, then the guest stack
struct ArgReader {
    Cpu *c; int g = 0, f = 0; uint64_t *stk;
    explicit ArgReader(Cpu *c) : c(c), stk((uint64_t *)c->sp) {}
    uint64_t gi() { return g < 8 ? c->x[g++] : *stk++; }
    uint64_t fi() { return f < 8 ? c->v[f++].d[0] : *stk++; }
    template <class T> T get() {
        if constexpr (std::is_same_v<T, float>) { uint64_t u = fi(); float r; memcpy(&r, &u, 4); return r; }
        else if constexpr (std::is_same_v<T, double>) { uint64_t u = fi(); double r; memcpy(&r, &u, 8); return r; }
        else if constexpr (std::is_same_v<T, Cpu *>) return c;      // not a guest argument
        else if constexpr (std::is_pointer_v<T>) return (T)(uintptr_t)gi();
        else return (T)gi();
    }
};
template <class T> inline void set_ret(Cpu *c, T r) {
    if constexpr (std::is_same_v<T, float>) { c->v[0].d[0] = c->v[0].d[1] = 0; memcpy(&c->v[0], &r, 4); }
    else if constexpr (std::is_same_v<T, double>) { c->v[0].d[1] = 0; memcpy(&c->v[0], &r, 8); }
    else if constexpr (std::is_pointer_v<T>) c->x[0] = (uint64_t)(uintptr_t)r;
    else if constexpr (std::is_signed_v<T>) c->x[0] = (uint64_t)(int64_t)r;
    else c->x[0] = (uint64_t)r;
}
template <class R, class... A> inline void call_host(Cpu *c, R (*f)(A...)) {
    ArgReader r(c);
    struct Pack { std::tuple<A...> t; };
    std::tuple<A...> t{r.get<A>()...};                              // braces: left to right
    if constexpr (std::is_void_v<R>) std::apply(f, t); else set_ret<R>(c, std::apply(f, t));
}
template <auto F> void wrap(Cpu *c) { call_host(c, +F); }

struct Import { const char *name; KkhHostFn fn; };
void add_imports(const Import *t, size_t n);
#define IMPORTS(tab) static const int tab##_reg = (add_imports(tab, sizeof tab / sizeof *tab), 0)
#define F(name, sig, ...) {#name, wrap<+[] sig { __VA_ARGS__ }>},

// ---- errno: guest code expects Linux numbers
extern thread_local int guest_errno;
int linux_errno(int host);
void take_errno();              // guest_errno = translated errno
#define FE(name, sig, ...) {#name, [](Cpu *c) { errno = 0; wrap<+[] sig { __VA_ARGS__ }>(c); if (errno) take_errno(); }},

// ---- calling guest code from the host
struct GuestThread {            // stack and TLS block for a host thread that runs guest code
    Cpu cpu{}; char *stack; uint64_t tls[64]{};
    GuestThread(size_t stack_size = 1 << 20); ~GuestThread();
};
Cpu *thread_cpu();              // this thread's own Cpu, made on first use
template <class T> void put_arg(Cpu &n, int &g, int &f, std::vector<uint64_t> &stk, T a) {
    uint64_t u = 0;
    if constexpr (std::is_same_v<T, float> || std::is_same_v<T, double>) {
        memcpy(&u, &a, sizeof a);
        if (f < 8) { n.v[f].d[0] = u; n.v[f++].d[1] = 0; } else stk.push_back(u);
    } else {
        if constexpr (std::is_pointer_v<T>) u = (uint64_t)(uintptr_t)a;
        else if constexpr (std::is_signed_v<T>) u = (uint64_t)(int64_t)a; else u = (uint64_t)a;
        if (g < 8) n.x[g++] = u; else stk.push_back(u);
    }
}
void guest_enter(Cpu *from, Cpu &n, std::vector<uint64_t> &stk, uint64_t fn);
template <class... A> uint64_t guest_call(Cpu *from, uint64_t fn, A... a) {
    Cpu n{}; int g = 0, f = 0; std::vector<uint64_t> stk;
    (put_arg(n, g, f, stk, a), ...);
    guest_enter(from, n, stk, fn);
    return n.x[0];
}

// ---- C variadics
struct VaList {                 // AAPCS64 va_list
    uint64_t *stack; char *gr_top, *vr_top; int32_t gr_offs, vr_offs;
};
struct VaArgs {                 // reads either a guest va_list or the "..." of the current call
    VaList v;
    explicit VaArgs(const VaList *l) : v(*l) {}
    VaArgs(Cpu *c, int named_int, int named_fp = 0)
        : v{(uint64_t *)c->sp, (char *)&c->x[8], (char *)&c->v[8], -8 * (8 - named_int), -16 * (8 - named_fp)} {}
    uint64_t i() {
        if (v.gr_offs < 0) { uint64_t r = *(uint64_t *)(v.gr_top + v.gr_offs); v.gr_offs += 8; return r; }
        return *v.stack++;
    }
    double d() {
        double r;
        if (v.vr_offs < 0) { memcpy(&r, v.vr_top + v.vr_offs, 8); v.vr_offs += 16; } else memcpy(&r, v.stack++, 8);
        return r;
    }
    double ld() {               // IEEE quad
        uint64_t q[2];
        if (v.vr_offs < 0) { memcpy(q, v.vr_top + v.vr_offs, 16); v.vr_offs += 16; }
        else { uintptr_t p = ((uintptr_t)v.stack + 15) & ~(uintptr_t)15; memcpy(q, (void *)p, 16); v.stack = (uint64_t *)(p + 16); }
        return quad_to_double(q);
    }
    static double quad_to_double(const uint64_t q[2]);
};
void double_to_quad(double d, uint64_t q[2]);
std::string guest_format(const char *fmt, VaArgs &a);
int guest_scan(const char *s, const char *fmt, VaArgs &a);

// ---- log
extern bool g_verbose;
void logf_(const char *fmt, ...);
#define LOG(...) do { if (g_verbose) logf_(__VA_ARGS__); } while (0)

// ---- places
struct Paths { std::string assets, save; };      // game package (apk or folder) and the save folder
extern Paths g_paths;
extern int g_server_port;

// ---- assets (zstream.cpp)
struct Asset { const uint8_t *data; int64_t size; int64_t pos; int64_t file_off; };
bool assets_open(const std::string &path);
bool asset_find(const char *name, Asset &out);
bool package_find(const char *name, std::vector<uint8_t> &out);   // any entry of the package, unpacked

// ---- subsystems
uint64_t jni_vm();
uint64_t jni_env();
void sl_frame(Cpu *c);          // delivers "sound ended" callbacks on the game thread
void sl_mix(int16_t *out, int frames, int rate);
int sl_level(); int sl_gap(); void sl_pause(bool on);
void gl_init(void *(*get)(const char *));
void server_start(const std::string &dir);
KkhHostFn import_find(const char *name);
uint64_t import_data(const char *name);
