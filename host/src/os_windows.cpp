#ifdef _WIN32
#include "os.h"
#include <windows.h>
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <process.h>
#include <vector>
#include <winternl.h>
#include <ntsecapi.h>
// Paths are UTF-8 everywhere in the shared code, so folders with any letters in their name work.
static std::wstring wide(const char *s) { int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0); std::wstring w(n > 0 ? n - 1 : 0, L'\0'); if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n); return w; }
static std::string utf8(const wchar_t *s) { int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr); std::string o(n > 0 ? n - 1 : 0, '\0'); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, s, -1, &o[0], n, nullptr, nullptr); return o; }
static int fail() {
    switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: case ERROR_INVALID_NAME: errno = ENOENT; break;
    case ERROR_ALREADY_EXISTS: case ERROR_FILE_EXISTS: errno = EEXIST; break;
    case ERROR_DIR_NOT_EMPTY: errno = ENOTEMPTY; break;
    case ERROR_DISK_FULL: errno = ENOSPC; break;
    default: errno = EACCES;
    }
    return -1;
}
static uint64_t name_id(const std::wstring &w) { uint64_t h = 14695981039346656037ull; for (wchar_t c : w) h = (h ^ c) * 1099511628211ull; return h; }
int os_stat(const char *p, OsStat &s) {
    std::wstring w = wide(p); while (w.size() > 1 && (w.back() == L'/' || w.back() == L'\\') && w[w.size() - 2] != L':') w.pop_back();   // Windows rejects a slash at the end
    struct _stat64 h; if (_wstat64(w.c_str(), &h)) return -1;
    s.ino = name_id(w); s.mode = h.st_mode; s.size = h.st_size; s.mtime = h.st_mtime; return 0;
}
int os_fstat(int fd, OsStat &s) { struct _stat64 h; if (_fstat64(fd, &h)) return -1; s.ino = 0; s.mode = h.st_mode; s.size = h.st_size; s.mtime = h.st_mtime; return 0; }
FILE *os_fopen(const char *p, const char *m) {
    std::wstring w; for (const char *c = m; *c; c++) if (*c != 'e' && *c != 'b' && *c != 't') w += (wchar_t)*c;   // never text mode, it changes line ends
    return _wfopen(wide(p).c_str(), (w + L"bN").c_str());
}
int os_open(const char *p, int f, int m) { return _wopen(wide(p).c_str(), f | _O_BINARY | _O_NOINHERIT, m & (_S_IREAD | _S_IWRITE)); }
int64_t os_lseek(int fd, int64_t o, int w) { return _lseeki64(fd, o, w); }
int os_fseek(FILE *f, int64_t o, int w) { return _fseeki64(f, o, w); }
int64_t os_ftell(FILE *f) { return _ftelli64(f); }
int os_mkdir(const char *p) { return _wmkdir(wide(p).c_str()); } int os_rmdir(const char *p) { return _wrmdir(wide(p).c_str()); }
int os_unlink(const char *p) { return DeleteFileW(wide(p).c_str()) ? 0 : fail(); }
int os_rename(const char *a, const char *b) {       // replaces b, as on other systems. A virus scanner may hold the file for a moment.
    std::wstring x = wide(a), y = wide(b);
    for (int i = 0;; i++) {
        if (MoveFileExW(x.c_str(), y.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 0;
        DWORD e = GetLastError(); if (i == 20 || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION)) { SetLastError(e); return fail(); }
        Sleep(10);
    }
}
struct Dir { HANDLE h; WIN32_FIND_DATAW d; bool more; };
void *os_opendir(const char *p) {
    Dir *d = new Dir(); std::wstring w = wide(p); if (w.empty()) w = L"."; d->h = FindFirstFileW((w + L"/*").c_str(), &d->d); d->more = true;
    if (d->h == INVALID_HANDLE_VALUE) { fail(); delete d; return nullptr; } return d;
}
bool os_readdir(void *v, std::string &n, int &dir) {
    Dir *d = (Dir *)v; if (!d->more) return false;
    n = utf8(d->d.cFileName); dir = (d->d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0; d->more = FindNextFileW(d->h, &d->d); return true;
}
void os_closedir(void *v) { Dir *d = (Dir *)v; FindClose(d->h); delete d; }
int64_t os_clock(int id) {
    FILETIME a, b, k, u; auto t = [](FILETIME f) { return (int64_t)((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime); };
    if (id == 0 || id == 5) { GetSystemTimePreciseAsFileTime(&a); return (t(a) - 116444736000000000) * 100; }
    if (id == 2 && GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) return (t(k) + t(u)) * 100;
    if (id == 3 && GetThreadTimes(GetCurrentThread(), &a, &b, &k, &u)) return (t(k) + t(u)) * 100;
    static int64_t f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return q.QuadPart; }(); LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return c.QuadPart / f * 1000000000 + c.QuadPart % f * 1000000000 / f;
}
bool os_gmtime(int64_t t, struct tm &o) { return !_gmtime64_s(&o, &t); }
bool os_localtime(int64_t t, struct tm &o) { return !_localtime64_s(&o, &t); }
int64_t os_timegm(struct tm &t) { return _mkgmtime64(&t); }
void os_sleep_ns(int64_t ns) {      // Sleep() alone rounds up to 15 ms
    if (ns <= 0) { SwitchToThread(); return; }
    static thread_local HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, 2 /* high resolution */, TIMER_ALL_ACCESS);
    LARGE_INTEGER d; d.QuadPart = -(ns + 99) / 100; if (h && SetWaitableTimer(h, &d, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(h, INFINITE); else Sleep((DWORD)((ns + 999999) / 1000000));
}
int os_memalign(void **p, size_t a, size_t n) {     // the game frees this with free(), which on Windows only fits malloc()
    if (a > 16) return EINVAL;
    *p = malloc(n ? n : 1); return *p ? 0 : ENOMEM;
}
void *os_pages(size_t n) { return VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }
void os_free_pages(void *p, size_t) { VirtualFree(p, 0, MEM_RELEASE); }
const uint8_t *os_map_file(const std::string &path, size_t &size) {
    HANDLE f = CreateFileW(wide(path.c_str()).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); if (f == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER n; void *p = nullptr;
    if (GetFileSizeEx(f, &n) && n.QuadPart) if (HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr)) { p = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0); CloseHandle(m); size = (size_t)n.QuadPart; }
    CloseHandle(f); return (const uint8_t *)p;
}
void os_unmap_file(const uint8_t *p, size_t) { UnmapViewOfFile(p); }
int os_cpus() { SYSTEM_INFO s; GetSystemInfo(&s); return (int)s.dwNumberOfProcessors; }
int64_t os_memory() { MEMORYSTATUSEX m; m.dwLength = sizeof m; return GlobalMemoryStatusEx(&m) ? (int64_t)m.ullTotalPhys : 0; }
int64_t os_free_disk(const char *p) { ULARGE_INTEGER n; return GetDiskFreeSpaceExW(wide(p).c_str(), &n, nullptr, nullptr) ? (int64_t)n.QuadPart : 0; }
uint64_t os_thread_id() { return GetCurrentThreadId(); }
void os_random(void *b, size_t n) { RtlGenRandom(b, (ULONG)n); }
void os_exit(int c) { fflush(nullptr); TerminateProcess(GetCurrentProcess(), (UINT)c); for (;;) Sleep(1000); }
#endif
