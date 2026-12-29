// The 38 OpenGL ES 2 calls the game makes, on desktop OpenGL 2.1.
#include "host.h"
#include "video.h"
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#ifdef _WIN32
#define GLAPI_ __stdcall
#else
#define GLAPI_
#endif
#define GLFNS(X) \
    X(ActiveTexture, void, (uint32_t a), (a)) X(AttachShader, void, (uint32_t a, uint32_t b), (a, b)) X(BindAttribLocation, void, (uint32_t a, uint32_t b, const char *c), (a, b, c)) \
    X(BindTexture, void, (uint32_t a, uint32_t b), (a, b)) X(BlendFunc, void, (uint32_t a, uint32_t b), (a, b)) X(Clear, void, (uint32_t a), (a)) \
    X(ClearColor, void, (float a, float b, float c, float d), (a, b, c, d)) X(CompileShader, void, (uint32_t a), (a)) X(CreateProgram, uint32_t, (), ()) \
    X(CreateShader, uint32_t, (uint32_t a), (a)) X(DeleteProgram, void, (uint32_t a), (a)) X(DeleteShader, void, (uint32_t a), (a)) \
    X(DeleteTextures, void, (int a, const uint32_t *b), (a, b)) X(Disable, void, (uint32_t a), (a)) X(DisableVertexAttribArray, void, (uint32_t a), (a)) \
    X(DrawElements, void, (uint32_t a, int b, uint32_t c, const void *d), (a, b, c, d)) X(Enable, void, (uint32_t a), (a)) X(EnableVertexAttribArray, void, (uint32_t a), (a)) \
    X(GenTextures, void, (int a, uint32_t *b), (a, b)) X(GetIntegerv, void, (uint32_t a, int *b), (a, b)) X(GetProgramInfoLog, void, (uint32_t a, int b, int *c, char *d), (a, b, c, d)) \
    X(GetProgramiv, void, (uint32_t a, uint32_t b, int *c), (a, b, c)) X(GetShaderInfoLog, void, (uint32_t a, int b, int *c, char *d), (a, b, c, d)) \
    X(GetShaderiv, void, (uint32_t a, uint32_t b, int *c), (a, b, c)) X(GetUniformLocation, int, (uint32_t a, const char *b), (a, b)) X(LinkProgram, void, (uint32_t a), (a)) \
    X(ReadPixels, void, (int a, int b, int c, int d, uint32_t e, uint32_t f, void *g), (a, b, c, d, e, f, g)) X(Scissor, void, (int a, int b, int c, int d), (a, b, c, d)) \
    X(TexImage2D, void, (uint32_t a, int b, int c, int d, int e, int f, uint32_t g, uint32_t h, const void *i), (a, b, c, d, e, f, g, h, i)) \
    X(TexParameterf, void, (uint32_t a, uint32_t b, float c), (a, b, c)) \
    X(TexSubImage2D, void, (uint32_t a, int b, int c, int d, int e, int f, uint32_t g, uint32_t h, const void *i), (a, b, c, d, e, f, g, h, i)) \
    X(Uniform1f, void, (int a, float b), (a, b)) X(Uniform1i, void, (int a, int b), (a, b)) X(Uniform2fv, void, (int a, int b, const float *c), (a, b, c)) \
    X(Uniform3fv, void, (int a, int b, const float *c), (a, b, c)) X(Uniform4fv, void, (int a, int b, const float *c), (a, b, c)) \
    X(UniformMatrix2fv, void, (int a, int b, uint8_t c, const float *d), (a, b, c, d)) X(UniformMatrix3fv, void, (int a, int b, uint8_t c, const float *d), (a, b, c, d)) \
    X(UseProgram, void, (uint32_t a), (a)) X(VertexAttribPointer, void, (uint32_t a, int b, uint32_t c, uint8_t d, int e, const void *f), (a, b, c, d, e, f))
#define HOSTFNS(X) \
    X(ShaderSource, void, (uint32_t a, int b, const char *const *c, const int *d), (a, b, c, d)) X(Viewport, void, (int a, int b, int c, int d), (a, b, c, d)) \
    X(GetError, uint32_t, (), ()) X(PixelStorei, void, (uint32_t a, int b), (a, b)) X(GetString, const char *, (uint32_t a), (a)) \
    X(IsEnabled, uint8_t, (uint32_t a), (a)) X(Finish, void, (), ())
#define FBOFNS(X) \
    X(GenFramebuffers, void, (int a, uint32_t *b)) X(BindFramebuffer, void, (uint32_t a, uint32_t b)) X(FramebufferTexture2D, void, (uint32_t a, uint32_t b, uint32_t c, uint32_t d, int e)) \
    X(CheckFramebufferStatus, uint32_t, (uint32_t a)) X(BlitFramebuffer, void, (int a, int b, int c, int d, int e, int f, int g, int h, uint32_t i, uint32_t j)) \
    X(GenRenderbuffers, void, (int a, uint32_t *b)) X(BindRenderbuffer, void, (uint32_t a, uint32_t b)) X(RenderbufferStorage, void, (uint32_t a, uint32_t b, int c, int d)) \
    X(FramebufferRenderbuffer, void, (uint32_t a, uint32_t b, uint32_t c, uint32_t d))
#define OLDFNS(X) \
    X(PushAttrib, void, (uint32_t a)) X(PopAttrib, void, ()) X(Begin, void, (uint32_t a)) X(End, void, ()) \
    X(TexCoord2f, void, (float a, float b)) X(Vertex2f, void, (float a, float b))
#define D(n, r, p, a) static r(GLAPI_ *p_##n) p;
#define D3(n, r, p) static r(GLAPI_ *p_##n) p;
GLFNS(D) HOSTFNS(D) FBOFNS(D3) OLDFNS(D3)

long g_draws;
static void draw(uint32_t, int, uint32_t, const void *); static void source(uint32_t, int, const char *const *, const int *); static void compile(uint32_t); static void filter(uint32_t, uint32_t, float);
static bool g_check = getenv("KKH_GLCHECK");         // report which call fails, for tests
struct Check { const char *n; ~Check() { if (g_check) if (uint32_t e = p_GetError()) { static std::set<std::pair<uint32_t, std::string>> seen; if (seen.emplace(e, n).second) logf_("gl error %x after gl%s", e, n); } } };
#define W(n, r, p, a) {"gl" #n, wrap<+[] p->r { Check k{#n}; return p_##n a; }>},
// The game turns "no such uniform" (-1) into location 0 and still writes to it, which on a desktop can be a real
// uniform. So it is given every location one higher, and writes to 0 go nowhere.
static int location(uint32_t p, const char *n) { return p_GetUniformLocation(p, n) + 1; }
#define U(n, more, args) {"glUniform" #n, wrap<+[] more->void { if (a > 0) { a--; p_Uniform##n args; } }>},
static const Import tab[] = {{"glGetUniformLocation", wrap<+[](uint32_t p, const char *n)->int { int l = location(p, n); return l ? l : -1; }>},
    U(1f, (int a, float b), (a, b)) U(1i, (int a, int b), (a, b)) U(2fv, (int a, int b, const float *c), (a, b, c)) U(3fv, (int a, int b, const float *c), (a, b, c)) U(4fv, (int a, int b, const float *c), (a, b, c))
    U(Matrix2fv, (int a, int b, uint8_t c, const float *d), (a, b, c, d)) U(Matrix3fv, (int a, int b, uint8_t c, const float *d), (a, b, c, d))
    {"glShaderSource", wrap<source>}, {"glCompileShader", wrap<compile>}, {"glDrawElements", wrap<draw>}, {"glTexParameterf", wrap<filter>}, {"glViewport", wrap<+[](int a, int b, int c, int d)->void { p_Viewport(a, b, c, d); }>}, GLFNS(W)};   // the first entry of a name counts
IMPORTS(tab);
// The game sometimes asks for the filter "GL_UNSIGNED_BYTE", which every driver refuses and leaves the filter as it was
static void filter(uint32_t t, uint32_t n, float v) { if ((n == 0x2800 || n == 0x2801) && ((int)v < 0x2600 || (int)v > 0x2703)) return; Check k{"TexParameterf"}; p_TexParameterf(t, n, v); }
static void draw(uint32_t a, int b, uint32_t c, const void *d) { g_draws++; Check k{"DrawElements"}; p_DrawElements(a, b, c, d); }
static void source(uint32_t sh, int n, const char *const *s, const int *len) {
    std::string t; for (int i = 0; i < n; i++) if (len && len[i] >= 0) t.append(s[i], len[i]); else t += s[i];
    // GLSL ES: precision words mean nothing on a desktop, whose version line must come first
    size_t v = t.find("#version"); if (v != std::string::npos) t.erase(v, t.find('\n', v) - v);
    for (size_t p = 0; (p = t.find("precision ", p)) != std::string::npos;) { size_t e = t.find(';', p); if (e == std::string::npos) break; t.erase(p, e - p + 1); }
    t = "#version 120\n#define lowp\n#define mediump\n#define highp\n" + t;
    if (g_check) logf_("shader: %s", t.c_str());
    const char *c = t.c_str(); p_ShaderSource(sh, 1, &c, nullptr);
}
static void compile(uint32_t s) {
    p_CompileShader(s); int ok = 0; p_GetShaderiv(s, 0x8B81, &ok);
    if (!ok) { char b[1000] = ""; p_GetShaderInfoLog(s, sizeof b, nullptr, b); logf_("shader error: %s", b); }
}

static uint32_t g_fbo, g_tex, g_depth; static int g_w, g_h, g_wh;
bool video_init(void *(*get)(const char *)) {
    bool ok = true;
    auto f = [&](const char *n) { void *p = get(n); if (!p) p = get((std::string(n) + "EXT").c_str()); if (!p) { logf_("OpenGL function %s is missing", n); ok = false; } return p; };
#define L(n, r, p, a) p_##n = (decltype(p_##n))f("gl" #n);
#define L3(n, r, p) p_##n = (decltype(p_##n))f("gl" #n);
    GLFNS(L) HOSTFNS(L) FBOFNS(L3) OLDFNS(L3)
    if (ok) LOG("OpenGL %s, %s", p_GetString(0x1F02), p_GetString(0x1F01));
    return ok;
}
bool video_target(int w, int h) {       // the game draws here; its size never changes
    g_w = w; g_h = h; p_GenTextures(1, &g_tex); p_BindTexture(0xDE1, g_tex);
    p_TexParameterf(0xDE1, 0x2801, 0x2601); p_TexParameterf(0xDE1, 0x2800, 0x2601); p_TexParameterf(0xDE1, 0x2802, 0x812F); p_TexParameterf(0xDE1, 0x2803, 0x812F);
    p_TexImage2D(0xDE1, 0, 0x8058, w, h, 0, 0x1908, 0x1401, nullptr); p_BindTexture(0xDE1, 0);
    p_GenRenderbuffers(1, &g_depth); p_BindRenderbuffer(0x8D41, g_depth); p_RenderbufferStorage(0x8D41, 0x88F0, w, h);
    p_GenFramebuffers(1, &g_fbo); p_BindFramebuffer(0x8D40, g_fbo); p_FramebufferTexture2D(0x8D40, 0x8CE0, 0xDE1, g_tex, 0);
    p_FramebufferRenderbuffer(0x8D40, 0x8D00, 0x8D41, g_depth); p_FramebufferRenderbuffer(0x8D40, 0x8D20, 0x8D41, g_depth);
    if (p_CheckFramebufferStatus(0x8D40) != 0x8CD5) { logf_("the drawing surface could not be made"); return false; }
    p_Viewport(0, 0, w, h); p_ClearColor(0, 0, 0, 1); p_Clear(0x4500); return true;
}
void video_begin() { p_BindFramebuffer(0x8D40, g_fbo); p_Viewport(0, 0, g_w, g_h); }
void video_fit(int ww, int wh, int &x, int &y, int &w, int &h) {
    double q = (double)ww * g_h / ((double)wh * g_w); if (q > .945 && q < 1.058) { x = y = 0; w = ww; h = wh; return; }      // nearly the same shape (a menu or task bar): fill it
    double s = (double)ww / g_w < (double)wh / g_h ? (double)ww / g_w : (double)wh / g_h; w = (int)(g_w * s + .5); h = (int)(g_h * s + .5); x = (ww - w) / 2; y = (wh - h) / 2;
}
void video_present(int ww, int wh) {
    g_wh = wh;
    int x, y, w, h; video_fit(ww, wh, x, y, w, h);
    bool sc = p_IsEnabled(0xC11); if (sc) p_Disable(0xC11);
    p_BindFramebuffer(0x8CA8, g_fbo); p_BindFramebuffer(0x8CA9, 0);
    p_Viewport(0, 0, ww, wh); p_ClearColor(0, 0, 0, 1); p_Clear(0x4000);
    // Some backgrounds stop a few lines short of the top on shapes other than 16:9: leave those lines out
    int cut = g_w * 9 < g_h * 16 - g_h / 10 ? g_h / 360 : 0;
    p_BlitFramebuffer(0, 0, g_w, g_h - cut, x, y, x + w, y + h, 0x4000, 0x2601);
    if (sc) p_Enable(0xC11);
}
void video_read_window(std::vector<uint8_t> &rgba, int w, int h) { rgba.resize((size_t)w * h * 4); p_BindFramebuffer(0x8D40, 0); p_PixelStorei(0xD05, 1); p_ReadPixels(0, 0, w, h, 0x1908, 0x1401, rgba.data()); p_PixelStorei(0xD05, 4); }
void video_read(std::vector<uint8_t> &rgba) {
    rgba.resize((size_t)g_w * g_h * 4); p_BindFramebuffer(0x8D40, g_fbo); p_PixelStorei(0xD05, 1); p_ReadPixels(0, 0, g_w, g_h, 0x1908, 0x1401, rgba.data()); p_PixelStorei(0xD05, 4);
}
void video_rects(const std::vector<VideoRect> &l) {
    if (l.empty()) return; int box[4]; p_GetIntegerv(0xC10, box); bool sc = p_IsEnabled(0xC11); if (!sc) p_Enable(0xC11);
    p_BindFramebuffer(0x8D40, 0); for (auto &r : l) if (r.w > 0 && r.h > 0) { p_Scissor(r.x, g_wh - r.y - r.h, r.w, r.h); p_ClearColor(r.r, r.g, r.b, 1); p_Clear(0x4000); }
    p_ClearColor(0, 0, 0, 1); p_Scissor(box[0], box[1], box[2], box[3]); if (!sc) p_Disable(0xC11);
}
void video_picture(uint32_t &t, const uint8_t *px, int w, int h) {
    int was; p_GetIntegerv(0x8069, &was); if (!t) p_GenTextures(1, &t); p_BindTexture(0xDE1, t);
    p_TexParameterf(0xDE1, 0x2801, 0x2601); p_TexParameterf(0xDE1, 0x2800, 0x2601); p_TexParameterf(0xDE1, 0x2802, 0x812F); p_TexParameterf(0xDE1, 0x2803, 0x812F);
    p_TexImage2D(0xDE1, 0, 0x8058, w, h, 0, 0x1908, 0x1401, px); p_BindTexture(0xDE1, (uint32_t)was);
}
void video_show(uint32_t t, float x, float y, float w, float h, float alpha) {       // corner by corner, so that the game's own vertex setup is not touched
    static uint32_t mine; static int at;
    if (!mine) {
        auto part = [](uint32_t kind, const char *c) { uint32_t s = p_CreateShader(kind); p_ShaderSource(s, 1, &c, nullptr); compile(s); return s; };
        mine = p_CreateProgram(); p_AttachShader(mine, part(0x8B31, "#version 120\nvoid main() { gl_Position = gl_Vertex; gl_TexCoord[0] = gl_MultiTexCoord0; }"));
        p_AttachShader(mine, part(0x8B30, "#version 120\nuniform sampler2D t; uniform float a; void main() { gl_FragColor = texture2D(t, gl_TexCoord[0].xy) * a; }")); p_LinkProgram(mine); at = p_GetUniformLocation(mine, "a");
    }
    int prog, unit, vp[4]; p_GetIntegerv(0x8B8D, &prog); p_GetIntegerv(0x84E0, &unit); p_GetIntegerv(0xBA2, vp); p_BindFramebuffer(0x8D40, 0);
    p_PushAttrib(0xFFFFF); p_UseProgram(mine); p_Uniform1f(at, alpha); p_ActiveTexture(0x84C0); p_Disable(0xC11); p_Disable(0xB71); p_Disable(0xB44); p_Disable(0xB90); p_Enable(0xBE2); p_BlendFunc(1, 0x303); p_BindTexture(0xDE1, t);
    float W = (float)vp[2], H = (float)vp[3], a = x / W * 2 - 1, b = 1 - y / H * 2, c = (x + w) / W * 2 - 1, d = 1 - (y + h) / H * 2;
    p_Begin(7); p_TexCoord2f(0, 0); p_Vertex2f(a, b); p_TexCoord2f(1, 0); p_Vertex2f(c, b); p_TexCoord2f(1, 1); p_Vertex2f(c, d); p_TexCoord2f(0, 1); p_Vertex2f(a, d); p_End();
    p_PopAttrib(); p_ActiveTexture((uint32_t)unit); p_UseProgram((uint32_t)prog);
}
uint32_t video_error() { return p_GetError(); }
