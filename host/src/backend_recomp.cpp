// Runs the engine translated to C (../recomp). Its host functions are called directly, so an address is just the function.
#ifdef KKH_RECOMP
#include "host.h"
uint64_t guest_fn(KkhHostFn f, const char *) { return (uint64_t)(uintptr_t)f; }
void guest_backtrace(Cpu *c) {      // frame records of the game's own stack
    uint64_t lo = c->sp, fp = c->x[29], pc = c->x[30];
    for (int i = 0; i < 40; i++) {
        uint64_t o; const char *n = kkh_addr_name(pc, &o); logf_("  from %s+%llx", n ? n : "?", (unsigned long long)o);
        if ((fp & 15) || fp < lo || fp - lo > (1 << 20)) break;
        uint64_t *f = (uint64_t *)(uintptr_t)fp; if (f[0] <= fp) break; fp = f[0]; pc = f[1];
    }
}
#endif
