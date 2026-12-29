// Memory ordering of the operations the translator emits (../runtime/kkh_gen.h), between real threads.
// Each "relaxed" line is a control: the reordering must be seen there on a weakly ordered CPU, or the test proves nothing.
#include <atomic>
#include <cstdio>
#include <thread>
#define KKH_TEXT_HI 4
extern "C" {
#include "../runtime/kkh_gen.h"
}
static struct alignas(128) { u64 v, pad[15]; } X, Y; static u64 r1, r2; static std::atomic<long> go, done;
template <class A, class B, class Bad> static void lit(const char *n, long it, A a, B b, Bad bad) {
    long seen = 0; go = 0; done = 0;
    auto side = [&](auto f) { return [&, f] { for (long i = 1; i <= it; i++) { while (go.load() < i) {} f(); done++; } }; };
    std::thread t1(side(a)), t2(side(b));
    for (long i = 1; i <= it; i++) { X.v = Y.v = 0; go = i; while (done.load() < 2 * i) {} seen += bad(); }
    t1.join(); t2.join(); printf("%-46s %ld of %ld\n", n, seen, it);
}
#define A(x) ((u64)(uintptr_t)&(x).v)
int main() {
    const long N = 300000; auto sb = [] { return r1 == 0 && r2 == 0; }; auto mp = [] { return r1 == 1 && r2 == 0; };
    lit("store-load, relaxed (control)", N, [] { ST64(A(X), 1); BAR; r1 = LD64(A(Y)); }, [] { ST64(A(Y), 1); BAR; r2 = LD64(A(X)); }, sb);
    lit("store-load, dmb ish", N, [] { ST64(A(X), 1); FENCE(); r1 = LD64(A(Y)); }, [] { ST64(A(Y), 1); FENCE(); r2 = LD64(A(X)); }, sb);
    lit("store-load, stlr/ldar", N, [] { STL64(A(X), 1); r1 = LDA64(A(Y)); }, [] { STL64(A(Y), 1); r2 = LDA64(A(X)); }, sb);
    lit("message passing, relaxed (control)", N, [] { ST64(A(X), 1); BAR; ST64(A(Y), 1); }, [] { r1 = LD64(A(Y)); BAR; r2 = LD64(A(X)); }, mp);
    lit("message passing, stlr/ldar", N, [] { ST64(A(X), 1); STL64(A(Y), 1); }, [] { r1 = LDA64(A(Y)); r2 = LD64(A(X)); }, mp);
    lit("message passing, dmb ishst/ishld", N, [] { ST64(A(X), 1); FENCE_ST(); ST64(A(Y), 1); }, [] { r1 = LD64(A(Y)); FENCE_LD(); r2 = LD64(A(X)); }, mp);
    static struct alignas(8) { u32 a, b; u8 c; } n = {}; static u64 lock, prot; std::thread t[8];
    for (auto &x : t) x = std::thread([] { for (int i = 0; i < 200000; i++) {
        u32 o; do o = LDA32((u64)(uintptr_t)&n.a); while (!CAS32((u64)(uintptr_t)&n.a, o, o + 1));
        u8 c; do c = LDA8((u64)(uintptr_t)&n.c); while (!CAS8((u64)(uintptr_t)&n.c, c, (u8)(c + 1)));
        while (LDA64((u64)(uintptr_t)&lock) || !CAS64((u64)(uintptr_t)&lock, 0, 1)) BAR;
        prot++; STL64((u64)(uintptr_t)&lock, 0); } });
    for (auto &x : t) x.join();
    printf("counters %u %u %llu (expected 1600000 0 1600000)\n", n.a, n.c, (unsigned long long)prot);
}
