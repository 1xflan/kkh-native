// pthread and semaphore shims. A bionic object holds a pointer to the host object, made on first use,
// because host types are larger than bionic's (Mac) or differ (Windows).
#include "host.h"
#include "os.h"
#include <atomic>
#include <cerrno>
#include <mutex>
#include <pthread.h>

GuestThread::GuestThread(size_t n) {
    stack = (char *)os_pages(n);
    cpu.sp = ((uint64_t)stack + n - 64) & ~15ull;
    tls[5] = 0x5bd1e995c3a50000ull;             // stack guard, bionic slot 5
    cpu.tpidr = (uint64_t)tls; cpu.host = this;
}
GuestThread::~GuestThread() {}
static thread_local GuestThread *t_self;
Cpu *thread_cpu() { if (!t_self) t_self = new GuestThread(); return &t_self->cpu; }

void guest_enter(Cpu *from, Cpu &n, std::vector<uint64_t> &stk, uint64_t fn) {
    if (!from) from = thread_cpu();
    uint64_t sp = (from->sp - 512) & ~15ull;        // below anything the interrupted frame may still use
    sp -= (stk.size() * 8 + 15) & ~15ull;
    for (size_t i = 0; i < stk.size(); i++) ((uint64_t *)sp)[i] = stk[i];
    n.sp = sp; n.tpidr = from->tpidr; n.fpcr = 0; n.host = from->host;
    call_guest(&n, fn);
}

struct GObj { int32_t state, pad; std::atomic<void *> p; };
template <class T, class Mk> static T *obj(GObj *g, Mk make) {
    void *p = g->p.load(std::memory_order_acquire);
    if (p) return (T *)p;
    T *n = make(g->state); void *want = nullptr;
    if (g->p.compare_exchange_strong(want, n)) return n;
    delete n; return (T *)want;
}
static pthread_mutex_t *mtx(GObj *g) {
    return obj<pthread_mutex_t>(g, [](int state) {      // type in bits 14-15: 0 normal, 1 recursive, 2 checking
        auto *m = new pthread_mutex_t; pthread_mutexattr_t a; pthread_mutexattr_init(&a);
        int t = (state >> 14) & 3; pthread_mutexattr_settype(&a, t == 1 ? PTHREAD_MUTEX_RECURSIVE : t == 2 ? PTHREAD_MUTEX_ERRORCHECK : PTHREAD_MUTEX_NORMAL);
        pthread_mutex_init(m, &a); pthread_mutexattr_destroy(&a); return m; });
}
static pthread_cond_t *cnd(GObj *g) { return obj<pthread_cond_t>(g, [](int) { auto *c = new pthread_cond_t; pthread_cond_init(c, nullptr); return c; }); }
static pthread_rwlock_t *rwl(GObj *g) { return obj<pthread_rwlock_t>(g, [](int) { auto *c = new pthread_rwlock_t; pthread_rwlock_init(c, nullptr); return c; }); }
struct Sem { pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; pthread_cond_t c = PTHREAD_COND_INITIALIZER; int n = 0; };
static Sem *sem(GObj *g) { return obj<Sem>(g, [](int v) { auto *s = new Sem; s->n = v; return s; }); }
#define R(x) linux_errno(x)

// ---- thread-specific data with guest destructors
static std::mutex g_key_lock; static int g_keys = 1; static uint64_t g_dtor[512];
static thread_local void *t_val[512];
static void run_dtors() {
    for (int pass = 0; pass < 4; pass++) {
        bool any = false;
        for (int k = 1; k < g_keys; k++) if (void *v = t_val[k]; v && g_dtor[k] > 1) { t_val[k] = nullptr; any = true; guest_call(nullptr, g_dtor[k], v); }
        if (!any) break;
    }
}
struct Start { uint64_t fn, arg; };
static void *thread_main(void *p) {
    Start s = *(Start *)p; delete (Start *)p;
    uint64_t r = guest_call(nullptr, s.fn, s.arg);
    run_dtors();
    GuestThread *g = t_self; t_self = nullptr;
    if (g) { os_free_pages(g->stack, 1 << 20); delete g; }
    return (void *)r;
}
static int create(uint64_t *out, int32_t *attr, uint64_t fn, uint64_t arg) {
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 4 << 20);    // the direct backend runs guest code on it
    if (attr && attr[0] == 1) pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t t; int r = pthread_create(&t, &a, thread_main, new Start{fn, arg}); pthread_attr_destroy(&a);
    if (!r) *out = (uint64_t)t;
    if (r) logf_("a thread could not be started: %d", r);
    return R(r);
}
static void h_once(Cpu *c) {        // 0 = never run, 1 = running, 2 = done, as on bionic
    auto *o = (std::atomic<int> *)c->x[0]; uint64_t fn = c->x[1]; int e = 0;
    if (o->load() != 2) {
        if (o->compare_exchange_strong(e, 1)) { guest_call(c, fn); o->store(2); } else while (o->load() != 2) os_sleep_ns(100000);
    }
    set_ret(c, 0);
}
struct GTs { int64_t s, ns; };

static const Import tab[] = {
    F(pthread_create, (uint64_t *t, int32_t *a, uint64_t fn, uint64_t arg)->int, return create(t, a, fn, arg);)
    F(pthread_join, (uint64_t t, void **r)->int, return R(pthread_join((pthread_t)t, r));)
    F(pthread_detach, (uint64_t t)->int, return R(pthread_detach((pthread_t)t));)
    F(pthread_self, ()->uint64_t, return (uint64_t)pthread_self();)
    F(pthread_equal, (uint64_t a, uint64_t b)->int, return a == b;)
    F(pthread_attr_init, (int32_t *a)->int, memset(a, 0, 56); return 0;) F(pthread_attr_destroy, (int32_t *)->int, return 0;)
    F(pthread_attr_setdetachstate, (int32_t *a, int s)->int, a[0] = s; return 0;)
    F(pthread_atfork, ()->int, return 0;)
    F(pthread_mutex_init, (GObj *m, const int64_t *a)->int, m->state = a ? (int)(*a & 3) << 14 : 0; m->p = nullptr; return 0;)
    F(pthread_mutex_destroy, (GObj *m)->int, if (auto *p = (pthread_mutex_t *)m->p.exchange(nullptr)) { pthread_mutex_destroy(p); delete p; } return 0;)
    F(pthread_mutex_lock, (GObj *m)->int, return R(pthread_mutex_lock(mtx(m)));)
    F(pthread_mutex_trylock, (GObj *m)->int, return R(pthread_mutex_trylock(mtx(m)));)
    F(pthread_mutex_unlock, (GObj *m)->int, return R(pthread_mutex_unlock(mtx(m)));)
    F(pthread_mutexattr_init, (int64_t *a)->int, *a = 0; return 0;) F(pthread_mutexattr_destroy, (int64_t *)->int, return 0;)
    F(pthread_mutexattr_settype, (int64_t *a, int t)->int, *a = t; return 0;)
    F(pthread_cond_init, (GObj *m, void *)->int, m->state = 0; m->p = nullptr; return 0;)
    F(pthread_cond_destroy, (GObj *m)->int, if (auto *p = (pthread_cond_t *)m->p.exchange(nullptr)) { pthread_cond_destroy(p); delete p; } return 0;)
    F(pthread_cond_signal, (GObj *m)->int, return R(pthread_cond_signal(cnd(m)));)
    F(pthread_cond_broadcast, (GObj *m)->int, return R(pthread_cond_broadcast(cnd(m)));)
    F(pthread_cond_wait, (GObj *m, GObj *l)->int, return R(pthread_cond_wait(cnd(m), mtx(l)));)
    F(pthread_cond_timedwait, (GObj *m, GObj *l, const GTs *t)->int, struct timespec ts; ts.tv_sec = t->s; ts.tv_nsec = (long)t->ns; return R(pthread_cond_timedwait(cnd(m), mtx(l), &ts));)
    F(pthread_rwlock_init, (GObj *m, void *)->int, m->state = 0; m->p = nullptr; return 0;)
    F(pthread_rwlock_destroy, (GObj *m)->int, if (auto *p = (pthread_rwlock_t *)m->p.exchange(nullptr)) { pthread_rwlock_destroy(p); delete p; } return 0;)
    F(pthread_rwlock_rdlock, (GObj *m)->int, return R(pthread_rwlock_rdlock(rwl(m)));)
    F(pthread_rwlock_wrlock, (GObj *m)->int, return R(pthread_rwlock_wrlock(rwl(m)));)
    F(pthread_rwlock_unlock, (GObj *m)->int, return R(pthread_rwlock_unlock(rwl(m)));)
    F(pthread_key_create, (int *k, uint64_t d)->int, std::lock_guard<std::mutex> l(g_key_lock); if (g_keys >= 512) return 11; *k = g_keys; g_dtor[g_keys++] = d; return 0;)
    F(pthread_key_delete, (int k)->int, if (k > 0 && k < 512) g_dtor[k] = 0; return 0;)
    F(pthread_getspecific, (int k)->void *, return k > 0 && k < 512 ? t_val[k] : nullptr;)
    F(pthread_setspecific, (int k, void *v)->int, if (k <= 0 || k >= 512) return 22; t_val[k] = v; return 0;)
    {"pthread_once", h_once},
    F(sched_yield, ()->int, os_sleep_ns(0); return 0;)
    F(sem_init, (GObj *s, int, unsigned v)->int, s->state = (int)v; s->p = nullptr; return 0;)
    F(sem_destroy, (GObj *s)->int, delete (Sem *)s->p.exchange(nullptr); return 0;)
    F(sem_post, (GObj *g)->int, Sem *s = sem(g); pthread_mutex_lock(&s->m); s->n++; pthread_cond_signal(&s->c); pthread_mutex_unlock(&s->m); return 0;)
    F(sem_wait, (GObj *g)->int, Sem *s = sem(g); pthread_mutex_lock(&s->m); while (!s->n) pthread_cond_wait(&s->c, &s->m); s->n--; pthread_mutex_unlock(&s->m); return 0;)
    F(sem_trywait, (GObj *g)->int, Sem *s = sem(g); pthread_mutex_lock(&s->m); bool ok = s->n > 0; if (ok) s->n--; pthread_mutex_unlock(&s->m); if (!ok) { guest_errno = 11; return -1; } return 0;)
};
IMPORTS(tab);
