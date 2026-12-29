// Window, input, sound output, mp3 decoding and folders on macOS.
#define GL_SILENCE_DEPRECATION
#import <Cocoa/Cocoa.h>
#import <AudioToolbox/AudioToolbox.h>
#include <dlfcn.h>
#include "../platform.h"

static std::vector<Event> g_ev; static NSWindow *g_win; static NSOpenGLView *g_view; static bool g_typing;
static void push(Event::T t, float x = 0, float y = 0, std::string s = "") { Event e; e.t = t; e.x = x; e.y = y; e.text = s; g_ev.push_back(e); }

static int key_of(NSEvent *e) {
    switch (e.keyCode) {
    case 53: return K_ESC; case 36: case 76: return K_ENTER; case 51: return K_BACKSPACE; case 117: return K_DELETE; case 48: return K_TAB; case 49: return ' ';
    case 123: return K_LEFT; case 124: return K_RIGHT; case 125: return K_DOWN; case 126: return K_UP; case 116: return K_PAGEUP; case 121: return K_PAGEDOWN; case 122: return K_F1; case 103: return K_F11;
    case 0: return 'A'; case 1: return 'S'; case 2: return 'D'; case 13: return 'W'; case 12: return 'Q'; case 14: return 'E';      // by place, so they sit together on every keyboard
    }
    NSString *c = e.charactersIgnoringModifiers.uppercaseString; unichar u = c.length ? [c characterAtIndex:0] : 0; return u > 32 && u < 127 ? u : 0;
}
@interface GameView : NSOpenGLView <NSWindowDelegate> @end
@implementation GameView
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { return YES; }
- (void)at:(NSEvent *)e as:(Event::T)t { NSPoint p = [self convertPointToBacking:[self convertPoint:e.locationInWindow fromView:nil]]; NSSize s = [self convertSizeToBacking:self.bounds.size]; push(t, (float)p.x, (float)(s.height - p.y)); }
- (void)mouseDown:(NSEvent *)e { [self at:e as:Event::DOWN]; }
- (void)mouseDragged:(NSEvent *)e { [self at:e as:Event::MOVE]; }
- (void)mouseUp:(NSEvent *)e { [self at:e as:Event::UP]; }
- (void)rightMouseDown:(NSEvent *)e { push(Event::BACK); }
- (void)keyUp:(NSEvent *)e { if (int k = key_of(e)) { push(Event::KEYUP); g_ev.back().key = k; } }
- (void)flagsChanged:(NSEvent *)e { if (e.keyCode == 56 || e.keyCode == 60) { push(e.modifierFlags & NSEventModifierFlagShift ? Event::KEY : Event::KEYUP); g_ev.back().key = K_SHIFT; } }
- (void)keyDown:(NSEvent *)e {
    if (e.modifierFlags & NSEventModifierFlagCommand) return;
    if (int k = key_of(e)) { push(Event::KEY); g_ev.back().key = k; if (k < 32 || k >= 128) return; }
    if (g_typing && !(e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl))) push(Event::TEXT, 0, 0, e.characters.UTF8String ?: "");
}
- (void)reshape { [super reshape]; [self.openGLContext update]; }
- (BOOL)windowShouldClose:(NSWindow *)w { push(Event::QUIT); return NO; }
- (void)windowDidResignKey:(NSNotification *)n { push(Event::BLUR); }
- (void)windowDidBecomeKey:(NSNotification *)n { push(Event::FOCUS); }
@end
@interface GameApp : NSObject <NSApplicationDelegate> @end
@implementation GameApp
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)a { push(Event::QUIT); return NSTerminateCancel; }
- (void)controls:(id)s { push(Event::CONTROLS); }
- (void)paste:(id)s { if (g_typing) push(Event::TEXT, 0, 0, [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString].UTF8String ?: ""); }
@end

static void app() {
    static GameApp *d; if (d) return;
    [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular]; d = [GameApp new]; NSApp.delegate = d;
    NSMenu *bar = [NSMenu new], *m = [NSMenu new], *e = [NSMenu new], *v = [NSMenu new]; NSString *n = @"KKH Native";
    for (NSMenu *s in @[m, e, v]) { NSMenuItem *i = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""]; i.submenu = s; }
    [m addItemWithTitle:@"Controls…" action:@selector(controls:) keyEquivalent:@","].target = d; [m addItem:NSMenuItem.separatorItem];
    [m addItemWithTitle:[@"Hide " stringByAppendingString:n] action:@selector(hide:) keyEquivalent:@"h"];
    [m addItemWithTitle:[@"Quit " stringByAppendingString:n] action:@selector(terminate:) keyEquivalent:@"q"];
    e.title = @"Edit"; NSMenuItem *p = [e addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"]; p.target = d;
    v.title = @"View"; NSMenuItem *f = [v addItemWithTitle:@"Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"]; f.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagControl;
    NSApp.mainMenu = bar; [NSApp finishLaunching];
}
void plat_screen(int &w, int &h) { app(); NSRect r = NSScreen.mainScreen.frame; r.size.height -= NSScreen.mainScreen.safeAreaInsets.top; r = [NSScreen.mainScreen convertRectToBacking:r];     // less the camera's notch
     w = (int)r.size.width; h = (int)r.size.height; }
bool plat_open(const char *title, int w, int h) {
    app(); CGFloat s = NSScreen.mainScreen.backingScaleFactor; NSRect r = NSMakeRect(0, 0, w / s, h / s);
    g_win = [[NSWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
    g_win.title = @(title); g_win.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary; g_win.contentAspectRatio = r.size; g_win.contentMinSize = NSMakeSize(270 * w / h, 270); g_win.releasedWhenClosed = NO; [g_win center];
    NSOpenGLPixelFormatAttribute a[] = {NSOpenGLPFADoubleBuffer, NSOpenGLPFAColorSize, 24, NSOpenGLPFAAccelerated, NSOpenGLPFAOpenGLProfile, NSOpenGLProfileVersionLegacy, 0};
    GameView *v = [[GameView alloc] initWithFrame:r pixelFormat:[[NSOpenGLPixelFormat alloc] initWithAttributes:a]]; if (!v || !v.openGLContext) return false;
    v.wantsBestResolutionOpenGLSurface = YES; g_view = v; g_win.contentView = v; g_win.delegate = v; [g_win makeFirstResponder:v]; [g_win makeKeyAndOrderFront:nil]; [NSApp activateIgnoringOtherApps:YES];
    GLint one = 1; [v.openGLContext setValues:&one forParameter:NSOpenGLContextParameterSwapInterval]; [v.openGLContext makeCurrentContext]; return true;
}
void plat_poll(std::vector<Event> &out) {
    static bool inside;     // a frame drawn while macOS holds us in the loop below only takes what has arrived
    if (!inside) @autoreleasepool { inside = true; while (NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES]) [NSApp sendEvent:e]; [NSApp updateWindows]; inside = false; }
    out.swap(g_ev); g_ev.clear();
}
void plat_held(void (*frame)()) {      // resizing and open menus run in this mode until the mouse button is released
    [NSRunLoop.currentRunLoop addTimer:[NSTimer timerWithTimeInterval:1 / 120. repeats:YES block:^(NSTimer *) { frame(); }] forMode:NSEventTrackingRunLoopMode];
}
void plat_size(int &w, int &h) { NSSize s = [g_view convertSizeToBacking:g_view.bounds.size]; w = (int)s.width; h = (int)s.height; }
void plat_swap() { [g_view.openGLContext flushBuffer]; }
void *plat_gl(const char *n) { static void *l = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY); return dlsym(l, n); }
void plat_fullscreen() { [g_win toggleFullScreen:nil]; }
void plat_clipboard(const std::string &s) { [NSPasteboard.generalPasteboard clearContents]; [NSPasteboard.generalPasteboard setString:@(s.c_str()) forType:NSPasteboardTypeString]; }
void plat_text(bool on) { g_typing = on; }

static void (*g_fill)(int16_t *, int);
static void on_buffer(void *, AudioQueueRef q, AudioQueueBufferRef b) { g_fill((int16_t *)b->mAudioData, (int)(b->mAudioDataBytesCapacity / 4)); b->mAudioDataByteSize = b->mAudioDataBytesCapacity; AudioQueueEnqueueBuffer(q, b, 0, nullptr); }
static AudioStreamBasicDescription pcm(int rate) { AudioStreamBasicDescription f{}; f.mSampleRate = rate; f.mFormatID = kAudioFormatLinearPCM; f.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked; f.mBytesPerPacket = f.mBytesPerFrame = 4; f.mFramesPerPacket = 1; f.mChannelsPerFrame = 2; f.mBitsPerChannel = 16; return f; }
bool plat_audio(void (*fill)(int16_t *, int), int rate) {
    g_fill = fill; AudioStreamBasicDescription f = pcm(rate); AudioQueueRef q; if (AudioQueueNewOutput(&f, on_buffer, nullptr, nullptr, nullptr, 0, &q)) return false;
    for (int i = 0; i < 3; i++) { AudioQueueBufferRef b; AudioQueueAllocateBuffer(q, 1024 * 4, &b); on_buffer(nullptr, q, b); }
    return AudioQueueStart(q, nullptr) == 0;
}
struct Mem { const uint8_t *p; SInt64 n; };
static OSStatus rd(void *u, SInt64 at, UInt32 want, void *b, UInt32 *got) { Mem *m = (Mem *)u; SInt64 k = m->n - at; if (k < 0) k = 0; if (k > want) k = want; memcpy(b, m->p + at, (size_t)k); *got = (UInt32)k; return 0; }
static SInt64 sz(void *u) { return ((Mem *)u)->n; }
bool plat_decode(const uint8_t *p, size_t n, int rate, std::vector<int16_t> &out) {
    Mem m{p, (SInt64)n}; AudioFileID a; if (AudioFileOpenWithCallbacks(&m, rd, nullptr, sz, nullptr, kAudioFileMP3Type, &a)) return false;
    ExtAudioFileRef x; if (ExtAudioFileWrapAudioFileID(a, false, &x)) { AudioFileClose(a); return false; }
    AudioStreamBasicDescription f = pcm(rate); ExtAudioFileSetProperty(x, kExtAudioFileProperty_ClientDataFormat, sizeof f, &f); bool ok = true;
    for (;;) { size_t at = out.size(); out.resize(at + 65536); AudioBufferList l; l.mNumberBuffers = 1; l.mBuffers[0] = {2, 65536 * 2, &out[at]}; UInt32 fr = 32768; if (ExtAudioFileRead(x, &fr, &l)) { ok = at > 0; out.resize(at); break; } out.resize(at + fr * 2); if (!fr) break; }
    ExtAudioFileDispose(x); AudioFileClose(a); return ok;
}
std::string plat_save_dir() { return std::string([NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject UTF8String]) + "/KKHNative"; }
std::string plat_bundled(const char *n) { return std::string(NSBundle.mainBundle.resourcePath.UTF8String) + "/" + n; }
bool plat_glyphs(const std::string &s, float px, int weight, TextImage &o) {
    @autoreleasepool {
        NSString *names[] = {@"AvenirNext-Regular", @"AvenirNext-Medium", @"AvenirNext-DemiBold"}; NSFont *f = [NSFont fontWithName:names[weight] size:px] ?: [NSFont systemFontOfSize:px]; NSString *t = @(s.c_str()); if (!t) return false;
        CTLineRef l = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)[[NSAttributedString alloc] initWithString:t attributes:@{NSFontAttributeName: f, NSForegroundColorAttributeName: NSColor.whiteColor}]);
        CGFloat up, down; double adv = CTLineGetTypographicBounds(l, &up, &down, nullptr); int m = (int)px / 4 + 2; o.left = m; o.base = (int)ceil(up) + m; o.advance = (int)lround(adv); o.w = (int)ceil(adv) + 2 * m; o.h = o.base + (int)ceil(down) + m; o.capital = (float)f.capHeight; o.alpha.assign((size_t)o.w * o.h, 0);
        CGContextRef c = CGBitmapContextCreate(o.alpha.data(), (size_t)o.w, (size_t)o.h, 8, (size_t)o.w, nullptr, (CGBitmapInfo)kCGImageAlphaOnly); if (!c) { CFRelease(l); return false; }
        CGContextSetTextPosition(c, m, o.h - o.base); CTLineDraw(l, c); CGContextRelease(c); CFRelease(l); return true;
    }
}
void plat_folder(const std::string &p) { [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:@(p.c_str()) isDirectory:YES]]; }
void plat_message(const std::string &t, const std::string &s) { fprintf(stderr, "%s: %s\n", t.c_str(), s.c_str()); app(); NSAlert *a = [NSAlert new]; a.messageText = @(t.c_str()); a.informativeText = @(s.c_str()); [NSApp activateIgnoringOtherApps:YES]; [a runModal]; }
