// Operating system services used by the shared code. os_posix.cpp and os_windows.cpp implement them.
#pragma once
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
struct OsStat { uint64_t ino; uint32_t mode; int64_t size, mtime; };   // mode: Linux S_IF bits
int os_stat(const char *p, OsStat &s); int os_fstat(int fd, OsStat &s);
FILE *os_fopen(const char *p, const char *mode);
int os_open(const char *p, int flags, int mode); int64_t os_lseek(int fd, int64_t o, int w);
int os_fseek(FILE *f, int64_t o, int w); int64_t os_ftell(FILE *f);
int os_mkdir(const char *p); int os_rmdir(const char *p); int os_unlink(const char *p); int os_rename(const char *a, const char *b);
void *os_opendir(const char *p); bool os_readdir(void *d, std::string &name, int &is_dir); void os_closedir(void *d);
int64_t os_clock(int linux_id);             // nanoseconds
bool os_gmtime(int64_t t, struct tm &o); bool os_localtime(int64_t t, struct tm &o); int64_t os_timegm(struct tm &t);
void os_sleep_ns(int64_t ns);
int os_memalign(void **p, size_t align, size_t n);
void *os_pages(size_t n); void os_free_pages(void *p, size_t n);
const uint8_t *os_map_file(const std::string &path, size_t &size);   // read only
void os_unmap_file(const uint8_t *p, size_t size);
int os_cpus(); int64_t os_memory(); int64_t os_free_disk(const char *path); uint64_t os_thread_id();
void os_random(void *b, size_t n);
[[noreturn]] void os_exit(int code);
