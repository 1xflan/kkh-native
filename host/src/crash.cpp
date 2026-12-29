#include "host.h"
#include <csignal>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
static LONG WINAPI on_crash(EXCEPTION_POINTERS *e) {
    static LONG once; if (InterlockedExchange(&once, 1)) return EXCEPTION_CONTINUE_SEARCH;
    auto &r = *e->ExceptionRecord; auto at = (uint64_t)r.ExceptionAddress;
    logf_("crash: exception %lx, address %llx, at program+0x%llx", r.ExceptionCode, r.NumberParameters > 1 ? (unsigned long long)r.ExceptionInformation[1] : 0ull, (unsigned long long)(at - (uint64_t)GetModuleHandleW(nullptr)));
    if (Cpu *c = kkh_current()) {        // the game's registers as of its last call
        for (int i = 0; i < 28; i += 4) logf_("  x%-2d %llx %llx %llx %llx", i, (unsigned long long)c->x[i], (unsigned long long)c->x[i + 1], (unsigned long long)c->x[i + 2], (unsigned long long)c->x[i + 3]);
        guest_backtrace(c);
    }
    TerminateProcess(GetCurrentProcess(), 139); return EXCEPTION_EXECUTE_HANDLER;
}
void crash_handler() { SetUnhandledExceptionFilter(on_crash); }
#else
#include <sys/ucontext.h>
#include <unistd.h>
static void on_crash(int sig, siginfo_t *si, void *u) {
    static int once; if (once++) _exit(139);
    signal(SIGALRM, SIG_DFL); alarm(5);       // never hang here, whatever is broken
#if defined(__aarch64__) && defined(__APPLE__)
    auto &r = ((ucontext_t *)u)->uc_mcontext->__ss; Cpu c{}; for (int i = 0; i < 29; i++) c.x[i] = r.__x[i];
    c.x[29] = __darwin_arm_thread_state64_get_fp(r); c.x[30] = __darwin_arm_thread_state64_get_lr(r); c.sp = __darwin_arm_thread_state64_get_sp(r); uint64_t o, pc = __darwin_arm_thread_state64_get_pc(r); const char *n = kkh_addr_name(pc, &o);
    logf_("crash: signal %d, address %p, at %s+0x%llx (%llx)", sig, si->si_addr, n ? n : "host", (unsigned long long)o, (unsigned long long)(n ? pc - kkh_base() : pc));
    for (int i = 0; i < 28; i += 4) logf_("  x%-2d %llx %llx %llx %llx", i, c.x[i], c.x[i + 1], c.x[i + 2], c.x[i + 3]);
    guest_backtrace(&c);
#else
    logf_("crash: signal %d", sig);
#endif
    _exit(139);
}
void crash_handler() {
    static char stack[65536]; stack_t st{}; st.ss_sp = stack; st.ss_size = sizeof stack; sigaltstack(&st, nullptr);
    struct sigaction a{}; a.sa_sigaction = on_crash; a.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_NODEFER; for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGABRT}) sigaction(s, &a, nullptr); signal(SIGPIPE, SIG_IGN);
}
#endif
