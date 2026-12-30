// The game loop: opens the window, starts the library as Android's activity would, and feeds it input.
#include "host.h"
#include "game.h"
#include "os.h"
#include "platform.h"
#include "keys.h"
#include "saves.h"
#include "controls.h"
#include "video.h"
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <mutex>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define closesocket close
#endif
using std::string;

bool g_verbose, g_quit; Paths g_paths; int g_server_port; int g_game_w, g_game_h;
string g_files, g_cache, g_device_id; static FILE *g_log;
void logf_(const char *f, ...) {
    static std::mutex m; std::lock_guard<std::mutex> l(m); va_list a; char b[4096]; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
    int64_t t = os_clock(1) / 1000000; static int64_t t0 = t; fprintf(stderr, "%8.3f %s\n", (double)(t - t0) / 1000, b);
    if (g_log) { fprintf(g_log, "%8.3f %s\n", (double)(t - t0) / 1000, b); fflush(g_log); }
}
bool make_dirs(const string &p) {
    for (size_t i = 1; i <= p.size(); i++) if (i == p.size() || p[i] == '/') os_mkdir(p.substr(0, i).c_str());
    OsStat s; return !os_stat(p.c_str(), s);
}
void md5(const uint8_t *p, size_t n, uint8_t out[16]) {
    static const int S[] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21}; uint32_t K[64], h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    for (int i = 0; i < 64; i++) K[i] = (uint32_t)(int64_t)(__builtin_fabs(__builtin_sin(i + 1.0)) * 4294967296.0);
    std::vector<uint8_t> d(p, p + n); d.push_back(0x80); while (d.size() % 64 != 56) d.push_back(0);
    uint64_t bits = n * 8; for (int i = 0; i < 8; i++) d.push_back((uint8_t)(bits >> (8 * i)));
    for (size_t o = 0; o < d.size(); o += 64) {
        uint32_t a = h[0], b = h[1], c = h[2], e = h[3], w[16]; memcpy(w, &d[o], 64);
        for (int i = 0; i < 64; i++) {
            uint32_t f; int g;
            if (i < 16) f = (b & c) | (~b & e), g = i; else if (i < 32) f = (e & b) | (~e & c), g = (5 * i + 1) & 15; else if (i < 48) f = b ^ c ^ e, g = (3 * i + 5) & 15; else f = c ^ (b | ~e), g = (7 * i) & 15;
            f += a + K[i] + w[g]; a = e; e = c; c = b; int s = S[(i / 16) * 4 + (i & 3)]; b += f << s | f >> (32 - s);
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += e;
    }
    memcpy(out, h, 16);
}

int http_local(const string &url, const string &method, const std::vector<std::pair<string, string>> &hd, const string &body, string &reply) {
    size_t a = url.find("://"); a = a == string::npos ? 0 : a + 3; size_t b = url.find('/', a); string host = url.substr(a, b == string::npos ? string::npos : b - a), path = b == string::npos ? "/" : url.substr(b);
    if (host.rfind("127.0.0.1", 0) && host.rfind("localhost", 0)) { LOG("no request to %s", host.c_str()); return -1; }
    auto s = socket(AF_INET, SOCK_STREAM, 0); sockaddr_in at{}; at.sin_family = AF_INET; at.sin_port = htons((uint16_t)g_server_port); at.sin_addr.s_addr = htonl(0x7f000001);
    if (connect(s, (sockaddr *)&at, sizeof at)) { closesocket(s); return -1; }
    string q = method + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
    for (auto &h : hd) q += h.first + ": " + h.second + "\r\n";
    q += "\r\n" + body;
    for (size_t o = 0; o < q.size();) { long n = (long)send(s, q.data() + o, (int)(q.size() - o), 0); if (n <= 0) break; o += (size_t)n; }
    string r; char buf[8192]; long n; while ((n = (long)recv(s, buf, sizeof buf, 0)) > 0) r.append(buf, (size_t)n); closesocket(s);
    size_t e = r.find("\r\n\r\n"); if (e == string::npos || r.size() < 12) return -1; reply = r.substr(e + 4); return atoi(r.c_str() + 9);
}

static void write_ppm(const uint8_t *rgba, int w, int h, const char *path, bool flip) {
    FILE *f = os_fopen(path, "wb"); if (!f) return; fprintf(f, "P6\n%d %d\n255\n", w, h); std::vector<uint8_t> row((size_t)w * 3);
    for (int y = 0; y < h; y++) { const uint8_t *s = rgba + (size_t)(flip ? h - 1 - y : y) * w * 4; for (int x = 0; x < w; x++) for (int k = 0; k < 3; k++) row[(size_t)x * 3 + k] = s[x * 4 + k]; fwrite(row.data(), 1, row.size(), f); }
    fclose(f);
}
void save_picture(const uint8_t *p, int w, int h, const char *path) { LOG("picture %dx%d for %s", w, h, path); write_ppm(p, w, h, (g_paths.save + "/picture.ppm").c_str(), false); }

// ---- text entry: the game shows the text itself, we only edit it
static struct { bool on; string s; int filter, max; uint64_t mgr; } g_text;
void text_begin(const char *s, int filter, int max, uint64_t mgr) { LOG("text entry: \"%s\" filter %d max %d", s, filter, max); g_text = {true, s, filter, max, mgr}; plat_text(true); }
void text_end() {
    if (!g_text.on) return;
    g_text.on = false; plat_text(false);
#ifndef _WIN32
    app_text_done(g_text.s, g_text.mgr, false);
#endif
    // On Windows this request came from the dialog itself. Its click handler
    // already closes the dialog; echoing a dismiss callback would re-enter it.
    // Physical Enter/Escape still deliver a completion through text_event().
}
static bool allowed(char c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr(" ._-", c)) return c != 0;
    return g_text.filter == 2 || (g_text.filter == 1 && strchr("!@#$^&*()+=:;?,<>'/\\\"", c));
}
static void text_event(const Event &e) {
    string old = g_text.s;
    if (e.t == Event::TEXT) { for (char c : e.text) if (c > 0 && allowed(c) && (int)g_text.s.size() < g_text.max) g_text.s += c; }
    if (e.t == Event::ERASE && !g_text.s.empty()) g_text.s.pop_back();
    if (g_text.s != old) app_text(g_text.s, g_text.mgr);
    if (e.t == Event::ENTER || e.t == Event::BACK) { g_text.on = false; plat_text(false); app_text_done(g_text.s, g_text.mgr, e.t == Event::ENTER); }
}

// ---- a script for tests: lines "seconds tap x y", "seconds drag x y x2 y2", "seconds type words", "seconds enter|back|quit", "seconds shot file.ppm"; x and y are parts of the picture from 0 to 1
struct Step { double at; string what, arg; float x = 0, y = 0, x2 = 0, y2 = 0; };
static std::vector<Step> g_steps;
static int key_named(const string &n) { static const struct { const char *n; int k; } t[] = {{"left", K_LEFT}, {"right", K_RIGHT}, {"up", K_UP}, {"down", K_DOWN}, {"enter", K_ENTER}, {"space", ' '}, {"tab", K_TAB}, {"esc", K_ESC}, {"shift", K_SHIFT}, {"pageup", K_PAGEUP}, {"pagedown", K_PAGEDOWN}, {"backspace", K_BACKSPACE}}; for (auto &e : t) if (n == e.n) return e.k; return n.empty() ? 0 : toupper((uint8_t)n[0]); }
static void read_script(const char *path) {      // called every frame: lines added while the game runs are taken up too
    static FILE *f = os_fopen(path, "rb"); static string l; if (!f) return; int c; clearerr(f); fseek(f, 0, SEEK_CUR);     // Windows needs the seek to read on after the end
    while ((c = fgetc(f)) != EOF) {
        if (c != '\n') { l += (char)c; continue; }
        Step s; char w[32], r[400] = ""; if (sscanf(l.c_str(), "%lf %31s %399[^\r]", &s.at, w, r) >= 2) { s.what = w; s.arg = r; sscanf(r, "%f %f %f %f", &s.x, &s.y, &s.x2, &s.y2); g_steps.push_back(s); }
        l.clear();
    }
}

static void fatal(Cpu *c, uint64_t at, const char *what) { uint64_t o; const char *n = kkh_addr_name(at, &o); logf_("stopped: %s at %s", what, n ? n : "?"); guest_backtrace(c); os_exit(134); }
static uint64_t resolve(void *, const char *n, int func) { if (!func) return import_data(n); if (uint64_t b = kkh_builtin(n)) return b; return (uint64_t)import_find(n); }
void crash_handler();
static uint32_t stage() { uint32_t *p = *(uint32_t **)(kkh_base() + 0x1c00d68); return p ? *p : 0; }  // the first word of the game's state counts its loading steps

int main(int argc, char **argv) {
    const char *lib = nullptr, *script = nullptr; bool only_load = false; static bool mute; double limit = 0; int ww = 0, wh = 0;
    for (int i = 1; i < argc; i++) {
        string a = argv[i]; auto next = [&] { return i + 1 < argc ? argv[++i] : (char *)""; };
        if (a == "--package") g_paths.assets = next(); else if (a == "--save") g_paths.save = next(); else if (a == "--lib") lib = next();
        else if (a == "--verbose") g_verbose = true; else if (a == "--script") script = next(); else if (a == "--seconds") limit = atof(next());
        else if (a == "--size") sscanf(next(), "%dx%d", &ww, &wh); else if (a == "--mute") mute = true; else if (a == "--load-only") only_load = true;
    }
    if (g_paths.save.empty()) g_paths.save = plat_save_dir();
    if (g_paths.assets.empty()) g_paths.assets = plat_bundled("game.kkh");
    make_dirs(g_paths.save); { string l = g_paths.save + "/log.txt"; os_rename(l.c_str(), (g_paths.save + "/log-previous.txt").c_str()); g_log = os_fopen(l.c_str(), "wb"); }
    crash_handler();
    if (!assets_open(g_paths.assets)) { logf_("The game data is missing or invalid: %s", g_paths.assets.c_str()); plat_message("KKH Native", "The game data is missing or damaged:\n" + g_paths.assets); return 1; }
    if (string t = only_load ? "" : saves_import(g_paths.save); !t.empty()) { if (script) logf_("import: %s", t.c_str()); else plat_message("Import a save", t); }
    std::vector<uint8_t> so;
    if (lib) { FILE *f = os_fopen(lib, "rb"); uint8_t b[65536]; size_t n; while (f && (n = fread(b, 1, sizeof b, f))) so.insert(so.end(), b, b + n); if (f) fclose(f); }
    else if (!package_find("lib/arm64-v8a/libstardomkim.so", so)) so.clear();
    if (so.empty()) { logf_("The game engine is missing or unreadable in the package"); plat_message("KKH Native", "The game engine is missing or damaged. Run the installer again."); return 1; }
    // Glu's consent form asked to agree to a service that no longer exists. The library's own setting leaves it out,
    // so nothing is shown and nothing is agreed to. (Its settings are a text inside the library.)
    auto settings = [](uint8_t *b, uint8_t *e) {
        static const char was[] = "\"appTrackingTransparency\" : false"; char now[sizeof was]; snprintf(now, sizeof now, "%-*s", (int)sizeof was - 1, "\"consent\" : true");
        auto i = std::search(b, e, was, was + sizeof was - 1); if (i != e) std::copy(now, now + sizeof was - 1, i); else logf_("the consent setting was not found");
    };
#ifndef KKH_RECOMP
    if (!so.empty()) settings(so.data(), so.data() + so.size());
#endif
    kkh_fatal = fatal;
    if (!kkh_load(so.data(), so.size(), resolve, nullptr)) { logf_("The game could not be loaded: %s", kkh_error()); plat_message("KKH Native", string("The game could not be loaded: ") + kkh_error()); return 1; }
#ifdef KKH_RECOMP       // the translated engine first checks that the file is the one it was made from
    { uint8_t *m = (uint8_t *)(uintptr_t)kkh_base(); settings(m, m + 0xa00000); }
#endif
    std::vector<uint8_t>().swap(so);
    Cpu *cpu = thread_cpu(); kkh_run_init_array(cpu); LOG("constructors done");
    int ver = (int)guest_call(cpu, kkh_sym("JNI_OnLoad"), jni_vm(), (uint64_t)0); LOG("JNI_OnLoad: %x", ver);
    if (only_load) { printf("loaded, JNI version %x\n", ver); return 0; }

    g_files = g_paths.save + "/files"; g_cache = g_paths.save + "/cache"; make_dirs(g_files); make_dirs(g_cache); make_dirs(g_files + "/obb");
    string idp = g_files + "/id.txt"; char id[80] = "";
    if (FILE *f = os_fopen(idp.c_str(), "rb")) { if (!fgets(id, sizeof id, f)) id[0] = 0; fclose(f); }
    if (strlen(id) < 8) { uint8_t r[8]; os_random(r, 8); snprintf(id, sizeof id, "%02x%02x%02x%02x%02x%02x%02x%02x", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]); if (FILE *f = os_fopen(idp.c_str(), "wb")) { fputs(id, f); fclose(f); } }
    g_device_id = id; if (size_t p = g_device_id.find_first_of("\r\n"); p != string::npos) g_device_id.resize(p);
    controls_load(g_paths.save + "/controls.txt", g_paths.save + "/Import"); server_start(g_paths.save + "/server");

    int sw, sh; plat_screen(sw, sh); 
    // The game lays itself out once, for one shape. Taking the display's makes full screen fill it, and the window keeps that shape. Phones and tablets go from 4:3 to about 20:9.
    double shape = ww ? (double)ww / wh : (double)sw / sh; if (shape < 4 / 3.) shape = 4 / 3.; if (shape > 20 / 9.) shape = 20 / 9.;
    if (!ww) { wh = sh * 4 / 5; ww = (int)(wh * shape); if (ww > sw * 9 / 10) { ww = sw * 9 / 10; wh = (int)(ww / shape); } }
    if (!plat_open("Kim Kardashian: Hollywood", ww, wh)) { plat_message("KKH Native", "A window with OpenGL could not be opened."); return 1; }
    if (!video_init(plat_gl)) return 1;
    // Drawn at the display's full height, so a larger window stays sharp
    g_game_h = sh; if (g_game_h > 1440) g_game_h = 1440; if (g_game_h < 720) g_game_h = 720; g_game_w = (int)(g_game_h * shape + .5) & ~1;
    if (!video_target(g_game_w, g_game_h)) return 1;
    plat_audio([](int16_t *o, int n) { sl_mix(o, n, 44100); if (mute) memset(o, 0, (size_t)n * 4); }, 44100);
    LOG("window %dx%d, picture %dx%d", ww, wh, g_game_w, g_game_h);
    app_create(g_game_w, g_game_h); app_resume();

    int64_t t0 = os_clock(1); size_t step = 0; bool down = false; float dx = 0, dy = 0; long frames = 0; int64_t mark = t0; int64_t drag_end = 0; Step drag; double tapped = 0; int64_t last = t0, slowest = 0;
    static std::function<void()> frame; frame = [&] {
        std::vector<Event> ev; plat_poll(ev); int64_t f0 = os_clock(1); slowest = std::max(slowest, f0 - last); last = f0; double now = (double)(f0 - t0) / 1e9;
        int cw, ch; plat_size(cw, ch); int x, y, w, h; video_fit(cw, ch, x, y, w, h);
        auto gx = [&](float v) { return (v - (float)x) * (float)g_game_w / (float)w; }; auto gy = [&](float v) { return (v - (float)y) * (float)g_game_h / (float)h; };
        string shot, winshot; if (script) read_script(script);
        if (drag_end) { float p = (float)(1 - (double)(drag_end - f0) / 4e8); if (p > 1) p = 1; dx = (drag.x + (drag.x2 - drag.x) * p) * (float)g_game_w; dy = (drag.y + (drag.y2 - drag.y) * p) * (float)g_game_h; app_touch(1, dx, dy); if (p >= 1) { app_touch(2, dx, dy); drag_end = 0; } }
        else if (down && script && ev.empty() && step && g_steps[step - 1].what == "tap" && now > tapped + .1) { app_touch(2, dx, dy); down = false; }
        while (step < g_steps.size() && g_steps[step].at <= now && !drag_end && !(down && script)) {
            Step &s = g_steps[step++]; LOG("script: %s %s", s.what.c_str(), s.arg.c_str()); Event e{Event::QUIT};
            if (s.what == "tap") { dx = s.x * (float)g_game_w; dy = s.y * (float)g_game_h; app_touch(0, dx, dy); down = true; tapped = now; break; }
            if (s.what == "drag") { drag = s; app_touch(0, s.x * (float)g_game_w, s.y * (float)g_game_h); drag_end = f0 + 400000000; break; }
            if (s.what == "click") { for (Event::T t : {Event::DOWN, Event::UP}) { e.t = t; e.x = (float)x + s.x * (float)w; e.y = (float)y + s.y * (float)h; ev.push_back(e); } continue; }       // the mouse, as the window reports it
            if (s.what == "shot") { shot = s.arg; break; }
            if (s.what == "winshot") { winshot = s.arg; break; }
            if (s.what == "type") { e.t = Event::TEXT; e.text = s.arg; } else if (s.what == "enter") e.t = Event::ENTER; else if (s.what == "erase") e.t = Event::ERASE; else if (s.what == "back") e.t = Event::BACK; else if (s.what == "key" || s.what == "keydown" || s.what == "keyup") { e.t = s.what == "keyup" ? Event::KEYUP : Event::KEY; e.key = key_named(s.arg); if (s.what == "key") { ev.push_back(e); e.t = Event::KEYUP; } } else if (s.what != "quit") continue;
            ev.push_back(e);
        }
        for (const Event &e : ev) if (controls_event(e, x, y, w, h)) { if (down) { down = false; app_touch(2, dx, dy); } } else switch (e.t) {
            case Event::DOWN: keys_mouse(); if (e.x >= (float)x && e.x < (float)(x + w) && e.y >= (float)y && e.y < (float)(y + h)) { down = true; dx = gx(e.x); dy = gy(e.y); app_touch(0, dx, dy); } break;
            case Event::MOVE: if (down) { dx = gx(e.x); dy = gy(e.y); app_touch(1, dx, dy); } break;
            case Event::UP: if (down) { down = false; app_touch(2, gx(e.x), gy(e.y)); } break;
            case Event::BACK: if (g_text.on) text_event(e); else app_back(); break;
            case Event::TEXT: case Event::ERASE: case Event::ENTER: if (g_text.on) text_event(e); break;
            case Event::FULLSCREEN: plat_fullscreen(); break;
            case Event::KEY: if (g_text.on) { Event t{e.key == K_ENTER || e.key == K_TAB ? Event::ENTER : e.key == K_ESC ? Event::BACK : Event::ERASE}; if (t.t != Event::ERASE || e.key == K_BACKSPACE || e.key == K_DELETE) text_event(t); break; } keys_event(e, now); break;
            case Event::KEYUP: keys_event(e, now); break;
            case Event::BLUR: keys_mouse(); break;
            case Event::FOCUS: break;     // the game keeps running and playing in the background
            case Event::QUIT: g_quit = true; break;
            case Event::CONTROLS: keys_mouse(); controls_show(now); break;
        }
        keys_frame(now); sl_frame(cpu); video_begin(); app_update(); app_render();
        if (!shot.empty()) { std::vector<uint8_t> px; video_read(px); write_ppm(px.data(), g_game_w, g_game_h, shot.c_str(), true); }
        video_present(cw, ch); keys_draw(x, y, w, h); controls_draw(x, y, w, h, now);
        if (!winshot.empty()) { std::vector<uint8_t> px; video_read_window(px, cw, ch); write_ppm(px.data(), cw, ch, winshot.c_str(), true); }
        plat_swap(); frames++;
        if (f0 - mark > 5000000000ll) { LOG("%.1f frames a second, %ld draws a frame, gl error %x, load stage %x, sound level %d, longest frame %d ms, longest sound gap %d ms", (double)frames * 1e9 / (double)(f0 - mark), g_draws / frames, video_error(), stage(), sl_level(), (int)(slowest / 1000000), sl_gap()); slowest = 0; mark = f0; frames = 0; g_draws = 0; }
        if (limit > 0 && now > limit) g_quit = true;
    };
    plat_held([] { frame(); }); while (!g_quit) frame();
    LOG("closing"); app_pause(); sl_pause(true); os_exit(0);
}
