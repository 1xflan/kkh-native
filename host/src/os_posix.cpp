#ifndef _WIN32
#include "os.h"
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <unistd.h>
static int out(int r, const struct stat &h, OsStat &s) {
    if (r) return r;
    s.ino = h.st_ino; s.mode = h.st_mode; s.size = h.st_size; s.mtime = h.st_mtime; return 0;
}
int os_stat(const char *p, OsStat &s) { struct stat h; int r = stat(p, &h); return out(r, h, s); }
int os_fstat(int fd, OsStat &s) { struct stat h; int r = fstat(fd, &h); return out(r, h, s); }
FILE *os_fopen(const char *p, const char *m) { return fopen(p, m); }
int os_open(const char *p, int f, int m) { return open(p, f | O_CLOEXEC, m); }
int64_t os_lseek(int fd, int64_t o, int w) { return lseek(fd, o, w); }
int os_fseek(FILE *f, int64_t o, int w) { return fseeko(f, o, w); }
int64_t os_ftell(FILE *f) { return ftello(f); }
int os_mkdir(const char *p) { return mkdir(p, 0755); } int os_rmdir(const char *p) { return rmdir(p); }
int os_unlink(const char *p) { return unlink(p); } int os_rename(const char *a, const char *b) { return rename(a, b); }
void *os_opendir(const char *p) { return opendir(p); }
bool os_readdir(void *d, std::string &n, int &dir) { dirent *e = readdir((DIR *)d); if (!e) return false; n = e->d_name; dir = e->d_type == DT_DIR; return true; }
void os_closedir(void *d) { closedir((DIR *)d); }
int64_t os_clock(int id) {
    clockid_t c = id == 0 || id == 5 ? CLOCK_REALTIME : id == 2 ? CLOCK_PROCESS_CPUTIME_ID : id == 3 ? CLOCK_THREAD_CPUTIME_ID : CLOCK_MONOTONIC;
    timespec t; clock_gettime(c, &t); return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
bool os_gmtime(int64_t t, struct tm &o) { time_t h = t; return gmtime_r(&h, &o); }
bool os_localtime(int64_t t, struct tm &o) { time_t h = t; return localtime_r(&h, &o); }
int64_t os_timegm(struct tm &t) { return timegm(&t); }
void os_sleep_ns(int64_t ns) { if (ns <= 0) { sched_yield(); return; } timespec t{(time_t)(ns / 1000000000), (long)(ns % 1000000000)}; nanosleep(&t, nullptr); }
int os_memalign(void **p, size_t a, size_t n) { return posix_memalign(p, a, n); }
void *os_pages(size_t n) { void *p = mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0); return p == MAP_FAILED ? nullptr : p; }
void os_free_pages(void *p, size_t n) { munmap(p, n); }
const uint8_t *os_map_file(const std::string &path, size_t &size) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC); if (fd < 0) return nullptr;
    struct stat h; if (fstat(fd, &h)) { close(fd); return nullptr; }
    void *p = mmap(nullptr, h.st_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd); size = h.st_size;
    return p == MAP_FAILED ? nullptr : (const uint8_t *)p;
}
void os_unmap_file(const uint8_t *p, size_t n) { munmap((void *)p, n); }
int os_cpus() { return (int)sysconf(_SC_NPROCESSORS_ONLN); }
int64_t os_memory() { return (int64_t)sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE); }
int64_t os_free_disk(const char *p) { struct statvfs s; return statvfs(p, &s) ? 0 : (int64_t)s.f_bavail * s.f_frsize; }
uint64_t os_thread_id() { uint64_t t; pthread_threadid_np(nullptr, &t); return t; }
void os_random(void *b, size_t n) { arc4random_buf(b, n); }
void os_exit(int c) { fflush(nullptr); _exit(c); }
#endif
