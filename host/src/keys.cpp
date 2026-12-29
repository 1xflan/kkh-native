// The game only knows fingers. It is asked, at points all over the screen, what a finger there would touch; those are the
// same functions it uses for real touches, and asking changes nothing. What the game has no such function for is reached
// with the free pointer (W A S D), so nothing needs a mouse.
#include "keys.h"
#include "controls.h"
#include "game.h"
#include "host.h"
#include "os.h"
#include "video.h"
#include <algorithm>
#include <cmath>
#include <map>
struct Target { float x0, y0, x1, y1, x, y; int kind; uint64_t list = 0; };        // picture pixels; x, y is a point that surely hits
enum Kind { SCENE, HUD, POPUP, DIALOG, CHAT, LIST, PANEL, OURS, BUBBLE, TASK, NOTICE };       // NOTICE: the panel at the bottom right with a reward to collect or a call; BUBBLE: a sign over someone who wants to talk; TASK: a marker of the job at hand
static std::vector<Target> g_t; static std::vector<uint64_t> g_lists; static uint32_t g_noted; static int g_age;
static void lists(); static bool g_modal, g_shown, g_answers; static bool g_keys, g_front, g_quiet; static double g_look, g_cost; static float g_x, g_y; static Target g_on; static bool g_has;
static int g_beyond;      // -1 or 1: someone with news, or the job's next marker, is past the left or right edge
static bool g_held[256]; static double g_glide, g_last, g_down_at; static bool g_down, g_up_due;
static struct { bool on; float x0, y0, x1, y1; double at, len; } g_swipe;

static uint64_t rd(uint64_t a) { return *(uint64_t *)(uintptr_t)a; }
static uint32_t rd4(uint64_t a) { return *(uint32_t *)(uintptr_t)a; }
static float rf(uint64_t a) { return *(float *)(uintptr_t)a; }
static uint64_t fn(const char *n) { uint64_t f = kkh_sym(n); if (!f) logf_("keyboard: %s is not in the engine", n); return f; }

// picture pixels <-> the engine's own points, as AppTouchDown converts them
struct Space { float sx, sy, h; float ex(float x) const { return x * sx; } float ey(float y) const { return (h - y) * sy; } float px(float x) const { return x / sx; } float py(float y) const { return h - y / sy; } };
static Space space() {
    uint64_t b = kkh_base(); float a = rf(b + 0xaf0008), h = rf(b + 0x1c00d48), w = rf(b + 0x1c00d4c), k = 1;
    static uint64_t dev = fn("_Z15BlGetDeviceTypev"); if (dev && (uint32_t)guest_call(thread_cpu(), dev) <= 1) k = 2;
    return {a * rf(b + 0xaf000c) / w * k, a * rf(b + 0xaf0010) / h * k, h};
}
static const int NX = 80, NY = 45;
template <class F> static void probe(const Space &s, int kind, F ask) {      // ask(point) gives 0 or something that names the item
    struct Hit { int x0 = NX, y0 = NY, x1 = -1, y1 = -1; double sx = 0, sy = 0; std::vector<std::pair<int, int>> at; }; std::map<uint64_t, Hit> m;
    float cw = (float)g_game_w / NX, ch = (float)g_game_h / NY; alignas(16) float p[4]{};
    for (int j = 0; j < NY; j++) for (int i = 0; i < NX; i++) {
        p[0] = s.ex(((float)i + .5f) * cw); p[1] = s.ey(((float)j + .5f) * ch); uint64_t id = ask(p); if (!id) continue;
        Hit &h = m[id]; h.x0 = std::min(h.x0, i); h.x1 = std::max(h.x1, i); h.y0 = std::min(h.y0, j); h.y1 = std::max(h.y1, j); h.sx += i; h.sy += j; h.at.push_back({i, j});
    }
    for (auto &e : m) {     // the hit point nearest to the middle: items may cover each other
        Hit &h = e.second; double mx = h.sx / (double)h.at.size(), my = h.sy / (double)h.at.size(), best = 1e9; std::pair<int, int> b;
        for (auto &a : h.at) { double d = std::hypot(a.first - mx, a.second - my); if (d < best) { best = d; b = a; } }
        if (h.at.size() > (size_t)NX * NY * 6 / 10) continue;      // the whole screen is no item
        g_t.push_back({(float)h.x0 * cw, (float)h.y0 * ch, (float)(h.x1 + 1) * cw, (float)(h.y1 + 1) * ch, ((float)b.first + .5f) * cw, ((float)b.second + .5f) * ch, kind});
    }
}
static void rect(const Space &s, int kind, float x0, float y0, float x1, float y1) {      // engine points, y upwards
    Target t{s.px(std::min(x0, x1)), s.py(std::max(y0, y1)), s.px(std::max(x0, x1)), s.py(std::min(y0, y1)), 0, 0, kind}; t.x = (t.x0 + t.x1) / 2; t.y = (t.y0 + t.y1) / 2;
    if (t.x1 - t.x0 > 2 && t.y1 - t.y0 > 2 && t.x > 0 && t.y > 0 && t.x < (float)g_game_w && t.y < (float)g_game_h) g_t.push_back(t);
}
static bool dialog(const Space &s, Cpu *c) {        // Dialog_Manager::HandleTouchDown, without the pressing
    static uint64_t mgr = fn("_ZN7Central13DialogManagerEv"), frame = fn("_Z28Bl2DScene_GetNodeFrameByNameP9bl2DScenejP6blVec2j"); if (!mgr || !frame) return false;
    uint64_t d = guest_call(c, mgr), q = d ? rd(d + 0xd8) : 0; if (!q || rd4(d + 8)) return false;
    for (uint32_t i = 0; i < std::min(rd4(q + 0x1d60), 5u); i++) { uint64_t b = q + 0x1748 + i * 0x138; if (rd4(b)) { float x = rf(b + 0x128), y = rf(b + 0x12c), w = rf(b + 0x130), h = rf(b + 0x134); rect(s, DIALOG, x - w / 2, y - h, x + w / 2, y); } }
    float k = rf(rd(d + 0x28) + 0x6c8800);
    for (uint32_t i = 0; i < std::min(rd4(q + 0x1e88), 4u); i++) { alignas(16) float z[4]{}; uint64_t f = guest_call(c, frame, rd(d + 0x2a0), rd4(q + 0x1d9c + i * 0x48), (float *)z, 0u); if (f) { float x = rf(f + 0x14), y = rf(f + 0x18); rect(s, DIALOG, x, y - z[1] * k, x + z[0] * k, y); } }
    auto at = [&](uint64_t a) { rect(s, DIALOG, rf(a), rf(a + 4), rf(a + 8), rf(a + 12)); };
    if (rd4(q + 0x6ac) & 255) at(d + 0x1a8);
    if (rd4(q + 0x6ec) & 255) at(d + 0x1b8);
    if (rd(q + 0x6a0)) at(d + 0x1c8);
    if (rd4(q + 0x7e0) & 255) { float x = rf(q + 0x860), y = rf(q + 0x864), w = rf(q + 0x868), h = rf(rd(d + 0xf8) + 0x10); rect(s, DIALOG, x - w / 2, y - h, x + w / 2, y); }
    if (rd4(q + 0x1ed0)) at(d + 0x198);
    return true;
}
static void list(Cpu *c, const Space &s); static std::vector<uint64_t> g_hold; static bool g_scene;        // a scene plays by itself or waits for a tap anywhere
static bool bar(const Target &t) { return t.kind == POPUP && t.y > (float)g_game_h * .87f; }      // the toolbar's round buttons
static void scan() {
    g_t.clear(); g_modal = g_answers = g_scene = false; g_beyond = 0; uint64_t st = rd(kkh_base() + 0x1c00d68); if (!st || rd4(st) < 0x1c) return;
    int64_t t0 = os_clock(1); Cpu *c = thread_cpu(); Space s = space(); uint64_t sm = st + 8, ui = rd(sm + 0x6c9608);
#define FN(v, n) static uint64_t v = fn(n)
    FN(lock, "_Z12BlMutex_LockPv"); FN(unlock, "_Z14BlMutex_UnlockPv"); FN(subs, "_Z23L_Subs_ButtonUnderTouchP11SSubManagerRK6blVec2"); FN(popup, "_Z30L_PopupWindow_ButtonUnderTouchP12SPopupWindowRK6blVec2");
    FN(scene, "_Z31L_SceneManager_ButtonUnderTouchP13SSceneManagerRK6blVec2"); FN(hud, "_Z29L_HudManager_ButtonUnderTouchRK6blVec2"); FN(who, "_Z34L_SceneManager_SceneCharUnderTouchP13SSceneManagerRK6blVec2");
    FN(story, "_Z31L_StoryManager_ButtonUnderTouchP13SStoryManagerRK6blVec2"); FN(match, "_Z29L_MatchMaker_ButtonUnderTouchP11SMatchMakerRK6blVec2"); FN(overlay, "_Z25MatchMaker_OverlayVisibleP11SMatchMaker"); FN(storyup, "_Z25StoryManager_PopupVisibleP13SStoryManager");
    FN(chatb, "_Z25L_ChatUI_ButtonUnderTouchP7SChatUIRK6blVec2PP14SChatUIElement"); FN(chato, "_Z28L_ChatUI_GetOptionUnderTouchP7SChatUIRK6blVec2PP14SChatUIElement"); FN(hunt, "_Z29L_SceneManager_HuntUnderTouchP13SSceneManagerRK6blVec2");
    FN(reward, "_Z35RewardManager_SceneRewardUnderTouchP13SSceneManagerRK6blVec2"); FN(trophy, "_Z31L_SceneManager_TrophyUnderTouchP13SSceneManagerRK6blVec2"); FN(todo, "_Z22L_Todo_EntryUnderTouchP9STodoListRK6blVec2"); FN(store, "_Z34L_CustomizeStorage_GetTouchedIndexP13SSceneManagerRK6blVec2");
    FN(anchor, "_Z20BlLayoutRectToAnchorRK6blVec2S1_10bl2DAnchorR6blRect");
    uint64_t mx = rd(sm + 0x9027b0); if (lock && mx) guest_call(c, lock, mx);
    auto ask1 = [&](uint64_t f, int kind) { if (f) probe(s, kind, [&](float *p) { return guest_call(c, f, p); }); };
    auto ask = [&](uint64_t f, uint64_t self, int kind) { if (f && self) probe(s, kind, [&](float *p) { return guest_call(c, f, self, p); }); };
    auto yes = [&](uint64_t f, uint64_t self) { return f && (uint32_t)guest_call(c, f, self); };
    auto done = [&] { if (std::all_of(g_t.begin(), g_t.end(), bar)) return false; g_t.erase(std::remove_if(g_t.begin(), g_t.end(), bar), g_t.end()); g_modal = true; return true; };      // the toolbar alone leaves the street in reach
    [&] {
        if (dialog(s, c) && done()) return;
        ask(subs, sm + 0x38a3cb8, POPUP); if (done()) return;
        if (rd4(sm + 0x80e3b0 + 0x194)) { ask(popup, sm + 0x80e3b0, POPUP); if (!std::all_of(g_t.begin(), g_t.end(), bar)) list(c, s); if (done()) return; }
        if (yes(storyup, sm + 0x38a5970)) { ask(story, sm + 0x38a5970, POPUP); if (done()) return; }
        if (yes(overlay, sm + 0x3bbc1f0)) { ask(match, sm + 0x3bbc1f0, POPUP); if (done()) return; }
        FN(hudm, "_ZN7Central10HudManagerEv"); FN(bus, "_Z30L_HudManager_TouchTravelCancelRK6blVec2"); FN(show, "_Z31L_HudManager_TouchRealityCancelRK6blVec2");
        if (uint64_t h = hudm ? guest_call(c, hudm) : 0) {      // the travel menu and the TV show menu
            if (rd4(h + 0xe70)) { list(c, s); ask1(bus, DIALOG); if (done()) return; }
            if (rd4(h + 0x1710)) { list(c, s); ask1(show, DIALOG); if (done()) return; }
        }
        if (ui) {
            alignas(16) uint64_t out[2]{}; auto chat = [&](uint64_t f) { if (f) probe(s, CHAT, [&](float *p) { out[0] = 0; uint64_t r = guest_call(c, f, ui + 0x90, p, (uint64_t *)out); return r ? r * 31 + out[0] : 0; }); };
            FN(active, "_Z20ChatUI_HasActiveChatP7SChatUI"); FN(tasks, "_Z19UI_GetTaskUIManagerPv");
            std::vector<Target> before; before.swap(g_t); if (yes(active, ui + 0x90) || !active) { chat(chato); if (g_t.empty()) chat(chatb); } g_answers = !g_t.empty(); if (g_answers) return; g_t.swap(before);
            size_t from = g_t.size(); chat(chatb); for (; from < g_t.size(); from++) { Target &t = g_t[from]; alignas(16) float p[4]{s.ex(t.x), s.ey(t.y)}; out[0] = 0; guest_call(c, chatb, ui + 0x90, p, (uint64_t *)out); t.kind = BUBBLE; t.list = out[0] ? rd4(out[0] + 0x8cc) : 0; if (!g_quiet) LOG("  sign %d at %.3f %.3f", (int)t.list, t.x / (float)g_game_w, t.y / (float)g_game_h); }
            bool news = std::any_of(g_t.begin(), g_t.end(), [](const Target &t) { return (t.kind == BUBBLE && t.list == 1) || t.kind == NOTICE; }); int task = 0; auto side = [&](float x0, float x1) { float x = s.px((x0 + x1) / 2); return x < 0 ? -1 : x > (float)g_game_w ? 1 : 0; };
            for (uint64_t e = rd(rd(ui + 0x90 + 0x30) + 8), n = 0; e && n < 64 && !news && !g_beyond; e = rd(e + 0x5880), n++) if (rd4(e + 0x8cc) == 1 && rd4(e + 0x5840) == 1) g_beyond = side(rf(e), rf(e + 8));
            if (uint64_t m = tasks ? guest_call(c, tasks, ui) : 0) for (uint32_t i = 0; i < std::min(rd4(m + 0x20034), 256u); i++) {
                uint64_t e = m + i * 0x200, d = rd(e); uint32_t how = d ? rd4(d + 0x31c) : 0; if (!g_quiet) LOG("  task %d: state %d, %d, %d at %.1f %.1f, %.1f %.1f to %.1f %.1f", i, how, rd4(e + 8), rd4(e + 0x68), rf(e + 0x20), rf(e + 0x24), rf(e + 0x2c), rf(e + 0x30), rf(e + 0x34), rf(e + 0x38));
                if (how && how != 3 && !rd4(e + 0x68) && !task) task = side(rf(e + 0x20) + rf(e + 0x2c), rf(e + 0x20) + rf(e + 0x34));
                if (how && how != 3 && !rd4(e + 0x68)) rect(s, TASK, rf(e + 0x20) + rf(e + 0x2c), rf(e + 0x24) + rf(e + 0x30), rf(e + 0x20) + rf(e + 0x34), rf(e + 0x24) + rf(e + 0x38));
            }
            if (!g_beyond && !news && std::none_of(g_t.begin(), g_t.end(), [](const Target &t) { return t.kind == TASK; })) g_beyond = task;     // the speech bubble only while there is no answer to give; the game ignores the rest until then
        }
        FN(menu, "_Z24HudManager_MenuIsVisiblev"); bool shown = !menu || (uint32_t)guest_call(c, menu); FN(place, "_Z30SceneManager_IsInLocationSceneP13SSceneManager"); g_scene = !shown && (!place || yes(place, sm)); if (!g_quiet) LOG("  toolbar %s", shown ? "shown" : "hidden");
        ask1(hud, HUD); uint64_t panel = hudm ? kkh_base() + 0x36f89c : 0;      // which part of the bottom of the screen a point is in (a nameless part of HudManager_TouchDown); 1: a ringing phone
        if (uint64_t h = hudm ? guest_call(c, hudm) : 0; h && rd4(h + 0x228) == 3 && rd4(h + 0x408) == 2 && !rd4(h + 0x4c4)) probe(s, NOTICE, [&](float *p) { return (uint64_t)((uint32_t)guest_call(c, panel, p) == 1); });
        FN(node, "_Z28Bl2DScene_GetNodeFrameByNameP9bl2DScenejP6blVec2j"); uint64_t note = sm + 0x80e3b0, area = 0;
        if (node && rd(note + 0x78) && rd4(note + 0xa30) == 4 && rd4(note + 0xa34) == 4) area = guest_call(c, node, rd(note + 0x78), (uint64_t)0xc172c50a, (uint64_t)0, (uint64_t)0);
        if (area) shown = g_scene = false;
        if (std::any_of(g_t.begin(), g_t.end(), [](const Target &t) { return (t.kind == BUBBLE && t.list == 1) || t.kind == TASK || t.kind == NOTICE; })) g_scene = false;      // the first talk comes before there is a toolbar
        if (!shown) g_t.erase(std::remove_if(g_t.begin(), g_t.end(), [](const Target &t) { return t.y > (float)g_game_h * .87f; }), g_t.end());
        if (area) { float x = rf(area + 0x14), y = rf(area + 0x18), w = rf(area + 4) * 5, h = rf(area + 0x10) * 5; rect(s, NOTICE, x, y + h * .32f, x + w * .97f, std::max(y + h, s.ey((float)g_game_h) + 4)); }      // the panel over the toolbar with a reward to collect
        ask(scene, sm, SCENE); { size_t from = g_t.size(); ask(who, sm, SCENE); float H = (float)g_game_h; for (; from < g_t.size(); from++) { Target &t = g_t[from]; t.list = 2; t.y0 = std::max(t.y0, H * .1f); t.y1 = std::min(t.y1, H * .86f); t.y = std::clamp(t.y, t.y0 + 4, t.y1 - 4); } }      // people: their feet reach under the toolbar
        ask(hunt, sm, SCENE); ask(reward, sm, SCENE); ask(trophy, sm, SCENE);
        if (store) probe(s, LIST, [&](float *p) { uint32_t r = (uint32_t)guest_call(c, store, sm, p); return (uint64_t)(r == 0xffffffff ? 0 : r); });
        if (uint64_t l = ui && shown ? rd(ui + 0xa16a60) : 0; l && rd4(l + 0x7dbe4)) {        // the list of things to do
            ask(todo, l, LIST);
            if (anchor) for (uint32_t i = 0; i < std::min(rd4(l + 0x77c44), 130u); i++) { alignas(16) float r[4]{}; uint64_t e = l + 0xf00 + i * 0xef8; guest_call(c, anchor, e, e + 0x18, 0u, (float *)r); rect(s, LIST, r[0], r[1], r[2], r[3]); }
        }
        list(c, s);
        ask(match, sm + 0x3bbc1f0, SCENE); ask(story, sm + 0x38a5970, SCENE);
    }();
    if (unlock && mx) guest_call(c, unlock, mx);
    if (float a, b, d, e; controls_button_rect(a, b, d, e)) { float W = (float)g_game_w, H = (float)g_game_h; g_t.push_back({a * W, b * H, d * W, e * H, (a + d) / 2 * W, (b + e) / 2 * H, OURS}); }
    float near = (float)g_game_h * .02f; std::vector<Target> u; for (auto &t : g_t) { bool same = false; for (auto &o : u) same |= std::fabs(o.x - t.x) < near && std::fabs(o.y - t.y) < near; if (!same) u.push_back(t); } g_t.swap(u);
    std::sort(g_t.begin(), g_t.end(), [](const Target &a, const Target &b) { int p = (int)(a.y * 12) / g_game_h, q = (int)(b.y * 12) / g_game_h; return p != q ? p < q : a.x < b.x; });
    g_cost = (double)(os_clock(1) - t0) / 1e9; if (g_quiet) return;
    LOG("keyboard: %d items on page %x%s, %.1f ms", (int)g_t.size(), rd4(sm + 0x4c24b0), g_modal ? " (in front)" : "", g_cost * 1e3);
    if (g_verbose) for (auto &t : g_t) LOG("  kind %d at %.3f %.3f size %.3f %.3f", t.kind, t.x / (float)g_game_w, t.y / (float)g_game_h, (t.x1 - t.x0) / (float)g_game_w, (t.y1 - t.y0) / (float)g_game_h);
}
static void list(Cpu *c, const Space &s) {       // the visible rows or columns of every list on screen
    static uint64_t v = fn("_Z34L_BlScrollArea_SelectionUnderTouchP12blScrollAreaRK6blVec2"), h = fn("_Z44L_BlScrollArea_SelectionUnderTouchHorizontalP12blScrollAreaRK6blVec2"); if (!v || !h) return;
    static uint64_t hold = fn("_Z31L_StoryManager_MainScrollAreaCbPvP12blScrollAreaj") ; g_hold.clear(); for (uint64_t a : g_lists) if (hold && rd(a + 0x850) == hold) g_hold.push_back(a);
    for (uint64_t a : g_lists) {
        float x0 = rf(a + 0x10), y0 = rf(a + 0x14), x1 = rf(a + 0x18), y1 = rf(a + 0x1c); uint32_t n = rd4(a + 0x20); if (!n || !(x1 > x0) || !(y1 > y0)) continue;
        if (!g_quiet) LOG("  list %llx: %u entries of %.0f, across %d, at %.0f %.0f to %.0f %.0f", (unsigned long long)a, n, rf(a + 0x24), (int)rd4(a + 0x860), x0, y0, x1, y1);
        uint64_t f = rd4(a + 0x860) ? h : v; float wide = (x1 - x0) / std::max(rf(a + 0x24), 1.f); bool grid = f == v && wide > 2.4f && wide < 4.2f;      // clothes come three to a row
        if (hold && rd(a + 0x850) == hold) continue;     // only holds other lists, as in Stories
        size_t from = g_t.size();
        probe(s, PANEL, [&](float *p) { for (uint64_t b : g_hold) if (p[1] < rf(b + 0x14) || p[1] > rf(b + 0x1c)) return (uint64_t)0; uint32_t r = (uint32_t)guest_call(c, f, a, p); return r == 0xffffffff ? (uint64_t)0 : grid ? (uint64_t)r * 3 + 1 + (uint64_t)std::clamp((p[0] - x0) / (x1 - x0) * 3, 0.f, 2.f) : (uint64_t)r + 1; });
        for (; from < g_t.size(); from++) g_t[from].list = a;
    }
}
static bool front() { return g_modal || g_answers; }
// Lists shown in the last frames: tools/patch_apk.py makes the engine write down each one it updates, 32 at most.
static void lists() {
    uint64_t r = kkh_base() + 0x1e4bd80; uint32_t n = rd4(r), k = std::min(n - g_noted, 32u); std::vector<uint64_t> l; g_noted = n;
    for (uint32_t i = n - k; i != n; i++) { uint64_t a = rd(r + 8 + (i & 31) * 8); if (a && std::find(l.begin(), l.end(), a) == l.end()) l.push_back(a); }
    if (!l.empty() || ++g_age > 3) { g_lists.swap(l); g_age = 0; }
}
static void go(const Target &t) { g_on = t; g_has = true; g_x = t.x; g_y = t.y; g_shown = true; LOG("keyboard: on %d %.3f %.3f", t.kind, t.x / (float)g_game_w, t.y / (float)g_game_h); }
static const Target *under() {       // of those that cover each other, the smallest
    const Target *b = nullptr; float best = 1e18f; for (auto &t : g_t) if (g_x >= t.x0 && g_x <= t.x1 && g_y >= t.y0 && g_y <= t.y1) if (float a = (t.x1 - t.x0) * (t.y1 - t.y0); a < best) { best = a; b = &t; } return b;
}
static double g_back = -9; static int g_lost;
// Signs that only gave a message, such as a locked door: Enter alone doesn't go back to them, until the scene moves or changes
static std::vector<std::pair<float, float>> g_dead; static bool g_try;
static bool dead(const Target &t) { return t.kind == SCENE && std::any_of(g_dead.begin(), g_dead.end(), [&](auto &d) { return std::hypot(t.x - d.first, t.y - d.second) < 40; }); }
static const Target *first() {      // where to begin: an answer, else a list's first row, else the lowest button in front, else the one nearest the middle, signs before people and furniture
    const Target *b = nullptr; float best = 1e9f; uint64_t st = rd(kkh_base() + 0x1c00d68); bool create = !g_modal && st && rd4(st + 8 + 0x4c24b0) == 0xc33511d8;      // a new career: START, the widest
    for (auto &t : g_t) { float v = create ? t.x0 - t.x1 : t.kind == CHAT ? t.y - 1e6f : g_modal ? t.kind == PANEL ? t.y + t.x * .01f - 1e5f : t.kind == DIALOG && g_last < g_back + 1.5 ? t.x : -t.y - t.x * .01f + (bar(t) ? 1e5f : 0) : t.kind == PANEL ? t.y + t.x * .01f - 1e5f : std::hypot(t.x - (float)g_game_w / 2, t.y - (float)g_game_h / 2) + (t.y < (float)g_game_h * .08f || (t.kind == SCENE && (t.list == 2 || t.y1 - t.y0 > (float)g_game_h * .3f)) ? (float)g_game_w : t.kind == HUD || t.kind == POPUP ? (float)g_game_w / 2 : t.kind == LIST && t.x < (float)g_game_w * .35f ? (float)g_game_w : 0) - (t.kind == NOTICE ? 4e4f : t.kind == TASK ? 2e4f : t.kind == BUBBLE && t.list == 1 ? 3e4f : 0);      // the counters along the top last, news and the job at hand first
        if (dead(t)) v += 1e6f;
        if (v < best) { best = v; b = &t; } }
    return b;
}
static void swipe(float dx, float dy, double now) {     // dx, dy in parts of the picture's height
    if (g_down || g_swipe.on) return; float H = (float)g_game_h, W = (float)g_game_w, x = g_shown ? g_x : W / 2, y = g_shown ? g_y : H / 2;
    if (dx != 0 && std::none_of(g_t.begin(), g_t.end(), [](const Target &t) { return t.kind == PANEL; }))      // the scene: take hold of it where there is nothing to press
        for (float v : {.75f, .6f, .45f, .3f}) { x = W / 2 - dx * H / 2; y = v * H; if (std::none_of(g_t.begin(), g_t.end(), [&](const Target &t) { return x > t.x0 && x < t.x1 && y > t.y0 && y < t.y1; })) break; }
    x = std::clamp(x, W * .08f, W * .92f); y = std::clamp(y, H * .12f, H * .88f); if (x + dx * H < 0) x = -dx * H + 4; if (x + dx * H > W) x = W - dx * H - 4; if (y + dy * H < 0) y = -dy * H + 4; if (y + dy * H > H) y = H - dy * H - 4;
    g_dead.clear(); LOG("keyboard: swipe %.2f %.2f at %.2f %.2f", dx, dy, x / W, y / H);
    g_swipe = {true, x, y, x + dx * H, y + dy * H, now, .24}; app_touch(0, x, y);
}
static bool more(uint64_t a, int dir, bool across) {       // can this list still scroll that way?
    if ((rd4(a + 0x860) != 0) != across) return false; float at = rf(a + 4), all = rd4(a + 0x28) == 1 ? 0 : (float)rd4(a + 0x20) * rf(a + 0x24);
    if (rd4(a + 0x28) == 1) for (uint32_t i = 0; i < std::min(rd4(a + 0x20), 512u); i++) all += (float)rd4(a + 0x2c + i * 4);
    return dir < 0 ? std::fabs(at) > 4 : all - std::fabs(at) > (across ? rf(a + 0x18) - rf(a + 0x10) : rf(a + 0x1c) - rf(a + 0x14)) + 4;
}
static void jump(int dx, int dy, double now) {
    scan(); if (!g_shown) { if (const Target *t = first()) go(*t); else { g_x = (float)g_game_w / 2; g_y = (float)g_game_h / 2; g_shown = true; g_has = false; } return; }
    const Target *b = nullptr; float best = 1e9f;
    for (auto &t : g_t) { float ax = t.x - g_x, ay = t.y - g_y, on = ax * (float)dx + ay * (float)dy, off = std::fabs(dx ? ay : ax); if (on < 10 || on < off * .3f) continue; float v = std::hypot(on, off * 3) + (off > on ? (float)g_game_w : 0);      // the way the arrow points first, corners after
        if (v < best) { best = v; b = &t; } }
    if (const Target *o = under(); o && o->kind == PANEL && more(o->list, dx + dy, dx != 0)) {      // a row or card that is cut off: scroll by one, so the frame stays on whole ones
        float w = o->x1 - o->x0, h = o->y1 - o->y0;
        if (!b || b->list != o->list || (dy ? b->y1 - b->y0 < h * .9f : b->x1 - b->x0 < w * .9f)) { swipe(-(float)dx * w / (float)g_game_h, -(float)dy * h / (float)g_game_h, now); return; }
    }
    if (const Target *o = under(); o && o->kind == PANEL && dy) for (uint64_t a : g_hold)      // rows of cards in a long page: bring the next row in
        if (more(a, dy, false) && (!b || b->list == 0 || b->y1 - b->y0 < (o->y1 - o->y0) * .9f)) { float h = std::min(rf(a + 0x24) / space().sy / (float)g_game_h, .7f); swipe(0, -(float)dy * h, now); return; }
    if (b) { go(*b); return; }
    for (auto &t : g_t) if (t.kind == PANEL && ((g_x >= t.x0 && g_x <= t.x1) || dx)) { swipe(-(float)dx * .4f, -(float)dy * .3f, now); return; }      // the end of what shows: scroll
    if (dx && !g_modal) { swipe(-(float)dx * .7f, 0, now); return; }        // nothing further that way: look around the scene
    if (under()) return;
    float H = (float)g_game_h; g_x = std::clamp(g_x + (float)dx * H * .08f, 0.f, (float)g_game_w - 1); g_y = std::clamp(g_y + (float)dy * H * .08f, 0.f, H - 1); const Target *u = under(); g_has = u; if (u) g_on = *u;
}
static std::vector<uint64_t> g_mark; static bool g_moved;       // the lists on screen at the last press; the player has moved since
static void press(double now) { if (g_down || g_swipe.on) return; if (const Target *t = under(); t && t->kind == OURS) { keys_mouse(); controls_show(now); return; } g_mark = g_lists; g_moved = false; { const Target *t = under(); g_try = t && t->kind == SCENE && t->list != 2; } g_down = true; g_up_due = false; g_down_at = now; app_touch(0, g_x, g_y); g_look = now + .3; }
// The phone's menu when it is open: its top button, and the arrow that closes it.
static std::pair<const Target *, const Target *> phone() {
    const Target *top = nullptr, *arrow = nullptr; int n = 0; float h = (float)g_game_h;
    for (auto &q : g_t) if (q.kind == HUD && q.y > h * .87f) for (auto &t : g_t) if (t.kind == HUD && t.y > h * .4f && t.y < h * .87f && std::fabs(q.x - t.x) < 12) { n++; arrow = &q; if (!top || t.y < top->y) top = &t; }
    return n > 1 ? std::make_pair(top, arrow) : std::pair<const Target *, const Target *>{};
}
void keys_event(const Event &e, double now) {
    int k = controls_key(e.key); if (k <= 0 || k > 255) return; bool down = e.t == Event::KEY, again = down && g_held[k]; g_held[k] = down;
    if (down && ((k >= K_LEFT && k <= K_DOWN) || k == K_TAB)) g_moved = true;
    if (!down) { if ((k == K_ENTER || k == ' ') && g_down) g_up_due = true; return; }
    bool shift = g_held[K_SHIFT]; g_keys = true;
    switch (k) {
    case K_LEFT: if (shift) swipe(.7f, 0, now); else jump(-1, 0, now); return;
    case K_RIGHT: if (shift) swipe(-.7f, 0, now); else jump(1, 0, now); return;
    case K_UP: if (shift) swipe(0, .45f, now); else jump(0, -1, now); return;
    case K_DOWN: if (shift) swipe(0, -.45f, now); else jump(0, 1, now); return;
    case 'Q': swipe(.7f, 0, now); return;
    case 'E': swipe(-.7f, 0, now); return;
    case K_PAGEUP: swipe(0, .45f, now); return;
    case K_PAGEDOWN: swipe(0, -.45f, now); return;
    }
    if (again) return;
    if (k == K_ENTER || k == ' ') {
        scan(); const Target *u = g_shown ? under() : nullptr; if (u && g_answers && u->kind != CHAT && g_x != g_on.x) u = nullptr;
        if (g_scene && !g_shown) { g_x = (float)g_game_w / 2; g_y = (float)g_game_h / 2; press(now); return; }
        if (g_shown && (u || !front())) { press(now); return; }
        size_t n = g_answers ? (size_t)std::count_if(g_t.begin(), g_t.end(), [](const Target &t) { return t.kind == CHAT; }) : g_t.size();
        if (const Target *t = first()) { go(*t); if (n == 1) press(now); }      // one thing to press: no need to choose it first
        else if (g_shown) press(now); else { g_x = (float)g_game_w / 2; g_y = (float)g_game_h / 2; g_shown = true; g_has = false; }
    } else if (k == K_TAB) {
        scan(); if (g_t.empty()) return; int n = (int)g_t.size(), i = shift ? 0 : -1; if (g_shown) for (int j = 0; j < n; j++) if (std::fabs(g_t[(size_t)j].x - g_x) < 12 && std::fabs(g_t[(size_t)j].y - g_y) < 12) i = j;
        go(g_t[(size_t)((i + (shift ? n - 1 : 1)) % n)]);
    } else if (k >= '1' && k <= '9') {       // answers and buttons in front, counted from the top left
        scan(); std::vector<Target> l; for (auto &t : g_t) if (t.kind == CHAT) l.push_back(t); if (l.empty() && g_modal) l = g_t;
        if (l.empty()) for (auto &t : g_t) if ((t.kind == POPUP || t.kind == HUD) && t.y > (float)g_game_h * .87f && t.x > (float)g_game_w * .55f) l.push_back(t);      // the toolbar
        if ((size_t)(k - '1') < l.size()) { go(l[(size_t)(k - '1')]); press(now); g_up_due = true; }
    } else if (k == K_ESC || k == K_BACKSPACE) { scan(); if (auto [top, arrow] = phone(); top) { go(*arrow); press(now); g_up_due = true; return; } g_back = now; g_mark = g_lists; g_moved = false; app_back(); }
    else if (k == 'F') plat_fullscreen();
    else if (k == 'H') { keys_mouse(); controls_show(now); }
}
// The game's own settings are open, with no dialog over them, and have finished sliding in
static bool settings(double now) {
    static double since; uint64_t st = rd(kkh_base() + 0x1c00d68); bool on = st && rd4(st) >= 0x1c && rd4(st + 8 + 0x4c24b0) == 0x1304dc16;
    if (on) { static uint64_t mgr = fn("_ZN7Central13DialogManagerEv"); uint64_t d = mgr ? guest_call(thread_cpu(), mgr) : 0; on = !(d && rd(d + 0xd8)); }
    static bool placed; if (!on) { since = now; placed = false; } if (!on || now < since + .4) return false;
    if (!placed) {      // ours goes under "User agreement" and beside "Privacy settings", wherever the display's shape has put those
        placed = true; bool q = g_quiet; g_quiet = true; controls_button(false); scan(); g_quiet = q; const Target *low = nullptr, *up = nullptr;
        for (auto &t : g_t) if (!low || t.y > low->y) low = &t;
        for (auto &t : g_t) if (low && t.y < low->y - 20 && t.x > low->x + 20 && (!up || t.y > up->y + 20 || (t.y > up->y - 20 && t.x > up->x))) up = &t;
        if (!up) return false;
        FN(scene, "_Z31L_SceneManager_ButtonUnderTouchP13SSceneManagerRK6blVec2"); Space s = space(); Cpu *c = thread_cpu();
        auto id = [&](float x, float y) { alignas(16) float p[4]{s.ex(x), s.ey(y)}; return guest_call(c, scene, st + 8, p); };
        auto edge = [&](const Target &t, float dx, float dy) { uint64_t me = id(t.x, t.y); float in = 0, out = (dx != 0 ? t.x1 - t.x0 : t.y1 - t.y0) * .75f; for (int i = 0; i < 14; i++) { float m = (in + out) / 2; (id(t.x + dx * m, t.y + dy * m) == me ? in : out) = m; } return dx != 0 ? t.x + dx * in : t.y + dy * in; };
        float x0 = edge(*up, -1, 0), x1 = edge(*up, 1, 0), y0 = edge(*low, 0, -1), y1 = edge(*low, 0, 1), W = (float)g_game_w, H = (float)g_game_h;
        LOG("settings: place for ours %.4f %.4f to %.4f %.4f", x0 / W, y0 / H, x1 / W, y1 / H); controls_place(x0 / W, y0 / H, x1 / W, y1 / H);
    }
    return true;
}
void keys_frame(double now) {
    controls_button(settings(now)); if (controls_shown()) { lists(); return; }
    lists();
    double dt = std::min(now - g_last, .1); g_last = now;
    if (g_swipe.on) { float p = (float)std::min(1.0, (now - g_swipe.at) / g_swipe.len), x = g_swipe.x0 + (g_swipe.x1 - g_swipe.x0) * p, y = g_swipe.y0 + (g_swipe.y1 - g_swipe.y0) * p; app_touch(1, x, y); if (p >= 1) { app_touch(2, x, y); g_swipe.on = false; g_has = true; g_look = now + .25; } return; }
    float dx = (float)(g_held['D'] - g_held['A']), dy = (float)(g_held['S'] - g_held['W']);
    if (dx != 0 || dy != 0) {
        if (!g_shown) { g_x = (float)g_game_w / 2; g_y = (float)g_game_h / 2; } g_shown = true; g_has = false; g_glide = std::min(g_glide + dt * 1.6, 1.3);
        float v = (float)((.25 + g_glide) * dt) * (float)g_game_h; g_x = std::clamp(g_x + dx * v, 0.f, (float)g_game_w - 1); g_y = std::clamp(g_y + dy * v, 0.f, (float)g_game_h - 1); if (g_down) app_touch(1, g_x, g_y);
    } else g_glide = 0;
    if (g_keys && !g_down && now > g_look) {      // keep the frame on what is there: buttons move and dialogs open by themselves
        static Target before; if (!g_front && g_has) before = g_on; g_quiet = true; scan(); g_quiet = false; g_look = now + std::max(.3, g_cost * 30); static bool talked; bool f = front(), fresh = f && !g_front, over = talked && !f && !g_scene, closed = !f && g_front && !talked && !g_scene; static Target was; if (fresh && g_shown && g_has) was = before;
        if (fresh) { if (g_try && !g_answers && now < g_down_at + 2 && std::count_if(g_t.begin(), g_t.end(), [](const Target &t) { return t.kind == DIALOG; }) == 1) g_dead.push_back({was.x, was.y}); g_try = false; }
        if (closed && g_shown && !dead(was)) for (auto &t : g_t) if (t.kind == was.kind && std::hypot(t.x - was.x, t.y - was.y) < 40) { go(t); closed = false; break; }        // a dialog has closed: back to where the player was
        if (closed && g_shown && !g_t.empty()) if (const Target *t = first()) go(*t);
        g_front = f; if (f || !g_scene) talked = g_answers;
        static uint32_t seen; static double settled; uint64_t st = rd(kkh_base() + 0x1c00d68); uint32_t at = st ? rd4(st + 8 + 0x4c24b0) : 0; if (at != seen) { seen = at; settled = now + 1.2; g_dead.clear(); } static int turns; static bool turned; if (g_moved || !g_beyond) turns = 0;
        if (g_beyond && !f && !g_scene && !g_moved && g_shown && now > settled && turns < 4) { turns++; turned = true; LOG("keyboard: turning to %s", g_beyond > 0 ? "the right" : "the left"); swipe((float)-g_beyond * .5f, 0, now); return; }
        static bool noticed; bool notice = !f && std::any_of(g_t.begin(), g_t.end(), [](const Target &t) { return t.kind == NOTICE || t.kind == TASK || (t.kind == BUBBLE && t.list == 1); }), prize = notice && !noticed; noticed = notice;      // something to do has turned up
        const Target *rest = g_shown && g_has ? under() : nullptr; if (notice && rest && (rest->kind == SCENE || rest->kind == HUD || rest->kind == BUBBLE) && rest->list != 1) prize = true;
        auto dull = [](const Target *t) { return t->kind == SCENE && (t->list == 2 || t->y1 - t->y0 > (float)g_game_h * .3f); }; if (!f && !g_scene && !g_moved && rest && dull(rest)) if (const Target *t = first(); t && !dull(t)) prize = true;      // only the player puts the frame on people and furniture
        bool arrived = (prize && g_shown && !g_moved) || (turned && !g_beyond); if (!g_beyond) turned = false;
        bool other = arrived || (now < settled && !g_moved && g_shown && g_has && !g_scene && !g_t.empty());      // another room or shop: start at its first item
        static bool popped; auto [top, arrow] = phone(); int above = top ? 2 : 0;
        if (above > 1 && !popped && g_shown && g_has) { popped = true; go(*top); return; } popped = above > 1;      // the phone's menu has opened
        const Target *u = g_shown && g_has ? under() : nullptr, *b = f || over || other || std::any_of(g_t.begin(), g_t.end(), [](const Target &t) { return t.kind == PANEL; }) ? first() : nullptr;
        bool page = !g_moved && !g_lists.empty() && std::none_of(g_lists.begin(), g_lists.end(), [](uint64_t a) { return std::find(g_mark.begin(), g_mark.end(), a) != g_mark.end(); });      // a new page, perhaps still sliding in
        if (b && (fresh || other || over || (page && b->kind == PANEL) || (g_shown && g_has && !u))) go(*b); else if (u) { g_on = *u; g_lost = 0; }
        else if (g_shown && g_has && ++g_lost < 3) {} else if (g_shown && g_has && g_scene) { g_shown = g_has = false; g_lost = 0; } else if (g_shown && g_has && (b = first())) { go(*b); g_lost = 0; } else g_has = false;      // gone for good: the screen has changed
    }
    if (g_down && g_up_due && now > g_down_at + .06) { app_touch(2, g_x, g_y); g_down = g_up_due = false; }      // the game needs to see a touch for a few frames
}
void keys_mouse() { if (g_down) { app_touch(2, g_x, g_y); g_down = false; } if (g_swipe.on) { app_touch(2, g_swipe.x1, g_swipe.y1); g_swipe.on = false; } g_shown = g_has = g_keys = g_front = false; std::fill(g_held, g_held + 256, false); }
void keys_draw(int x, int y, int w, int h) {
    if (!g_shown) return; float k = (float)h / (float)g_game_h; auto X = [&](float v) { return (float)x + v * k; }; auto Y = [&](float v) { return (float)y + v * k; }; (void)w;
    float u = std::max(1.f, (float)h / 360), a0, b0, a1, b1, arm; const float gold[3] = {1, .8f, .25f}, dark[3] = {.08f, .05f, .02f}, hot[3] = {1, 1, 1};
    if (g_has) { a0 = X(g_on.x0) - 3 * u; b0 = Y(g_on.y0) - 3 * u; a1 = X(g_on.x1) + 3 * u; b1 = Y(g_on.y1) + 3 * u; arm = std::min({(a1 - a0) * .35f, (b1 - b0) * .35f, 16 * u}); }
    else { float r = 9 * u; a0 = X(g_x) - r; a1 = X(g_x) + r; b0 = Y(g_y) - r; b1 = Y(g_y) + r; arm = 5 * u; }
    a0 = std::max(a0, (float)x + u); b0 = std::max(b0, (float)y + u); a1 = std::min(a1, (float)(x + w) - u); b1 = std::min(b1, (float)(y + h) - u);
    std::vector<VideoRect> r;
    for (int pass = 0; pass < 2; pass++) {
        const float *c = pass ? g_down ? hot : gold : dark; float o = pass ? 0 : u, t = 2 * u;
        auto box = [&](float p, float q, float m, float n) { r.push_back({(int)(p - o), (int)(q - o), (int)(m - p + 2 * o + .5f), (int)(n - q + 2 * o + .5f), c[0], c[1], c[2]}); };
        for (int i = 0; i < 4; i++) { bool R = i & 1, B = i & 2; float cx = R ? a1 : a0, cy = B ? b1 : b0; box(R ? cx - arm : cx, B ? cy - t : cy, R ? cx : cx + arm, B ? cy : cy + t); box(R ? cx - t : cx, B ? cy - arm : cy, R ? cx : cx + t, B ? cy : cy + arm); }
        if (!g_has) box(X(g_x) - t / 2, Y(g_y) - t / 2, X(g_x) + t / 2, Y(g_y) + t / 2);
    }
    video_rects(r);
}
