// A small Java side: the JNI function table, the few Java classes the game's library touches, and what
// Google's, Facebook's and Glu's Java code would have answered on an offline phone.
#include "host.h"
#include "game.h"
#include "os.h"
#include "platform.h"
#include "controls.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
using std::string;

struct Obj {
    enum K { PLAIN, CLASS, STRING, BYTES, OBJS, MAP, LIST, BUFFER } k = PLAIN;
    string cls, s;                      // class name; text, or a class object's own name
    std::vector<uint8_t> b;             // primitive arrays
    std::vector<Obj *> o; std::vector<std::pair<Obj *, Obj *>> m;
    void *p = nullptr; int64_t n = 0; int esz = 1; std::atomic<int> refs{0};
    double d = 0; int64_t i = 0;
};
struct Method { string cls, name, sig; std::vector<char> args; char ret; bool field = false; int64_t val = 0; Obj *ov = nullptr; };
union JV { uint64_t j; int32_t i; float f; double d; Obj *l; };
struct Call { Cpu *c; Obj *self; Method *m; JV a[16]; const char *str(int i) { return a[i].l ? a[i].l->s.c_str() : ""; } };
typedef std::function<JV(Call &)> Fn;

// Objects are never moved and hold no Java heap: a local reference dies when the outermost call from Java ends.
static thread_local std::vector<Obj *> t_locals;
static void unref(Obj *o) {
    if (!o || --o->refs > 0) return;
    if (o->k == Obj::CLASS) { o->refs = 1; return; }
    for (Obj *x : o->o) unref(x);
    for (auto &kv : o->m) { unref(kv.first); unref(kv.second); }
    delete o;
}
static Obj *ref(Obj *o) { if (o) o->refs++; return o; }
static Obj *local(Obj *o) { if (o) { o->refs++; t_locals.push_back(o); } return o; }
static Obj *mk(Obj::K k, const string &cls) { Obj *o = new Obj; o->k = k; o->cls = cls; return o; }
Obj *jstr(const string &s) { Obj *o = mk(Obj::STRING, "java/lang/String"); o->s = s; return local(o); }
static Obj *klass(const string &n) {
    static std::mutex m; static std::map<string, Obj *> t; std::lock_guard<std::mutex> l(m);
    Obj *&o = t[n]; if (!o) { o = mk(Obj::CLASS, "java/lang/Class"); o->s = n; o->refs = 1; } return o;
}
struct Frame { size_t n = t_locals.size(); ~Frame() { while (t_locals.size() > n) { Obj *o = t_locals.back(); t_locals.pop_back(); unref(o); } } };

// ---- background work: timers and network replies come from other threads, as on Android
static void later(int64_t ms, std::function<void()> f) {
    struct Q { std::mutex m; std::condition_variable cv; std::multimap<int64_t, std::function<void()>> q; };
    static Q *q = [] { Q *q = new Q; std::thread([q] {
        std::unique_lock<std::mutex> l(q->m);
        for (;;) {
            int64_t now = os_clock(1) / 1000000;
            if (q->q.empty()) q->cv.wait(l);
            else if (q->q.begin()->first > now) q->cv.wait_for(l, std::chrono::milliseconds(q->q.begin()->first - now));
            else { auto f = q->q.begin()->second; q->q.erase(q->q.begin()); l.unlock(); f(); l.lock(); }
        } }).detach(); return q; }();
    std::lock_guard<std::mutex> l(q->m); q->q.emplace(os_clock(1) / 1000000 + ms, std::move(f)); q->cv.notify_one();
}

// ---- answers. Key: "Class.method" with the class's last name; "*.method" matches any class
static JV none() { JV v; v.j = 0; return v; }
static JV I(int64_t x) { JV v; v.j = (uint64_t)x; return v; }
static JV Sv(const string &s) { JV v; v.l = jstr(s); return v; }
static JV Dv(double d) { JV v; v.d = d; return v; }
static string uuid() { uint8_t b[16]; os_random(b, 16); b[6] = (b[6] & 15) | 64; b[8] = (b[8] & 63) | 128; char s[40];
    snprintf(s, sizeof s, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]); return s; }
static string when(int64_t t, const char *f) { struct tm h{}; os_localtime(t ? t : (int64_t)time(nullptr), h); char b[64]; strftime(b, sizeof b, f, &h); return b; }

// Key-value stores of the Java side (SharedPreferences): one text file, escaped "store\tkey\tvalue" lines
static std::mutex g_kv_lock; static std::map<string, string> g_kv; static bool g_kv_read;
static string esc(const string &s, bool un) { string r; for (size_t i = 0; i < s.size(); i++) { if (un && s[i] == '\\' && i + 1 < s.size()) { char c = s[++i]; r += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c; } else if (!un && s[i] == '\n') r += "\\n"; else if (!un && s[i] == '\t') r += "\\t"; else if (!un && s[i] == '\r') r += "\\r"; else if (!un && s[i] == '\\') r += "\\\\"; else r += s[i]; } return r; }
static void kv_load() {
    if (g_kv_read) return;
    g_kv_read = true;
    if (FILE *f = os_fopen((g_paths.save + "/preferences.txt").c_str(), "rb")) {
        string all; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f))) all.append(b, n);
        fclose(f);
        for (size_t p = 0; p < all.size();) { size_t e = all.find('\n', p); if (e == string::npos) break; size_t t = all.rfind('\t', e); if (t != string::npos && t > p) g_kv[esc(all.substr(p, t - p), true)] = esc(all.substr(t + 1, e - t - 1), true); p = e + 1; }
    }
}
static bool kv_get(const string &k, string &v) { std::lock_guard<std::mutex> l(g_kv_lock); kv_load(); auto i = g_kv.find(k); if (i == g_kv.end()) return false; v = i->second; return true; }
static void kv_set(const string &k, const string &v) {
    std::lock_guard<std::mutex> l(g_kv_lock); kv_load(); if (g_kv.count(k) && g_kv[k] == v) return; g_kv[k] = v;
    string p = g_paths.save + "/preferences.txt", t = p + ".new"; FILE *f = os_fopen(t.c_str(), "wb"); if (!f) return;
    for (auto &x : g_kv) fprintf(f, "%s\t%s\n", esc(x.first, false).c_str(), esc(x.second, false).c_str());
    if (fclose(f) == 0) os_rename(t.c_str(), p.c_str());
}

static void native(const char *sym, std::function<void(Cpu *, uint64_t)> f) {
    uint64_t a = kkh_sym(sym); if (!a) { logf_("no %s in the library", sym); return; }
    Cpu *c = thread_cpu();
#ifdef KKH_RECOMP
    // A Java callback can synchronously re-enter the engine (for example when
    // dismissing text input). Continue below the active guest frame, not from
    // the thread's idle stack pointer, or the interrupted frames are overwritten.
    if (Cpu *active = kkh_current()) c = active;
#endif
    Frame fr; f(c, a);
}
static const string AP = "Java_csdk_glucentralservices_util_AndroidPlatform_";
static JV http(Call &k) {       // (url, method, headers[], body, timeout, callback)
    string url = k.str(0), method = k.str(1), body = k.str(3); bool has_body = k.a[3].l; std::vector<std::pair<string, string>> h;
    if (Obj *o = k.a[2].l) for (size_t i = 0; i + 1 < o->o.size(); i += 2) h.push_back({o->o[i]->s, o->o[i + 1]->s});
    uint64_t cb = k.a[5].j;
    std::thread([=] {
        string reply; int code = http_local(url, method, h, has_body ? body : string(), reply);
        LOG("java http %s %s -> %d (%zu bytes)", method.c_str(), url.c_str(), code, reply.size());
        native((AP + "onHTTPResponse").c_str(), [&](Cpu *c, uint64_t f) {
            Obj *b = nullptr; if (code >= 0) { b = local(mk(Obj::BYTES, "[B")); b->b.assign(reply.begin(), reply.end()); }
            guest_call(c, f, jni_env(), klass("csdk/glucentralservices/util/AndroidPlatform"), cb, code, b, (Obj *)nullptr); });
    }).detach();
    return none();
}
static Obj *made(const string &c) { return local(mk(Obj::PLAIN, c)); }
static JV Ov(Obj *o) { JV v; v.l = o; return v; }

#ifdef _WIN32
// Touch-down hides Android's on-screen keyboard; the physical desktop keyboard
// must remain active until the dialog actually dismisses it (or Enter/Escape).
static thread_local bool t_touch_down;
#endif

// Glu's Java libraries report over an event bus the library listens to
static void publish(const char *channel, const char *action, const string &json) {
    LOG("java: event %s %s %s", channel, action, json.c_str());
    native("Java_csdk_glucentralservices_eventbus_ServerEventBus_publish", [&](Cpu *c, uint64_t f) {
        Obj *k = klass("csdk/glucentralservices/eventbus/ServerEventBus"); const string J = "Java_csdk_glucentralservices_eventbus_ServerEventBus_";
        int64_t bus = (int64_t)guest_call(c, kkh_sym((J + "shared").c_str()), jni_env(), k), token = (int64_t)guest_call(c, kkh_sym((J + "globalToken").c_str()), jni_env(), k, bus);
        guest_call(c, f, jni_env(), k, bus, token, jstr(channel), jstr(action), (Obj *)nullptr, jstr(json)); });
}
static std::unordered_map<string, Fn> &answers() {
    static std::unordered_map<string, Fn> t = {
    // the game activity
    {"BlammoRenderer.OS_GetAssetManager", [](Call &) { return Ov(made("android/content/res/AssetManager")); }},
    {"*.getCurrentActivity", [](Call &) { return Ov(made("com/glu/blammo/Blammo")); }},
    {"BlammoRenderer.getCurrentVersionName", [](Call &) { return Sv("13.6.1"); }}, {"BlammoRenderer.getCurrentVersionCode", [](Call &) { return Sv("1306103"); }},
    {"BlammoRenderer.getCurrentBuildTag", [](Call &) { return Sv("LOCAL"); }}, {"BlammoRenderer.getPackageName", [](Call &) { return Sv("com.glu.stardomkim"); }},
    {"BlammoRenderer.getSdkVersion", [](Call &) { return Sv("33"); }}, {"BlammoRenderer.getDeviceModel", [](Call &) { return Sv("google_Google_Pixel_7_panther"); }},
    {"BlammoRenderer.getDeviceID", [](Call &) { return Sv(g_device_id); }}, {"BlammoRenderer.genUUID", [](Call &) { return Sv(uuid()); }},
    {"BlammoRenderer.GetDeviceCountry", [](Call &) { return Sv("US"); }}, {"BlammoRenderer.getExternalFilesPath", [](Call &) { return Sv(g_files); }},
    {"BlammoRenderer.GetIdentifyingID", [](Call &) { return Sv("none"); }}, {"BlammoRenderer.JavaGetGeoLocation", [](Call &) { return Sv("none"); }},
    {"BlammoRenderer.GetGluAnalyticsEnvironment", [](Call &) { return Sv("none"); }}, {"BlammoRenderer.GetGluApplicationName", [](Call &) { return Sv("none"); }},
    {"BlammoRenderer.OS_IsNetworkConnected", [](Call &) { return I(1); }}, {"BlammoRenderer.isTablet", [](Call &) { return I(1); }},
    {"BlammoRenderer.GetFreeSpace", [](Call &k) { int64_t f = os_free_disk(g_files.c_str()); return I(k.a[0].i == 2 ? f + (1ll << 33) : f); }},
    {"BlammoRenderer.IsTutorialCompleted", [](Call &) { string v; return I(kv_get("game\ttutorial", v) && v == "1"); }},
    {"BlammoRenderer.SetTutorialCompleted", [](Call &k) { kv_set("game\ttutorial", k.a[0].i & 1 ? "1" : "0"); return none(); }},
    {"BlammoRenderer.formatCurrentTime", [](Call &k) { int64_t t = k.a[0].d > 0 ? (int64_t)k.a[0].d : 0; if (!t) return Sv(when(0, "%I:%M %p"));
        return Sv((k.a[1].i & 1) ? when(t, "%b %d at %I:%M %p") : (k.a[2].i & 1) ? when(t, "%b %d %Y") : when(t, "%I:%M %p")); }},
    {"BlammoRenderer.requestKeyboardInput", [](Call &k) { text_begin(k.str(0), k.a[1].i, k.a[2].i, k.a[3].j); return none(); }},
    {"BlammoRenderer.dismissKeyboard", [](Call &) {
#ifdef _WIN32
        if (t_touch_down) return none();
#endif
        text_end(); return none(); }},
    {"AnalyticsFactory.createAnalytics", [](Call &) { later(20, [] {      // the library waits for this identifier before it asks for its settings
        publish("#csdk.gluAnalytics.evt", "sessionID", "{\"id\":\"" + uuid() + "\"}"); publish("#csdk.gluAnalytics.evt", "analyticsDeviceID", "{\"id\":\"" + g_device_id + "\"}"); });
        return Ov(made("com/glu/plugins/gluanalytics/Analytics")); }},
    {"*.getAnalyticsDeviceIdentifier", [](Call &) { return Sv(g_device_id); }}, {"*.getAnalyticsSessionIdentifier", [](Call &) { static string s = uuid(); return Sv(s); }},
    {"BlammoRenderer.getCurrentDownloadFilename", [](Call &) { return Sv("data.blpk"); }},
    {"BlammoRenderer.quitGame", [](Call &) { g_quit = true; return none(); }},
    {"BlammoRenderer.copyStringToClipboard", [](Call &k) { plat_clipboard(k.str(0)); return none(); }},
    {"BlammoRenderer.saveScreenshot", [](Call &k) { save_picture((const uint8_t *)k.a[2].l->p, k.a[0].i, k.a[1].i, k.str(3)); return none(); }},
    // Glu's service library
    {"IGluCustomerSupport.show", [](Call &) { controls_help(); return none(); }},
    {"AndroidPlatform.sendHTTPRequest", http},
    {"AndroidPlatform.scheduleEvent", [](Call &k) { uint64_t cb = k.a[1].j; later((int64_t)k.a[0].j, [cb] {
        native((AP + "onTimerEvent").c_str(), [&](Cpu *c, uint64_t f) { guest_call(c, f, jni_env(), klass("csdk/glucentralservices/util/AndroidPlatform"), cb); }); }); return none(); }},
    {"AndroidPlatform.downloadFile", [](Call &k) { uint64_t cb = k.a[3].j; later(1, [cb] {
        native((AP + "onDownloadResponse").c_str(), [&](Cpu *c, uint64_t f) { guest_call(c, f, jni_env(), klass("csdk/glucentralservices/util/AndroidPlatform"), cb, jstr("offline")); }); }); return none(); }},
    {"AndroidPlatform.generateUUID", [](Call &) { return Sv(uuid()); }}, {"AndroidPlatform.getApplicationID", [](Call &) { return Sv("com.glu.stardomkim"); }},
    {"AndroidPlatform.getApplicationVersion", [](Call &) { return Sv("13.6.1"); }}, {"AndroidPlatform.getCpuCoreCount", [](Call &) { return I(os_cpus()); }},
    {"AndroidPlatform.getCpuName", [](Call &) { return Sv("arm64-v8a"); }}, {"AndroidPlatform.getDeviceTier", [](Call &) { return I(3); }},
    {"AndroidPlatform.getETC2IfSupported", [](Call &) { return Sv("ETC2"); }}, {"AndroidPlatform.getGpuDeviceName", [](Call &) { return Sv("Desktop"); }},
    {"AndroidPlatform.getGpuDeviceVendor", [](Call &) { return Sv("Desktop"); }}, {"AndroidPlatform.getLanguage", [](Call &) { return Sv("en"); }},
    {"AndroidPlatform.getLocale", [](Call &) { return Sv(""); }}, {"AndroidPlatform.getRamAmount", [](Call &) { return Dv((double)os_memory() / 1048576); }},
    {"AndroidPlatform.getScreenSize", [](Call &) { return Sv(std::to_string(g_game_h) + "x" + std::to_string(g_game_w)); }},
    {"AndroidPlatform.privateFilePath", [](Call &) { return Sv(g_files); }}, {"AndroidPlatform.isNewInstall", [](Call &) { OsStat s; return I(os_stat((g_files + "/tags").c_str(), s) != 0); }},
    {"AndroidPlatform.checkPrivateDirectoryExists", [](Call &k) { OsStat s; if (!os_stat(k.str(0), s)) return I(1); if (k.a[1].i & 1) return I(make_dirs(k.str(0))); return I(0); }},
    {"AndroidPlatform.getFromStringStore", [](Call &k) { string v; return kv_get(string("store\t") + k.str(0), v) ? Sv(v) : none(); }},
    {"AndroidPlatform.setToStringStore", [](Call &k) { kv_set(string("store\t") + k.str(0), k.str(1)); return none(); }},
    {"AndroidPlatform.readAssetAsString", [](Call &k) { Asset a; return asset_find(k.str(0), a) ? Sv(string((const char *)a.data, a.size)) : none(); }},
    {"AndroidPlatform.readProperties", [](Call &k) { Obj *r = local(mk(Obj::OBJS, "[Ljava/lang/String;")); for (Obj *o : k.a[1].l->o) { string v; if (o && kv_get(string(k.str(0)) + "\t" + o->s, v)) { r->o.push_back(ref(o)); r->o.push_back(ref(jstr(v))); } } return Ov(r); }},
    {"AndroidPlatform.writeProperties", [](Call &k) { auto &o = k.a[1].l->o; for (size_t i = 0; i + 1 < o.size(); i += 2) if (o[i] && o[i + 1]) kv_set(string(k.str(0)) + "\t" + o[i]->s, o[i + 1]->s); return none(); }},
    {"AndroidPlatform.md5", [](Call &k) { md5((const uint8_t *)k.a[0].l->p, k.a[0].l->n, (uint8_t *)k.a[1].l->p); return none(); }},
    // java.util and boxes
    {"HashMap.put", [](Call &k) { for (auto &kv : k.self->m) if (kv.first && k.a[0].l && kv.first->s == k.a[0].l->s) { ref(k.a[1].l); unref(kv.second); kv.second = k.a[1].l; return none(); } k.self->m.push_back({ref(k.a[0].l), ref(k.a[1].l)}); return none(); }},
    {"HashMap.get", [](Call &k) { for (auto &kv : k.self->m) if (kv.first && k.a[0].l && kv.first->s == k.a[0].l->s) return Ov(local(kv.second)); return none(); }},
    {"HashMap.size", [](Call &k) { return I((int64_t)k.self->m.size()); }}, {"ArrayList.size", [](Call &k) { return I((int64_t)k.self->o.size()); }},
    {"ArrayList.add", [](Call &k) { k.self->o.push_back(ref(k.a[0].l)); return I(1); }},
    {"ArrayList.get", [](Call &k) { size_t i = (size_t)k.a[0].i; return Ov(i < k.self->o.size() ? local(k.self->o[i]) : nullptr); }},
    {"Double.valueOf", [](Call &k) { Obj *o = made("java/lang/Double"); o->d = k.a[0].d; return Ov(o); }},
    {"Long.valueOf", [](Call &k) { Obj *o = made("java/lang/Long"); o->i = (int64_t)k.a[0].j; return Ov(o); }},
    {"Boolean.valueOf", [](Call &k) { Obj *o = made("java/lang/Boolean"); o->i = k.a[0].i & 1; return Ov(o); }},
    {"*.toString", [](Call &k) { return Sv(k.self->s); }},
    };
    return t;
}

static Method *method(Obj *cls, const string &name, const string &sig, bool field) {
    static std::mutex mu; static std::map<string, Method *> t; std::lock_guard<std::mutex> l(mu);
    string key = cls->s + (field ? ":" : ".") + name + sig; Method *&m = t[key]; if (m) return m;
    m = new Method; m->cls = cls->s; m->name = name; m->sig = sig; m->field = field;
    if (field) { m->ret = sig[0]; return m; }
    for (size_t i = 1; i < sig.size() && sig[i] != ')'; i++) {
        char c = sig[i]; if (c == '[') { while (sig[i] == '[') i++; c = 'L'; if (sig[i] == 'L') while (sig[i] != ';') i++; } else if (c == 'L') while (sig[i] != ';') i++;
        m->args.push_back(c);
    }
    m->ret = sig[sig.find(')') + 1];
    return m;
}
static JV invoke(Cpu *c, Obj *self, Method *m, VaArgs *va, const JV *arr) {
    Call k{c, self, m, {}};
    for (size_t i = 0; i < m->args.size() && i < 16; i++) {
        char t = m->args[i];
        if (arr) k.a[i] = arr[i]; else if (t == 'F' || t == 'D') { k.a[i].d = va->d(); if (t == 'F') { float f = (float)k.a[i].d; k.a[i].j = 0; k.a[i].f = f; } } else k.a[i].j = va->i();
    }
    static const bool trace = getenv("KKH_TRACE_JAVA");
    if (trace) { string s; for (size_t i = 0; i < m->args.size() && i < 16; i++) { char b[40]; Obj *o = m->args[i] == 'L' ? k.a[i].l : nullptr; snprintf(b, sizeof b, "%lld", (long long)k.a[i].j); s += (o ? o->k == Obj::STRING ? "\"" + o->s.substr(0, 90) + "\"" : o->cls : b) + ", "; } logf_("java %s.%s(%s)", m->cls.c_str(), m->name.c_str(), s.c_str()); }
    size_t p = m->cls.rfind('/'); string last = p == string::npos ? m->cls : m->cls.substr(p + 1);
    auto &t = answers(); auto i = t.find(last + "." + m->name); if (i == t.end()) i = t.find("*." + m->name);
    if (i != t.end()) return i->second(k);
    static std::mutex mu; static std::set<Method *> seen; { std::lock_guard<std::mutex> l(mu); if (seen.insert(m).second) LOG("java: default answer for %s.%s%s", m->cls.c_str(), m->name.c_str(), m->sig.c_str()); }
    if (m->ret == 'L') {
        string r = m->sig.substr(m->sig.find(')') + 2); r.pop_back();
        if (r == "java/lang/String") return Sv("");
        return Ov(made(r));
    }
    return none();
}
static Obj *create(Cpu *c, Obj *cls, Method *m, VaArgs *va, const JV *arr) {
    const string &n = cls->s; Obj *o = mk(n.find("Map") != string::npos ? Obj::MAP : n.find("List") != string::npos ? Obj::LIST : Obj::PLAIN, n); local(o);
    if (m && m->args.size() == 1 && n.rfind("java/lang/", 0) == 0) { JV v = arr ? arr[0] : none(); if (!arr) { if (m->args[0] == 'D') v.d = va->d(); else v.j = va->i(); } if (m->args[0] == 'D') o->d = v.d; else o->i = (int64_t)v.j; }
    else if (m && !m->args.empty()) LOG("java: new %s%s", n.c_str(), m->sig.c_str());
    (void)c; return o;
}

// ---- the JNI function table
#define A(i) c->x[i]
#define O(i) ((Obj *)c->x[i])
#define T(i) ((const char *)c->x[i])
static void ret(Cpu *c, char t, JV v) {
    if (t == 'F') { set_ret(c, v.f); return; }
    if (t == 'D') { set_ret(c, v.d); return; }
    if (t == 'Z') c->x[0] = v.j & 1; else if (t == 'V') return; else c->x[0] = v.j;
}
// kind: 0 "...", 1 va_list, 2 jvalue array; at: index of the method argument
template <int at, int kind> static void h_call(Cpu *c) {
    Method *m = (Method *)A(at); if (!m) { logf_("java: call of an unknown method"); guest_backtrace(c); set_ret(c, (int64_t)0); return; }
    if (kind == 2) return ret(c, m->ret, invoke(c, O(1), m, nullptr, (JV *)A(at + 1)));
    VaArgs a = kind ? VaArgs((VaList *)A(at + 1)) : VaArgs(c, at + 1);
    ret(c, m->ret, invoke(c, O(1), m, &a, nullptr));
}
static void h_new(Cpu *c) { VaArgs a(c, 3); set_ret(c, create(c, O(1), (Method *)A(2), &a, nullptr)); }
static void h_newv(Cpu *c) { VaArgs a((VaList *)A(3)); set_ret(c, create(c, O(1), (Method *)A(2), &a, nullptr)); }
static void h_newa(Cpu *c) { set_ret(c, create(c, O(1), (Method *)A(2), nullptr, (JV *)A(3))); }
static void h_unused(Cpu *c) { logf_("JNI function that is not provided"); guest_backtrace(c); c->x[0] = 0; }
static void h_field(Cpu *c) { Method *m = (Method *)A(2); LOG("java: read field %s.%s", m->cls.c_str(), m->name.c_str()); JV v = none(); if (m->ret == 'L' && m->sig == "Ljava/lang/String;") v = Sv(""); ret(c, m->ret, v); }
static void h_setfield(Cpu *) {}
template <int N> static Obj *prim(int64_t n) { Obj *o = mk(Obj::BYTES, "[" + string(1, "ZBCSIJFD"[N])); static const int z[] = {1, 1, 2, 2, 4, 8, 4, 8}; o->esz = z[N]; o->b.resize(n * o->esz); return local(o); }
static int64_t count(Obj *o) { return !o ? 0 : o->k == Obj::OBJS ? (int64_t)o->o.size() : (int64_t)o->b.size() / o->esz; }
static bool instance(Obj *o, Obj *k) { return !o || o->cls == k->s || k->s == "java/lang/Object" || (o->k == Obj::MAP && k->s == "java/util/Map"); }

static uint64_t g_env_tab[240], g_vm_tab[8], g_env, g_vm; static std::once_flag g_once;
static void build() {
    for (auto &e : g_env_tab) e = guest_fn(h_unused, "jni");
    auto set = [](int i, KkhHostFn f) { g_env_tab[i] = guest_fn(f, "jni"); };
#define J(i, sig, ...) set(i, wrap<+[] sig { __VA_ARGS__ }>)
#define EN void *
    J(4, (EN)->int, return 0x10006;);
    J(6, (EN, const char *n)->Obj *, return klass(n););
    J(10, (EN, Obj *)->Obj *, return klass("java/lang/Object"););
    J(11, (EN, Obj *a, Obj *b)->int, return a == b;);
    J(15, (EN)->Obj *, return nullptr;); J(16, (EN)->void, ); J(17, (EN)->void, ); J(228, (EN)->int, return 0;);
    J(14, (EN, Obj *k, const char *m)->int, logf_("the game threw %s: %s", k->s.c_str(), m); return 0;);
    J(18, (EN, const char *m)->void, logf_("JNI fatal error: %s", m); os_exit(134););
    J(19, (EN, int)->int, return 0;); J(20, (EN, Obj *o)->Obj *, return o;); J(26, (EN, int)->int, return 0;);
    J(21, (EN, Obj *o)->Obj *, return ref(o);); J(22, (EN, Obj *o)->void, unref(o);); J(226, (EN, Obj *o)->Obj *, return ref(o);); J(227, (EN, Obj *o)->void, unref(o););
    J(23, (EN, Obj *)->void, ); J(25, (EN, Obj *o)->Obj *, return local(o);); J(24, (EN, Obj *a, Obj *b)->int, return a == b;);
    J(31, (EN, Obj *o)->Obj *, return o->k == Obj::CLASS ? o : klass(o->cls);); J(32, (EN, Obj *o, Obj *k)->int, return instance(o, k););
    for (int i : {33, 113}) J(i, (EN, Obj *k, const char *n, const char *s)->Method *, return method(k, n, s, false););
    for (int i : {94, 144}) J(i, (EN, Obj *k, const char *n, const char *s)->Method *, return method(k, n, s, true););
    set(28, h_new); set(29, h_newv); set(30, h_newa);
    for (int b : {34, 114}) for (int i = 0; i < 30; i += 3) { set(b + i, h_call<2, 0>); set(b + i + 1, h_call<2, 1>); set(b + i + 2, h_call<2, 2>); }
    for (int i = 0; i < 30; i += 3) { set(64 + i, h_call<3, 0>); set(65 + i, h_call<3, 1>); set(66 + i, h_call<3, 2>); }
    for (int i = 0; i < 9; i++) { set(95 + i, h_field); set(145 + i, h_field); set(104 + i, h_setfield); set(154 + i, h_setfield); }
    J(167, (EN, const char *s)->Obj *, return s ? jstr(s) : nullptr;); J(168, (EN, Obj *s)->int, return (int)s->s.size(););
    J(164, (EN, Obj *s)->int, return (int)s->s.size(););
    J(169, (EN, Obj *s, uint8_t *copy)->const char *, if (copy) *copy = 0; if (!s) return nullptr; ref(s); return s->s.c_str(););
    J(170, (EN, Obj *s, const char *)->void, unref(s););
    J(221, (EN, Obj *s, int a, int n, char *o)->void, memcpy(o, s->s.data() + a, n); o[n] = 0;);
    J(171, (EN, Obj *a)->int, return (int)count(a););
    J(172, (EN, int n, Obj *k, Obj *v)->Obj *, Obj *o = local(mk(Obj::OBJS, "[L" + k->s + ";")); for (int i = 0; i < n; i++) o->o.push_back(ref(v)); return o;);
    J(173, (EN, Obj *a, int i)->Obj *, return local(a->o.at(i)););
    J(174, (EN, Obj *a, int i, Obj *v)->void, ref(v); unref(a->o.at(i)); a->o[i] = v;);
    J(175, (EN, int n)->Obj *, return prim<0>(n);); J(176, (EN, int n)->Obj *, return prim<1>(n);); J(177, (EN, int n)->Obj *, return prim<2>(n);); J(178, (EN, int n)->Obj *, return prim<3>(n););
    J(179, (EN, int n)->Obj *, return prim<4>(n);); J(180, (EN, int n)->Obj *, return prim<5>(n);); J(181, (EN, int n)->Obj *, return prim<6>(n);); J(182, (EN, int n)->Obj *, return prim<7>(n););
    for (int i = 0; i < 8; i++) {
        J(183 + i, (EN, Obj *a, uint8_t *copy)->void *, if (copy) *copy = 0; return a->b.data();); J(191 + i, (EN, Obj *, void *, int)->void, );
        J(199 + i, (EN, Obj *a, int s, int n, void *o)->void, memcpy(o, a->b.data() + (size_t)s * a->esz, (size_t)n * a->esz););
        J(207 + i, (EN, Obj *a, int s, int n, const void *o)->void, memcpy(a->b.data() + (size_t)s * a->esz, o, (size_t)n * a->esz););
    }
    J(222, (EN, Obj *a, uint8_t *copy)->void *, if (copy) *copy = 0; return a->b.data();); J(223, (EN, Obj *, void *, int)->void, );
    J(215, (EN, Obj *, void *, int)->int, return 0;); J(217, (EN, Obj *)->int, return 0;); J(218, (EN, Obj *)->int, return 0;);
    J(219, (EN, void **v)->int, *v = &g_vm; return 0;);
    J(229, (EN, void *p, int64_t n)->Obj *, Obj *o = mk(Obj::BUFFER, "java/nio/ByteBuffer"); o->p = p; o->n = n; return local(o););
    J(230, (EN, Obj *o)->void *, return o->p;); J(231, (EN, Obj *o)->int64_t, return o->n;); J(232, (EN, Obj *)->int, return 1;);
    g_env = (uint64_t)g_env_tab;
    auto env = guest_fn(wrap<+[](void *, uint64_t **e, int)->int { *e = &g_env; return 0; }>, "jvm"), ok = guest_fn(wrap<+[](void *)->int { return 0; }>, "jvm");
    g_vm_tab[3] = ok; g_vm_tab[4] = g_vm_tab[6] = g_vm_tab[7] = env; g_vm = (uint64_t)g_vm_tab;
    // A finished guest thread drops its references
    g_vm_tab[5] = guest_fn(wrap<+[](void *)->int { while (!t_locals.empty()) { Obj *o = t_locals.back(); t_locals.pop_back(); unref(o); } return 0; }>, "jvm");
}
uint64_t jni_vm() { std::call_once(g_once, build); return (uint64_t)&g_vm; }
uint64_t jni_env() { std::call_once(g_once, build); return (uint64_t)&g_env; }

// ---- calls from the game loop
static const char *BR = "Java_com_glu_blammo_BlammoRenderer_";
template <class... X> static void br(const char *name, X... x) { native((string(BR) + name).c_str(), [&](Cpu *c, uint64_t f) { guest_call(c, f, jni_env(), klass("com/glu/blammo/BlammoRenderer"), x...); }); }
void app_create(int w, int h) {
    Frame f; br("AppCreate", w, h, jstr("Kardashian"), jstr("13.6.1"), jstr(g_device_id), jstr(g_files), jstr(g_cache), jstr(g_cache), jstr(g_files + "/obb/"), 1, jstr("en_US"), jstr("0123456789abcdef"), 33);
}
void app_resume() { br("AppResume", 0); } void app_pause() { br("AppPause"); } void app_update() { br("AppUpdate"); } void app_render() { br("AppRender"); }
void app_back() { br("AndroidEvent", 4); }     // Android's KEYCODE_BACK
void app_touch(int what, float x, float y) {
    // The game must be told whether a touch was a tap, or every drag also picks what is under it. Android said yes up to
    // 0.3 s and 15 pixels from the start; a mouse button is often held a little longer.
    static float x0, y0; static int64_t t0; static bool tap;
    if (what == 0) { x0 = x; y0 = y; t0 = os_clock(1); tap = true; }
    if (std::max(std::fabs(x - x0), std::fabs(y - y0)) > std::max(15.f, (float)g_game_h * .02f)) tap = false;
    if (what == 0) {
#ifdef _WIN32
        t_touch_down = true;
#endif
        br("AppTouchDown", x, y, 0, 0);
#ifdef _WIN32
        t_touch_down = false;
#endif
    } else if (what == 2) br("AppTouchUp", x, y, 0, 0, (int)(tap && os_clock(1) - t0 < 500000000));
    else { Frame f; Obj *ax = prim<6>(1), *ay = prim<6>(1), *id = prim<4>(1); memcpy(ax->b.data(), &x, 4); memcpy(ay->b.data(), &y, 4); br("AppTouchMove", 1, ax, ay, id); }
}
void app_text(const string &s, uint64_t mgr) { Frame f; br("KeyboardInputMgrChanged", jstr(s), mgr); }
void app_text_done(const string &s, uint64_t mgr, bool ok) { Frame f; br("KeyboardInputMgrDismiss", jstr(s), mgr, (int)ok); }
