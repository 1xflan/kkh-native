#include "controls.h"
#include "host.h"
#include "game.h"
#include "os.h"
#include "video.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

// ---- the keys
struct Action { const char *id, *label; int means, def[2]; int key[2]; };
static Action g_a[] = {
    {"up", "Up", K_UP, {K_UP, 0}, {}}, {"down", "Down", K_DOWN, {K_DOWN, 0}, {}}, {"left", "Left", K_LEFT, {K_LEFT, 0}, {}}, {"right", "Right", K_RIGHT, {K_RIGHT, 0}, {}},
    {"select", "Select", K_ENTER, {K_ENTER, ' '}, {}}, {"back", "Back or close", K_ESC, {K_ESC, K_BACKSPACE}, {}}, {"next", "Next item", K_TAB, {K_TAB, 0}, {}},
    {"fullscreen", "Full screen", 'F', {'F', K_F11}, {}}, {"controls", "This screen", 'H', {'H', K_F1}, {}},
    {"look_left", "Look left", 'Q', {'Q', 0}, {}}, {"look_right", "Look right", 'E', {'E', 0}, {}}, {"scroll_up", "Scroll up", K_PAGEUP, {K_PAGEUP, 0}, {}}, {"scroll_down", "Scroll down", K_PAGEDOWN, {K_PAGEDOWN, 0}, {}},
    {"pointer_up", "Up", 'W', {'W', 0}, {}}, {"pointer_down", "Down", 'S', {'S', 0}, {}}, {"pointer_left", "Left", 'A', {'A', 0}, {}}, {"pointer_right", "Right", 'D', {'D', 0}, {}},
};
static const int N = sizeof g_a / sizeof *g_a, RIGHT = 9;      // the right column starts at this action
struct Group { int first; const char *title; };
static const Group g_groups[] = {{0, "MOVE AROUND"}, {4, "ACTIONS"}, {7, "WINDOW"}, {9, "LOOK AND SCROLL"}, {13, "FREE POINTER"}};
static std::string g_file, g_saves;
static const struct { int k; const char *name, *shown; } g_names[] = {{K_BACKSPACE, "Backspace", "Backspace"}, {K_TAB, "Tab", "Tab"}, {K_ENTER, "Enter", "Enter"}, {K_ESC, "Esc", "Esc"}, {' ', "Space", "Space"}, {K_LEFT, "Left", "\u2190"}, {K_RIGHT, "Right", "\u2192"}, {K_UP, "Up", "\u2191"}, {K_DOWN, "Down", "\u2193"},
    {K_PAGEUP, "PageUp", "Page Up"}, {K_PAGEDOWN, "PageDown", "Page Down"}, {K_DELETE, "Delete", "Delete"}, {K_F1, "F1", "F1"}, {K_F11, "F11", "F11"}};
static std::string name(int k, bool shown) { for (auto &n : g_names) if (n.k == k) return shown ? n.shown : n.name; return k > 32 && k < 127 ? std::string(1, (char)k) : ""; }
static int named(const std::string &s) { for (auto &n : g_names) if (s == n.name) return n.k; return s.size() == 1 && s[0] > 32 && s[0] < 127 && !(s[0] >= '1' && s[0] <= '9') ? s[0] : 0; }
static void defaults() { for (auto &a : g_a) for (int i = 0; i < 2; i++) a.key[i] = a.def[i]; }
static void save() {
    std::string t = "# Kim Kardashian: Hollywood, keys. One or two per action; delete this file to go back to the usual ones.\n";
    for (auto &a : g_a) { t += std::string(a.id) + " = " + name(a.key[0], false); if (a.key[1]) t += " " + name(a.key[1], false); t += "\n"; }
    if (FILE *f = os_fopen(g_file.c_str(), "wb")) { fwrite(t.data(), 1, t.size(), f); fclose(f); } else logf_("the keys could not be saved to %s", g_file.c_str());
}
void controls_load(const std::string &file, const std::string &saves) {
    g_file = file; g_saves = saves; defaults(); FILE *f = os_fopen(file.c_str(), "rb"); if (!f) return; char l[300];
    int key[N][2]; for (int i = 0; i < N; i++) for (int j = 0; j < 2; j++) key[i][j] = g_a[i].key[j];
    while (fgets(l, sizeof l, f)) {
        char id[40] = "", a[40] = "", b[40] = ""; if (l[0] == '#' || sscanf(l, " %39[a-z_] = %39s %39s", id, a, b) < 2) continue;
        for (int i = 0; i < N; i++) if (!strcmp(id, g_a[i].id) && named(a)) { key[i][0] = named(a); key[i][1] = named(b); }
    }
    fclose(f); bool ok = true;      // a file edited by hand must not give one key to two actions
    for (int i = 0; i < 2 * N; i++) { int k = key[i / 2][i % 2]; if (k) for (int j = 0; j < i; j++) ok &= key[j / 2][j % 2] != k; }
    if (!ok) { logf_("%s gives one key to two actions: using the usual keys", file.c_str()); return; }
    for (int i = 0; i < N; i++) for (int j = 0; j < 2; j++) g_a[i].key[j] = key[i][j];
}
int controls_key(int k) {
    if (k == K_SHIFT || (k >= '1' && k <= '9')) return k;
    for (auto &a : g_a) if (k && (a.key[0] == k || a.key[1] == k)) return a.means;
    return k == K_F1 ? 'H' : 0;        // F1 always leads to this screen, unless the player gave it another job
}

// ---- drawing: a small canvas of our own, handed to OpenGL as one picture
struct Rgb { float r, g, b; };
static const Rgb INK{.09f, .08f, .08f}, SOFT{.46f, .43f, .42f}, GOLD{.76f, .58f, .37f}, PALE{.98f, .94f, .88f}, LINE{.84f, .81f, .79f}, WHITE{1, 1, 1}, RED{.86f, .27f, .29f};
struct Canvas {
    int w = 0, h = 0; std::vector<uint8_t> p; uint32_t tex = 0;
    void size(int a, int b) { w = a; h = b; p.assign((size_t)w * h * 4, 0); }
    void dot(int x, int y, Rgb c, float a) { if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return; uint8_t *q = &p[((size_t)y * w + x) * 4]; const float v[4] = {c.r, c.g, c.b, 1}; for (int i = 0; i < 4; i++) q[i] = (uint8_t)(std::min(255.f, v[i] * a * 255 + q[i] * (1 - a)) + .5f); }
    void round(float x, float y, float W, float H, float r, Rgb c, float a = 1, float line = 0, float blur = .5f) {     // line: only an outline this wide
        float cx = x + W / 2, cy = y + H / 2; r = std::min({r, W / 2, H / 2});
        for (int j = (int)(y - blur - 1); j <= (int)(y + H + blur + 1); j++) for (int i = (int)(x - blur - 1); i <= (int)(x + W + blur + 1); i++) {
            float dx = std::fabs((float)i + .5f - cx) - W / 2 + r, dy = std::fabs((float)j + .5f - cy) - H / 2 + r, ox = std::max(dx, 0.f), oy = std::max(dy, 0.f), d = std::sqrt(ox * ox + oy * oy) + std::min(std::max(dx, dy), 0.f) - r;
            float v = std::clamp((blur - d) / (2 * blur), 0.f, 1.f); if (blur > 1) v = v * v * (3 - 2 * v); if (line > 0) v *= std::clamp(d + line + .5f, 0.f, 1.f); dot(i, j, c, v * a); }
    }
    void text(const std::string &s, float x, float y, float px, int weight, Rgb c, float align = 0) {       // y: the middle of the capitals; align: 0 left, .5 centred, 1 right
        TextImage t; if (s.empty() || !plat_glyphs(s, px, weight, t)) return; int X = (int)std::lround(x - (float)t.advance * align) - t.left, Y = (int)std::lround(y + t.capital / 2) - t.base;
        for (int j = 0; j < t.h; j++) for (int i = 0; i < t.w; i++) if (uint8_t a = t.alpha[(size_t)j * t.w + i]) dot(X + i, Y + j, c, (float)a / 255);
    }
    void stroke(float x0, float y0, float x1, float y1, float t, Rgb c) {
        float dx = x1 - x0, dy = y1 - y0, l = dx * dx + dy * dy; for (int j = (int)(std::min(y0, y1) - t - 1); j <= (int)(std::max(y0, y1) + t + 1); j++) for (int i = (int)(std::min(x0, x1) - t - 1); i <= (int)(std::max(x0, x1) + t + 1); i++) {
            float a = (float)i + .5f - x0, b = (float)j + .5f - y0, u = std::clamp((a * dx + b * dy) / l, 0.f, 1.f); dot(i, j, c, std::clamp(t / 2 + .5f - std::hypot(a - u * dx, b - u * dy), 0.f, 1.f)); }
    }
};

// ---- the screen
static bool g_open, g_help, g_dirty, g_wait; static double g_since; static int g_sel; static std::string g_note; static bool g_button;
enum { SAVES = 2 * N, RESET, DONE, CLOSE };       // before these: action * 2 + which key
struct Box { float x, y, w, h; bool has(float a, float b) const { return a >= x && a < x + w && b >= y && b < y + h; } };
static const float CW = 960, CH = 640, PAD = 40;         // the card and the room for its shadow, in units
static float unit(int w, int h) { return std::min((float)h * .9f / CH, (float)w * .94f / (CW + 20)); }
static float row_y(int a) { float y = 98; for (int i = a >= RIGHT ? RIGHT : 0;; i++) { for (auto &g : g_groups) if (g.first == i) y += 38; if (i == a) return y; y += 39; } }
static Box box(int s) {      // in units, from the card's top left
    if (s == SAVES) return {754, 26, 160, 36}; if (s == RESET) return {600, 584, 150, 36}; if (s == DONE) return {764, 584, 150, 36}; if (s == CLOSE) return {CW - 26, -14, 40, 40};
    int a = s / 2; return {(a >= RIGHT ? 700.f : 232.f) + (float)(s % 2) * 112, row_y(a), 102, 32};
}
void controls_show(double now) { g_open = g_dirty = true; g_help = g_wait = false; g_since = now; g_sel = 0; g_note.clear(); }
void controls_help() { g_help = g_dirty = true; g_since = -1; }
bool controls_shown() { return g_open || g_help; }
static std::string full(int a) { return (a >= 13 ? "Pointer " : "") + std::string(g_a[a].label); }
static void assign(int s, int k) {
    int &slot = g_a[s / 2].key[s % 2]; g_wait = false; g_note.clear(); if (slot == k) return;
    if (k == K_SHIFT || (k >= '1' && k <= '9')) { g_note = k == K_SHIFT ? "Shift is used together with other keys. Try another one." : "1 to 9 always pick answers and buttons. Try another key."; return; }
    if (name(k, false).empty()) { g_note = "That key can't be used. Try another one."; return; }
    for (int o = 0; o < 2 * N; o++) if (o != s && g_a[o / 2].key[o % 2] == k) {
        Action &b = g_a[o / 2]; if (o / 2 == s / 2) { b.key[o % 2] = slot; break; }
        if (!slot && !b.key[1 - o % 2]) { g_note = name(k, true) + " is the only key for " + full(o / 2) + ". Change that one first."; return; }
        b.key[o % 2] = slot; g_note = slot ? full(o / 2) + " now uses " + name(slot, true) + " instead." : full(o / 2) + " no longer uses " + name(k, true) + ".";       // swap, so nothing is left without a key
        if (!b.key[0]) std::swap(b.key[0], b.key[1]);
    }
    slot = k; if (!g_a[s / 2].key[0]) std::swap(g_a[s / 2].key[0], g_a[s / 2].key[1]); save();
}
static void choose(int s) {
    g_sel = s; g_note.clear();
    if (s == DONE || s == CLOSE) g_open = false; else if (s == SAVES) { plat_folder(g_saves); g_note = "Put your save in that folder, then start the game again."; } else if (s == RESET) { defaults(); save(); g_note = "All keys are back to the usual ones."; } else { g_wait = true; g_note = "Press the new key for " + full(s / 2) + ", or click elsewhere to cancel."; }
}
static void move(int dx, int dy) {
    Box a = box(g_sel); float best = 1e9f; int to = g_sel;
    for (int s = 0; s < CLOSE; s++) { Box b = box(s); float ax = b.x + b.w / 2 - a.x - a.w / 2, ay = b.y - a.y, on = ax * (float)dx + ay * (float)dy, off = std::fabs(dx ? ay : ax); if (on < 6 || on < off * .25f) continue; float v = on + off * 3; if (v < best) { best = v; to = s; } }
    g_sel = to; g_note.clear();
}
bool controls_event(const Event &e, int x, int y, int w, int h) {
    static int held; bool again = e.t == Event::KEY && e.key == held; if (e.t == Event::KEY) held = e.key; else if (e.t == Event::KEYUP) held = 0;
    if (!controls_shown()) {
        float a, b, c, d; if (e.t != Event::DOWN || !controls_button_rect(a, b, c, d)) return false;
        float px = (e.x - (float)x) / (float)w, py = (e.y - (float)y) / (float)h; if (px < a || px > c || py < b || py > d) return false;
        controls_show(-1); return true;
    }
    if (e.t == Event::QUIT || e.t == Event::FULLSCREEN || e.t == Event::FOCUS || e.t == Event::BLUR || e.t == Event::KEYUP) return false;
    if (g_help) { if (e.t == Event::DOWN || e.t == Event::BACK || (e.t == Event::KEY && !again)) g_help = false; return true; }     // not by the Enter that opened it, still held
    g_dirty = true;
    if (e.t == Event::DOWN) {
        float u = unit(w, h), px = (e.x - (float)x - ((float)w - CW * u) / 2) / u, py = (e.y - (float)y - ((float)h - CH * u) / 2) / u; bool was = g_wait; g_wait = false; g_note.clear();
        for (int s = CLOSE; s >= 0; s--) if (box(s).has(px, py)) { choose(s); return true; }
        if (!was && (px < 0 || py < 0 || px > CW || py > CH)) g_open = false;
    } else if (e.t == Event::BACK) { if (g_wait) { g_wait = false; g_note.clear(); } else g_open = false; }
    else if (e.t == Event::KEY) {
        int k = e.key; if (g_wait) { if (k != K_SHIFT) assign(g_sel, k); return true; }
        // here the usual keys always work, whatever was changed, so nobody can lock themselves out
        switch (k) {
        case K_LEFT: move(-1, 0); break; case K_RIGHT: move(1, 0); break; case K_UP: move(0, -1); break; case K_DOWN: move(0, 1); break;
        case K_TAB: g_sel = (g_sel + 1) % CLOSE; g_note.clear(); break; case K_ENTER: case ' ': choose(g_sel); break; case K_ESC: case K_F1: g_open = false; break;
        case K_BACKSPACE: case K_DELETE: if (g_sel < 2 * N) { Action &a = g_a[g_sel / 2]; if (a.key[1]) { a.key[g_sel % 2] = 0; if (!a.key[0]) std::swap(a.key[0], a.key[1]); g_note.clear(); save(); } else g_note = "Every action needs at least one key."; } break;
        default: if (controls_key(k) == 'H') g_open = false;
        }
    }
    return true;
}
static void paint(Canvas &c, float u) {
    c.size((int)((CW + 2 * PAD) * u), (int)((CH + 2 * PAD) * u)); auto X = [&](float v) { return (PAD + v) * u; };
    c.round(X(0), X(8), CW * u, CH * u, 22 * u, {.15f, .08f, .05f}, .38f, 0, 26 * u); c.round(X(0), X(0), CW * u, CH * u, 20 * u, WHITE);
    c.text("CONTROLS", X(38), X(43), 36 * u, 0, INK); c.text("The mouse works at any time", X(262), X(46), 16 * u, 1, SOFT);
    c.round(X(0), X(82), CW * u, 2.5f * u, 0, GOLD);
    for (auto &g : g_groups) c.text(g.title, X(g.first >= RIGHT ? 508 : 40), X(row_y(g.first) - 15), 13.5f * u, 2, GOLD);
    for (int a = 0; a < N; a++) c.text(g_a[a].label, X(a >= RIGHT ? 508 : 40), X(row_y(a) + 16), 18.5f * u, 1, INK);
    float y = row_y(N - 1) + 39; c.text("Answers and toolbar", X(508), X(y + 16), 18.5f * u, 1, INK); c.text("1 to 9", X(CW - 46), X(y + 16), 17 * u, 2, SOFT, 1);
    for (int s = 0; s < 2 * N; s++) {
        Box b = box(s); int k = g_a[s / 2].key[s % 2]; bool on = s == g_sel, wait = on && g_wait;
        if (k || on) { c.round(X(b.x), X(b.y + 2.5f), b.w * u, b.h * u, 9 * u, on ? GOLD : LINE); c.round(X(b.x), X(b.y), b.w * u, b.h * u, 9 * u, wait ? GOLD : on ? PALE : WHITE); }
        c.round(X(b.x), X(b.y), b.w * u, b.h * u, 9 * u, on ? GOLD : LINE, k || on ? 1.f : .6f, (on ? 2.2f : 1.3f) * u);
        float mx = X(b.x + b.w / 2), my = X(b.y + b.h / 2);
        if (wait) c.text("press a key", mx, my, 14 * u, 2, WHITE, .5f); else if (k) c.text(name(k, true), mx, my, (k >= K_LEFT && k <= K_DOWN ? 19.f : 15.5f) * u, 2, INK, .5f); else c.text("+", mx, my, 17 * u, 1, LINE, .5f);
    }
    c.text(g_note.empty() ? "Pick a key to change it. Delete clears a second key." : g_note, X(40), X(602), 16 * u, 1, g_note.empty() ? SOFT : INK);
    for (int s : {(int)SAVES, (int)RESET, (int)DONE}) {
        Box b = box(s); if (s == g_sel) c.round(X(b.x - 4), X(b.y - 4), (b.w + 8) * u, (b.h + 8) * u, 30 * u, GOLD, 1, 2.4f * u);
        c.round(X(b.x), X(b.y), b.w * u, b.h * u, 30 * u, s == DONE ? Rgb{0, 0, 0} : WHITE); if (s != DONE) c.round(X(b.x), X(b.y), b.w * u, b.h * u, 30 * u, LINE, 1, 2 * u);
        c.text(s == DONE ? "DONE" : s == SAVES ? "IMPORT SAVE" : "RESET ALL", X(b.x + b.w / 2), X(b.y + b.h / 2), 16 * u, 2, s == DONE ? WHITE : INK, .5f);
    }
    Box b = box(CLOSE); c.round(X(b.x), X(b.y), b.w * u, b.h * u, 40 * u, {.45f, .1f, .12f}); c.round(X(b.x + 1.5f), X(b.y + 1.5f), (b.w - 3) * u, (b.h - 3) * u, 40 * u, RED);
    float m = X(b.x + 20), n = X(b.y + 20), r = 7 * u; c.stroke(m - r, n - r, m + r, n + r, 3 * u, WHITE); c.stroke(m - r, n + r, m + r, n - r, 3 * u, WHITE);
}
static void paint_help(Canvas &c, float u) {
    const float w = 600, h = 270; c.size((int)((w + 2 * PAD) * u), (int)((h + 2 * PAD) * u)); auto X = [&](float v) { return (PAD + v) * u; };
    c.round(X(0), X(8), w * u, h * u, 22 * u, {.15f, .08f, .05f}, .38f, 0, 26 * u); c.round(X(0), X(0), w * u, h * u, 20 * u, WHITE);
    c.text("REPORT A BUG", X(38), X(43), 36 * u, 0, INK); c.round(X(0), X(82), w * u, 2.5f * u, 0, GOLD);
    c.text("Found a bug or a problem?", X(w / 2), X(120), 20 * u, 1, INK, .5f); c.text("Reach out to 0xflan on Discord.", X(w / 2), X(152), 20 * u, 2, INK, .5f);
    c.round(X(w / 2 - 75), X(200), 150 * u, 40 * u, 30 * u, INK); c.text("OK", X(w / 2), X(220), 16 * u, 2, WHITE, .5f);
}
static Box g_place;
void controls_place(float x0, float y0, float x1, float y1) { g_place = {x0, y0, x1 - x0, y1 - y0}; }
void controls_button(bool on) { g_button = on; }
bool controls_button_rect(float &x0, float &y0, float &x1, float &y1) { if (!g_button || controls_shown()) return false; x0 = g_place.x; y0 = g_place.y; x1 = x0 + g_place.w; y1 = y0 + g_place.h; return true; }
void controls_draw(int x, int y, int w, int h, double now) {
    float a, b, c, d;
    if (controls_button_rect(a, b, c, d)) {
        static Canvas k; int W = (int)std::lround((c - a) * (float)w), H = (int)std::lround((d - b) * (float)h); float s = (float)H / 48;
        if (k.w != W + 2 || k.h != H + 2) { k.size(W + 2, H + 2); k.round(1, 1, (float)W, (float)H, 99 * s, WHITE); k.round(1, 1, (float)W, (float)H, 99 * s, LINE, 1, 2.2f * s); k.text("CONTROLS", 1 + (float)W / 2, 1 + (float)H / 2, 23.5f * s, 2, INK, .5f); video_picture(k.tex, k.p.data(), k.w, k.h); }
        video_show(k.tex, std::round((float)x + a * (float)w) - 1, std::round((float)y + b * (float)h) - 1, (float)k.w, (float)k.h, 1);
    }
    if (!controls_shown()) return; if (g_since < 0) g_since = now;
    static Canvas card, shade; static float was; float u = unit(w, h), in = std::clamp((float)(now - g_since) / .16f, 0.f, 1.f); in = 1 - (1 - in) * (1 - in);
    if (!shade.tex) { shade.size(1, 1); shade.p = {20, 10, 8, 255}; video_picture(shade.tex, shade.p.data(), 1, 1); }
    if (g_dirty || was != u) { g_dirty = false; was = u; if (g_help) paint_help(card, u); else paint(card, u); video_picture(card.tex, card.p.data(), card.w, card.h); }
    video_show(shade.tex, (float)x, (float)y, (float)w, (float)h, .5f * in);
    video_show(card.tex, std::round((float)x + ((float)w - (float)card.w) / 2), std::round((float)y + ((float)h - (float)card.h) / 2 + (1 - in) * 18 * u), (float)card.w, (float)card.h, in);
}
