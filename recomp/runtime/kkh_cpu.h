/* Shared guest CPU state and the interface between host/ and a guest-code backend (recomp or direct).
   Guest memory is host memory: every guest pointer is an ordinary host pointer. */
#ifndef KKH_CPU_H
#define KKH_CPU_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifdef KKH_DLL                  /* the engine as engine.dll: exactly these are exported */
#define KKH_API __declspec(dllexport)
#else
#define KKH_API
#endif

typedef struct { uint64_t d[2]; } __attribute__((aligned(16))) KkhV;

typedef struct Cpu {
    uint64_t x[31];          /* x0..x30 */
    uint64_t sp;             /* offset 0xf8 */
    KkhV v[32];              /* offset 0x100 */
    uint32_t nzcv;           /* N=bit31 Z=30 C=29 V=28 */
    uint32_t fpcr;           /* must stay 0 (round to nearest, no flush to zero) */
    uint32_t fpsr;
    uint32_t unwinding;      /* 1 while a guest exception or longjmp travels up the host stack */
    uint64_t tpidr;          /* bionic TLS block; stack guard at tpidr+0x28 */
    uint64_t pc;             /* target of the current unwind */
    void *host;              /* free for host/ */
} Cpu;

/* A host function callable from guest code. Integer args x0..x7, FP v0..v7, more on the guest stack at sp. */
typedef void (*KkhHostFn)(Cpu *);

/* Runs guest code (or a KkhHostFn address) and returns when it returns. All registers in, all registers out. */
KKH_API void call_guest(Cpu *c, uint64_t addr);
KKH_API Cpu *kkh_current(void);      /* recomp only: the Cpu of this thread's innermost call_guest, for crash reports */

/* name -> address to store for an imported symbol: a KkhHostFn cast to uint64_t for functions, the object's
   address for data (__sF, SL_IID_*). Return 0 if unknown: calling it then stops with the symbol's name. */
typedef uint64_t (*KkhResolve)(void *user, const char *name, int is_func);

/* Loads the ELF image (whole .so file in memory), relocates it, does NOT run init_array.
   Returns the load bias (= address of vaddr 0) or 0 with a message in kkh_error(). Call once. */
KKH_API uint64_t kkh_load(const void *so, size_t size, KkhResolve resolve, void *user);
KKH_API const char *kkh_error(void);
KKH_API void kkh_run_init_array(Cpu *c);
KKH_API uint64_t kkh_sym(const char *name);             /* exported guest symbol -> address, 0 if absent */
KKH_API uint64_t kkh_base(void);
KKH_API const char *kkh_addr_name(uint64_t addr, uint64_t *off);  /* nearest exported symbol, for messages */

/* Called for anything the backend cannot execute (unknown instruction, bad branch target, missing import).
   Default prints and aborts. A handler must not return. */
extern KKH_API void (*kkh_fatal)(Cpu *c, uint64_t guest_addr, const char *what);

/* Built-in handlers that need backend knowledge; host/ should resolve these names to them. */
void kkh_sigsetjmp(Cpu *);  void kkh_siglongjmp(Cpu *);  void kkh_dl_iterate_phdr(Cpu *);
KKH_API uint64_t kkh_builtin(const char *name);         /* the three above by name, else 0 */
#ifdef __cplusplus
}
#endif
#endif
