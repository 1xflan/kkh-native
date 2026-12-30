// The ready-made program (make winhost): the translated engine is a DLL beside it, built on the player's computer by ../../../tools/install_windows.py.
// Same functions as in ../../../recomp/runtime/kkh_cpu.h, passed on to the DLL.
#include <windows.h>
#include "../../../recomp/runtime/kkh_cpu.h"
void logf_(const char *, ...);
static HMODULE loaded_engine;
static void other_version() { logf_("engine.dll is missing a required export"); MessageBoxW(nullptr, L"The file engine.dll belongs to another version. Run install.cmd again.", L"KKH Native", MB_ICONERROR); ExitProcess(1); }
static HMODULE dll() {
    static HMODULE m = [] {
        wchar_t p[32768]; DWORD n = GetModuleFileNameW(nullptr, p, 32768); while (n && p[n - 1] != L'\\') n--; if (!n || n + 11 >= 32768) other_version(); lstrcpyW(p + n, L"engine.dll");      // only from the program's own folder
        HMODULE h = LoadLibraryExW(p, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!h) { logf_("LoadLibraryExW(engine.dll) failed, Windows error %lu", GetLastError()); MessageBoxW(nullptr, L"The file engine.dll is missing or damaged. Run install.cmd again.", L"KKH Native", MB_ICONERROR); ExitProcess(1); }
        auto clock = reinterpret_cast<void (*)(void *, void *)>(reinterpret_cast<void *>(GetProcAddress(h, "kkh_clock")));      // the DLL imports nothing by itself
        if (clock) clock(reinterpret_cast<void *>(&QueryPerformanceCounter), reinterpret_cast<void *>(&QueryPerformanceFrequency)); else other_version();
        loaded_engine = h; return h;
    }();
    return m;
}
template <class F> static F at(const char *name) {
    FARPROC p = GetProcAddress(dll(), name); if (!p) other_version();
    return reinterpret_cast<F>(reinterpret_cast<void *>(p));
}
#define PASS(f) static auto p = at<decltype(&f)>(#f); return p
extern "C" {
void (*kkh_fatal)(Cpu *, uint64_t, const char *) = nullptr;
void call_guest(Cpu *c, uint64_t a) { PASS(call_guest)(c, a); }
Cpu *kkh_current(void) { if (!loaded_engine) return nullptr; PASS(kkh_current)(); }
uint64_t kkh_load(const void *so, size_t n, KkhResolve r, void *u) { if (kkh_fatal) *at<decltype(&kkh_fatal)>("kkh_fatal") = kkh_fatal; PASS(kkh_load)(so, n, r, u); }
const char *kkh_error(void) { PASS(kkh_error)(); }
void kkh_run_init_array(Cpu *c) { PASS(kkh_run_init_array)(c); }
uint64_t kkh_sym(const char *n) { PASS(kkh_sym)(n); }
uint64_t kkh_base(void) { PASS(kkh_base)(); }
const char *kkh_addr_name(uint64_t a, uint64_t *o) { PASS(kkh_addr_name)(a, o); }
uint64_t kkh_builtin(const char *n) { PASS(kkh_builtin)(n); }
}
