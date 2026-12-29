// What ../../host/src/backend_direct.cpp needs from the rest of host/, reduced for func_test.
#include "../../host/src/host.h"
#include <cstdarg>
#include <cstdio>
bool g_verbose = false;
void logf_(const char *f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr); }
static thread_local char t_stack[1 << 16]; static thread_local uint64_t t_tls[64];
void guest_enter(Cpu *from, Cpu &n, std::vector<uint64_t> &stk, uint64_t fn) { n.sp = from ? from->sp - 512 : (uint64_t)(t_stack + 60000) & ~15ull; n.tpidr = from ? from->tpidr : (uint64_t)t_tls; call_guest(&n, fn); }
Cpu *thread_cpu() { return nullptr; }
