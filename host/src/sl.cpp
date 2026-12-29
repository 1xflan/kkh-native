// The parts of OpenSL ES the game uses: players for whole mp3 files, looping, mute and an "ended" callback.
#include "host.h"
#include "platform.h"
#include <atomic>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <unistd.h>
#include "os.h"

typedef std::vector<int16_t> Pcm; static const int RATE = 44100;
struct Player;
struct Itf { const uint64_t *vt; Player *p; };      // what the guest holds; vt must come first
struct Player {
    Itf obj, play, seek, vol; int kind;             // 0 engine, 1 output mix, 2 player
    std::shared_ptr<Pcm> pcm; std::atomic<bool> ready{false}, dead{false}, ended{false}; std::vector<uint8_t> file;
    size_t pos = 0; int state = 1; bool loop = false, mute = false; float gain = 1; uint64_t cb = 0, ctx = 0; uint32_t mask = 0;
};
static std::mutex g_lock; static std::vector<Player *> g_live; static bool g_paused;
static uint64_t v_obj[12], v_eng[16], v_play[12], v_seek[4], v_vol[8];

static void decode(Player *p) {
    auto out = std::make_shared<Pcm>();
    if (!plat_decode(p->file.data(), p->file.size(), RATE, *out)) logf_("a sound could not be decoded (%zu bytes)", p->file.size());
    std::vector<uint8_t>().swap(p->file);
    std::lock_guard<std::mutex> l(g_lock); p->pcm = out; p->ready = true;
    if (p->dead) delete p;
}
static std::atomic<int> g_peak; int sl_level() { return g_peak.exchange(0); }     // loudest sample since the last call
static std::atomic<int> g_gap; int sl_gap() { return g_gap.exchange(0); }        // longest wait in ms between two requests for sound: above about 60 it was heard as a break
void sl_mix(int16_t *out, int frames, int) {        // called by the sound system's thread
    static int64_t last; int64_t now = os_clock(1); if (last && (now - last) / 1000000 > g_gap) g_gap = (int)((now - last) / 1000000); last = now;
    memset(out, 0, (size_t)frames * 4); std::lock_guard<std::mutex> l(g_lock); if (g_paused) return;
    static std::vector<int> mix; mix.assign((size_t)frames * 2, 0);
    for (Player *p : g_live) {
        if (p->kind != 2 || p->state != 3 || !p->ready || p->ended) continue;
        size_t n = p->pcm->size() / 2; int g = p->mute ? 0 : (int)(p->gain * 256);
        for (int i = 0; i < frames; i++) {
            if (p->pos >= n) { if (p->loop && n) p->pos = 0; else { p->ended = true; break; } }
            mix[2 * i] += (*p->pcm)[2 * p->pos] * g >> 8; mix[2 * i + 1] += (*p->pcm)[2 * p->pos + 1] * g >> 8; p->pos++;
        }
    }
    for (int i = 0; i < frames * 2; i++) { int v = abs(mix[i]); if (v > g_peak) g_peak = v; }
    for (int i = 0; i < frames * 2; i++) out[i] = (int16_t)(mix[i] > 32767 ? 32767 : mix[i] < -32768 ? -32768 : mix[i]);
}
void sl_pause(bool on) { std::lock_guard<std::mutex> l(g_lock); g_paused = on; }
void sl_frame(Cpu *c) {
    std::vector<Player *> done;
    { std::lock_guard<std::mutex> l(g_lock); for (Player *p : g_live) if (p->ended.exchange(false)) { p->state = 2; done.push_back(p); } }
    for (Player *p : done) {
        bool live; { std::lock_guard<std::mutex> l(g_lock); live = false; for (Player *q : g_live) live |= q == p; }
        if (live && p->cb && (p->mask & 1)) guest_call(c, p->cb, &p->play, p->ctx, 1u);
    }
}

static void build() {
    static bool done; if (done) return; done = true;
    auto bad = guest_fn([](Cpu *c) { logf_("a sound function that is not provided"); set_ret(c, 12); }, "sl");
    for (auto [t, n] : {std::pair{v_obj, 12}, {v_eng, 16}, {v_play, 12}, {v_seek, 4}, {v_vol, 8}}) for (int i = 0; i < n; i++) t[i] = bad;
#define V(t, i, sig, ...) t[i] = guest_fn(wrap<+[] sig { __VA_ARGS__ }>, "sl")
    V(v_obj, 0, (Itf *, int)->int, return 0;); V(v_obj, 2, (Itf *, int *s)->int, *s = 2; return 0;);
    V(v_obj, 3, (Itf *i, const uint8_t *id, void **o)->int, Player *p = i->p; *o = id[0] == 1 ? &p->play : id[0] == 2 ? &p->play : id[0] == 3 ? &p->seek : id[0] == 4 ? &p->vol : nullptr; return *o ? 0 : 12;);
    V(v_obj, 6, (Itf *i)->void, Player *p = i->p; std::lock_guard<std::mutex> l(g_lock); for (size_t k = 0; k < g_live.size(); k++) if (g_live[k] == p) { g_live.erase(g_live.begin() + (long)k); break; } if (p->kind == 2 && !p->ready) p->dead = true; else delete p;);
    V(v_eng, 7, (Itf *, Itf **o, int, void *, void *)->int, Player *p = new Player{{v_obj}, {nullptr}, {nullptr}, {nullptr}, 1}; p->obj.p = p; *o = &p->obj; return 0;);
    V(v_eng, 2, (Itf *, Itf **o, void **src, void *, int, void *, void *)->int,
        auto *loc = (uint32_t *)src[0]; std::vector<uint8_t> data;
        if (loc[0] == 0x800007BC) {             // file descriptor, offset, length
            int fd = (int)loc[1]; int64_t off = *(int64_t *)(loc + 2); int64_t len = *(int64_t *)(loc + 4); data.resize((size_t)len);
            os_lseek(fd, off, 0); size_t got = 0; while (got < data.size()) { long n = (long)::read(fd, data.data() + got, (unsigned)(data.size() - got)); if (n <= 0) break; got += (size_t)n; } ::close(fd);
        } else { FILE *f = os_fopen(*(const char **)(loc + 2), "rb"); if (!f) return 11; uint8_t b[8192]; size_t n; while ((n = fread(b, 1, sizeof b, f))) data.insert(data.end(), b, b + n); fclose(f); }
        Player *p = new Player{{v_obj}, {v_play}, {v_seek}, {v_vol}, 2}; p->obj.p = p->play.p = p->seek.p = p->vol.p = p; p->file = std::move(data);
        { std::lock_guard<std::mutex> l(g_lock); g_live.push_back(p); } std::thread(decode, p).detach(); *o = &p->obj; return 0;);
    V(v_play, 0, (Itf *i, int s)->int, std::lock_guard<std::mutex> l(g_lock); i->p->state = s; if (s == 1) { i->p->pos = 0; i->p->ended = false; } return 0;);
    V(v_play, 1, (Itf *i, int *s)->int, std::lock_guard<std::mutex> l(g_lock); *s = i->p->state; return 0;);
    V(v_play, 2, (Itf *i, uint32_t *ms)->int, std::lock_guard<std::mutex> l(g_lock); *ms = i->p->ready ? (uint32_t)(i->p->pcm->size() / 2 * 1000 / RATE) : 0xffffffffu; return 0;);
    V(v_play, 3, (Itf *i, uint32_t *ms)->int, std::lock_guard<std::mutex> l(g_lock); *ms = (uint32_t)(i->p->pos * 1000 / RATE); return 0;);
    V(v_play, 4, (Itf *i, uint64_t cb, uint64_t ctx)->int, i->p->cb = cb; i->p->ctx = ctx; return 0;);
    V(v_play, 5, (Itf *i, uint32_t m)->int, i->p->mask = m; return 0;);
    V(v_seek, 0, (Itf *i, uint32_t ms, int)->int, std::lock_guard<std::mutex> l(g_lock); i->p->pos = (size_t)ms * RATE / 1000; return 0;);
    V(v_seek, 1, (Itf *i, int on, uint32_t, uint32_t)->int, i->p->loop = on; return 0;);
    V(v_seek, 2, (Itf *i, int *on, uint32_t *a, uint32_t *b)->int, *on = i->p->loop; if (a) *a = 0; if (b) *b = 0xffffffffu; return 0;);
    V(v_vol, 0, (Itf *i, int16_t mb)->int, float g = 1; for (int v = mb; v < 0; v += 600) g *= v <= -600 ? 0.5f : 1 - 0.5f * (float)-v / 600; i->p->gain = g; return 0;);
    V(v_vol, 1, (Itf *, int16_t *mb)->int, *mb = 0; return 0;); V(v_vol, 2, (Itf *, int16_t *mb)->int, *mb = 0; return 0;);
    V(v_vol, 3, (Itf *i, int on)->int, i->p->mute = on; return 0;); V(v_vol, 4, (Itf *i, int *on)->int, *on = i->p->mute; return 0;);
}
static int engine(Itf **o) { build(); Player *p = new Player{{v_obj}, {v_eng}, {nullptr}, {nullptr}, 0}; p->obj.p = p->play.p = p; *o = &p->obj; return 0; }
static const Import tab[] = {F(slCreateEngine, (Itf **o)->int, return engine(o);)};
IMPORTS(tab);
