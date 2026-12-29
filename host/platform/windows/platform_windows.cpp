// Window, input, sound output, mp3 decoding and folders on Windows 10 and 11.
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <cstdio>
#include <cstring>
#include "../platform.h"

static std::wstring wide(const std::string &s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w((size_t)n, L'\0'); if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n); return w; }
static std::string utf8(const std::wstring &s) { int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr); std::string o((size_t)n, '\0'); if (n) WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &o[0], n, nullptr, nullptr); return o; }
template <class T> static T proc(HMODULE m, const char *n) { return m ? (T)(void *)GetProcAddress(m, n) : nullptr; }

static std::vector<Event> g_ev; static HWND g_win; static HDC g_dc; static bool g_typing; static wchar_t g_high; static int g_sw, g_sh; static WINDOWPLACEMENT g_place;
// Windows does not return from its message loop while the window is dragged or resized. That loop runs on its own
// fiber, which hands control back on a timer, so the game keeps drawing meanwhile.
static void *g_game, *g_pump;
static void push(Event::T t, float x = 0, float y = 0, std::string s = "") { Event e; e.t = t; e.x = x; e.y = y; e.text = std::move(s); g_ev.push_back(std::move(e)); }
static void paste() {
    if (!OpenClipboard(g_win)) return;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (const wchar_t *w = (const wchar_t *)GlobalLock(h)) { push(Event::TEXT, 0, 0, utf8(w)); GlobalUnlock(h); }
    CloseClipboard();
}
static int key_of(WPARAM a, LPARAM b) {
    switch (a) {
    case VK_ESCAPE: return K_ESC; case VK_RETURN: return K_ENTER; case VK_BACK: return K_BACKSPACE; case VK_DELETE: return K_DELETE; case VK_TAB: return K_TAB; case VK_SPACE: return ' '; case VK_SHIFT: return K_SHIFT;
    case VK_LEFT: return K_LEFT; case VK_RIGHT: return K_RIGHT; case VK_UP: return K_UP; case VK_DOWN: return K_DOWN; case VK_PRIOR: return K_PAGEUP; case VK_NEXT: return K_PAGEDOWN; case VK_F1: return K_F1; case VK_F11: return K_F11;
    }
    switch ((b >> 16) & 255) { case 0x11: return 'W'; case 0x1e: return 'A'; case 0x1f: return 'S'; case 0x20: return 'D'; case 0x10: return 'Q'; case 0x12: return 'E'; }      // by place, so they sit together on every keyboard
    if (a >= VK_NUMPAD0 && a <= VK_NUMPAD9) return (int)(a - VK_NUMPAD0) + '0';
    if ((a >= 'A' && a <= 'Z') || (a >= '0' && a <= '9')) return (int)a;
    UINT c = a >= VK_OEM_1 ? MapVirtualKeyW((UINT)a, MAPVK_VK_TO_CHAR) : 0; return c > 32 && c < 127 ? (int)c : 0;
}
static LRESULT CALLBACK on_message(HWND w, UINT m, WPARAM a, LPARAM b) {
    float x = (float)GET_X_LPARAM(b), y = (float)GET_Y_LPARAM(b);
    switch (m) {
    case WM_LBUTTONDOWN: SetCapture(w); push(Event::DOWN, x, y); return 0;
    case WM_MOUSEMOVE: if (a & MK_LBUTTON) push(Event::MOVE, x, y); return 0;
    case WM_LBUTTONUP: push(Event::UP, x, y); ReleaseCapture(); return 0;
    case WM_RBUTTONUP: push(Event::BACK); return 0;
    case WM_KEYDOWN:
        if (GetKeyState(VK_CONTROL) < 0) { if (a == 'V' && g_typing) paste(); return 0; }
        if (int k = key_of(a, b)) { push(Event::KEY); g_ev.back().key = k; } return 0;
    case WM_KEYUP: if (int k = key_of(a, b)) { push(Event::KEYUP); g_ev.back().key = k; } return 0;
    case WM_SYSKEYDOWN: if (a == VK_RETURN) { push(Event::FULLSCREEN); return 0; } break;
    case WM_SYSCHAR: if (a == VK_RETURN) return 0; break;
    case WM_CHAR: {
        wchar_t c = (wchar_t)a;
        if (c >= 0xD800 && c < 0xDC00) g_high = c;
        else if (c >= 32 && c != 127 && g_typing) { std::wstring s; if (c >= 0xDC00 && c < 0xE000) { if (!g_high) return 0; s += g_high; } s += c; g_high = 0; push(Event::TEXT, 0, 0, utf8(s)); }
        return 0; }
    case WM_SETFOCUS: push(Event::FOCUS); return 0;
    case WM_KILLFOCUS: push(Event::BLUR); return 0;
    case WM_CLOSE: push(Event::QUIT); return 0;
    case WM_QUERYENDSESSION: push(Event::BLUR); SwitchToFiber(g_game); return TRUE;    // the game saves when it loses focus
    case WM_TIMER: if (GetCurrentFiber() == g_pump) SwitchToFiber(g_game); return 0;      // only arrives here from inside such a loop, see pump()
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: ValidateRect(w, nullptr); return 0;
    case WM_GETMINMAXINFO: { RECT r{0, 0, g_sh ? MulDiv(270, g_sw, g_sh) : 480, 270}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE); ((MINMAXINFO *)b)->ptMinTrackSize = {r.right - r.left, r.bottom - r.top}; return 0; }
    case WM_SIZING: {       // keep the picture's shape
        RECT *r = (RECT *)b, e{0, 0, 0, 0}; AdjustWindowRect(&e, WS_OVERLAPPEDWINDOW, FALSE); int ew = e.right - e.left, eh = e.bottom - e.top, cw = r->right - r->left - ew, ch = r->bottom - r->top - eh;
        if (a == WMSZ_TOP || a == WMSZ_BOTTOM) r->right = r->left + ew + MulDiv(ch, g_sw, g_sh);
        else { int n = eh + MulDiv(cw, g_sh, g_sw); if (a == WMSZ_TOPLEFT || a == WMSZ_TOPRIGHT) r->top = r->bottom - n; else r->bottom = r->top + n; }
        return TRUE; }
    case WM_DPICHANGED: { RECT *r = (RECT *)b; SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    }
    return DefWindowProcW(w, m, a, b);
}
static void CALLBACK pump(void *) { for (;;) { MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) if (m.message != WM_TIMER) { TranslateMessage(&m); DispatchMessageW(&m); } SwitchToFiber(g_game); } }

static void sharp() {   // real pixels on displays set to 125% and more
    static bool done; if (done) return; done = true; HMODULE u = GetModuleHandleW(L"user32.dll");
    auto f = proc<BOOL(WINAPI *)(HANDLE)>(u, "SetProcessDpiAwarenessContext"); if (!f || !f((HANDLE)-4)) SetProcessDPIAware();
}
void plat_screen(int &w, int &h) { sharp(); w = GetSystemMetrics(SM_CXSCREEN); h = GetSystemMetrics(SM_CYSCREEN); }
bool plat_open(const char *title, int cw, int ch) {
    sharp(); HINSTANCE in = GetModuleHandleW(nullptr); WNDCLASSW c{}; c.style = CS_OWNDC; c.lpfnWndProc = on_message; c.hInstance = in; c.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW); c.hIcon = LoadIconW(in, MAKEINTRESOURCEW(1)); c.lpszClassName = L"KKHNative"; RegisterClassW(&c);
    g_sw = cw; g_sh = ch; RECT area; SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0); int sw = area.right - area.left, sh = area.bottom - area.top; RECT r{0, 0, cw, ch}; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE); int w = r.right - r.left, h = r.bottom - r.top;
    g_win = CreateWindowExW(0, L"KKHNative", wide(title).c_str(), WS_OVERLAPPEDWINDOW, area.left + (sw - w) / 2, area.top + (sh - h) / 2, w, h, nullptr, nullptr, in, nullptr); if (!g_win) return false;
    g_dc = GetDC(g_win); PIXELFORMATDESCRIPTOR p{}; p.nSize = sizeof p; p.nVersion = 1; p.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; p.cColorBits = 24;
    int f = ChoosePixelFormat(g_dc, &p); if (!f || !SetPixelFormat(g_dc, f, &p)) return false;
    HGLRC gl = wglCreateContext(g_dc); if (!gl || !wglMakeCurrent(g_dc, gl)) return false;
    if (auto s = (BOOL(WINAPI *)(int))plat_gl("wglSwapIntervalEXT")) s(1);
    g_game = ConvertThreadToFiber(nullptr); g_pump = CreateFiber(0, pump, nullptr); if (!g_game || !g_pump) return false;
    SetTimer(g_win, 1, 10, nullptr); timeBeginPeriod(1); ShowWindow(g_win, SW_SHOW); SetForegroundWindow(g_win); return true;
}
void plat_poll(std::vector<Event> &out) { SwitchToFiber(g_pump); out.swap(g_ev); g_ev.clear(); }
void plat_held(void (*)()) {}      // not needed: the message loop is on a fiber of its own
void plat_size(int &w, int &h) { RECT r; GetClientRect(g_win, &r); w = r.right; h = r.bottom; }
void plat_swap() { SwapBuffers(g_dc); if (IsIconic(g_win)) Sleep(15); }     // a minimized window is not held back by the display
void *plat_gl(const char *n) { void *p = (void *)wglGetProcAddress(n); if ((intptr_t)p >= -1 && (intptr_t)p <= 3) p = (void *)GetProcAddress(GetModuleHandleW(L"opengl32.dll"), n); return p; }
void plat_fullscreen() {
    LONG_PTR s = GetWindowLongPtrW(g_win, GWL_STYLE); UINT keep = SWP_NOOWNERZORDER | SWP_FRAMECHANGED;
    if (s & WS_CAPTION) {
        MONITORINFO m; m.cbSize = sizeof m; g_place.length = sizeof g_place; if (!GetWindowPlacement(g_win, &g_place) || !GetMonitorInfoW(MonitorFromWindow(g_win, MONITOR_DEFAULTTONEAREST), &m)) return;
        SetWindowLongPtrW(g_win, GWL_STYLE, s & ~(LONG_PTR)WS_OVERLAPPEDWINDOW); RECT &r = m.rcMonitor; SetWindowPos(g_win, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, keep);
    } else { SetWindowLongPtrW(g_win, GWL_STYLE, s | WS_OVERLAPPEDWINDOW); SetWindowPlacement(g_win, &g_place); SetWindowPos(g_win, nullptr, 0, 0, 0, 0, keep | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER); }
}
void plat_clipboard(const std::string &s) {
    std::wstring w = wide(s); HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * 2); if (!h) return; memcpy(GlobalLock(h), w.c_str(), (w.size() + 1) * 2); GlobalUnlock(h);
    if (!OpenClipboard(g_win)) { GlobalFree(h); return; } EmptyClipboard(); if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h); CloseClipboard();
}
void plat_text(bool on) { g_typing = on; }

static void (*g_fill)(int16_t *, int); static HANDLE g_wake; static HWAVEOUT g_wave;
static DWORD WINAPI play(void *) {
    enum { N = 4, F = 768 }; static int16_t pcm[N][F * 2]; static WAVEHDR h[N]; SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    for (int i = 0; i < N; i++) { h[i].lpData = (char *)pcm[i]; h[i].dwBufferLength = F * 4; waveOutPrepareHeader(g_wave, &h[i], sizeof h[i]); h[i].dwFlags |= WHDR_DONE; }
    for (;;) { for (auto &b : h) if (b.dwFlags & WHDR_DONE) { b.dwFlags &= ~(DWORD)WHDR_DONE; g_fill((int16_t *)b.lpData, F); if (waveOutWrite(g_wave, &b, sizeof b)) { b.dwFlags |= WHDR_DONE; Sleep(17); } } WaitForSingleObject(g_wake, 100); }
}
bool plat_audio(void (*fill)(int16_t *, int), int rate) {
    g_fill = fill; g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr); WAVEFORMATEX f{}; f.wFormatTag = WAVE_FORMAT_PCM; f.nChannels = 2; f.nSamplesPerSec = (DWORD)rate; f.wBitsPerSample = 16; f.nBlockAlign = 4; f.nAvgBytesPerSec = (DWORD)rate * 4;
    if (waveOutOpen(&g_wave, WAVE_MAPPER, &f, (DWORD_PTR)g_wake, 0, CALLBACK_EVENT)) return false;
    HANDLE t = CreateThread(nullptr, 0, play, nullptr, 0, nullptr); if (t) CloseHandle(t); return t != nullptr;
}
// Windows' own mp3 decoder. Loaded by hand: the "N" editions come without it and then play without this sound instead of not starting.
bool plat_decode(const uint8_t *mp3, size_t n, int rate, std::vector<int16_t> &out) {
    static HMODULE mp = LoadLibraryW(L"mfplat.dll"), rw = LoadLibraryW(L"mfreadwrite.dll");
    static auto start = proc<HRESULT(WINAPI *)(ULONG, DWORD)>(mp, "MFStartup"); static auto type = proc<HRESULT(WINAPI *)(IMFMediaType **)>(mp, "MFCreateMediaType"); static auto attrs = proc<HRESULT(WINAPI *)(IMFAttributes **, UINT32)>(mp, "MFCreateAttributes");
    static auto bytes = proc<HRESULT(WINAPI *)(IStream *, IMFByteStream **)>(mp, "MFCreateMFByteStreamOnStream"); static auto reader = proc<HRESULT(WINAPI *)(IMFByteStream *, IMFAttributes *, IMFSourceReader **)>(rw, "MFCreateSourceReaderFromByteStream");
    static thread_local HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED); (void)com;
    static bool ok = start && type && attrs && bytes && reader && SUCCEEDED(start(MF_VERSION, MFSTARTUP_LITE)); if (!ok) return false;
    IStream *s = SHCreateMemStream(mp3, (UINT)n); IMFByteStream *b = nullptr; IMFSourceReader *r = nullptr; IMFMediaType *t = nullptr, *got = nullptr; IMFAttributes *a = nullptr;
    const DWORD A = (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM; std::vector<int16_t> raw; UINT32 ch = 0, hz = 0; bool done = false;
    if (s && SUCCEEDED(bytes(s, &b))) {
        IMFAttributes *hint = nullptr; if (SUCCEEDED(b->QueryInterface(IID_IMFAttributes, (void **)&hint))) { hint->SetString(MF_BYTESTREAM_CONTENT_TYPE, L"audio/mpeg"); hint->Release(); }
        if (SUCCEEDED(reader(b, nullptr, &r)) && SUCCEEDED(type(&t))) {
            t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio); t->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM); t->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            if (SUCCEEDED(r->SetCurrentMediaType(A, nullptr, t)) && SUCCEEDED(r->GetCurrentMediaType(A, &got)) && SUCCEEDED(got->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch)) && SUCCEEDED(got->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &hz)))
                for (;;) {
                    DWORD fl = 0; IMFSample *m = nullptr; if (FAILED(r->ReadSample(A, 0, nullptr, &fl, nullptr, &m))) break;
                    if (m) { IMFMediaBuffer *mb; if (SUCCEEDED(m->ConvertToContiguousBuffer(&mb))) { BYTE *p; DWORD k; if (SUCCEEDED(mb->Lock(&p, nullptr, &k))) { raw.insert(raw.end(), (int16_t *)p, (int16_t *)p + k / 2); mb->Unlock(); } mb->Release(); } m->Release(); }
                    if (fl & MF_SOURCE_READERF_ENDOFSTREAM) { done = true; break; }
                }
        }
    }
    for (IUnknown *u : {(IUnknown *)got, (IUnknown *)t, (IUnknown *)a, (IUnknown *)r, (IUnknown *)b, (IUnknown *)s}) if (u) u->Release();
    if (!done && raw.empty()) return false; if (!ch || !hz) return false;
    size_t in = raw.size() / ch, frames = (size_t)((uint64_t)in * (uint64_t)rate / hz); out.resize(frames * 2);
    for (size_t i = 0; i < frames; i++) { uint64_t at = (uint64_t)i * hz; size_t j = (size_t)(at / (uint64_t)rate), k = j + 1 < in ? j + 1 : j; int f = (int)(at % (uint64_t)rate * 32768 / (uint64_t)rate); for (int c = 0; c < 2; c++) { int x = raw[j * ch + (ch > 1 ? c : 0)], y = raw[k * ch + (ch > 1 ? c : 0)]; out[i * 2 + c] = (int16_t)(x + (y - x) * f / 32768); } }
    return true;
}
std::string plat_save_dir() { wchar_t *p = nullptr; std::string s = "."; if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) s = utf8(p); CoTaskMemFree(p); for (char &c : s) if (c == '\\') c = '/'; return s + "/KKHNative"; }
std::string plat_bundled(const char *n) { wchar_t p[32768]; DWORD k = GetModuleFileNameW(nullptr, p, 32768); std::string s = utf8(std::wstring(p, k)); for (char &c : s) if (c == '\\') c = '/'; return s.substr(0, s.rfind('/') + 1) + n; }
bool plat_glyphs(const std::string &s, float px, int weight, TextImage &o) {
    const wchar_t *face[] = {L"Segoe UI Light", L"Segoe UI", L"Segoe UI Semibold"}; const int bold[] = {FW_LIGHT, FW_NORMAL, FW_SEMIBOLD}; std::wstring t = wide(s); HDC d = CreateCompatibleDC(nullptr); if (!d) return false;
    HFONT f = CreateFontW(-(int)(px + .5f), 0, 0, 0, bold[weight], 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, 0, ANTIALIASED_QUALITY, 0, face[weight]); HGDIOBJ of = SelectObject(d, f);
    TEXTMETRICW m; GetTextMetricsW(d, &m); SIZE z; GetTextExtentPoint32W(d, t.c_str(), (int)t.size(), &z); int k = (int)px / 4 + 2;
    o.left = k; o.base = m.tmAscent + k; o.advance = z.cx; o.w = z.cx + 2 * k; o.h = m.tmHeight + 2 * k; o.capital = px * .7f; o.alpha.assign((size_t)o.w * o.h, 0);
    BITMAPINFO b{}; b.bmiHeader.biSize = sizeof b.bmiHeader; b.bmiHeader.biWidth = o.w; b.bmiHeader.biHeight = -o.h; b.bmiHeader.biPlanes = 1; b.bmiHeader.biBitCount = 32; uint8_t *p = nullptr;
    HBITMAP h = CreateDIBSection(d, &b, DIB_RGB_COLORS, (void **)&p, nullptr, 0); bool ok = h && p;
    if (ok) { HGDIOBJ ob = SelectObject(d, h); SetTextColor(d, 0xffffff); SetBkMode(d, TRANSPARENT); TextOutW(d, k, k, t.c_str(), (int)t.size()); GdiFlush(); for (size_t i = 0; i < o.alpha.size(); i++) o.alpha[i] = p[i * 4 + 1]; SelectObject(d, ob); }
    if (h) DeleteObject(h); SelectObject(d, of); DeleteObject(f); DeleteDC(d); return ok;
}
void plat_folder(const std::string &p) { std::wstring w = wide(p); for (wchar_t &c : w) if (c == L'/') c = L'\\'; ShellExecuteW(g_win, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
void plat_message(const std::string &t, const std::string &s) { fprintf(stderr, "%s: %s\n", t.c_str(), s.c_str()); MessageBoxW(g_win, wide(s).c_str(), wide(t).c_str(), MB_OK | MB_ICONINFORMATION); }
