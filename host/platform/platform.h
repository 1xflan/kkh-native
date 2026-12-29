// The only interface between the shared code and a system's window, sound and folders.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
struct Event { enum T { DOWN, MOVE, UP, BACK, TEXT, ERASE, ENTER, FULLSCREEN, FOCUS, BLUR, QUIT, KEY, KEYUP, CONTROLS } t; float x = 0, y = 0; std::string text; int key = 0; };
// Event::key: capital letters, digits and space as themselves. KEY repeats while held. TEXT comes in addition, while typing is wanted.
enum Key { K_BACKSPACE = 8, K_TAB = 9, K_ENTER = 13, K_SHIFT = 16, K_ESC = 27, K_LEFT = 128, K_RIGHT, K_UP, K_DOWN, K_PAGEUP, K_PAGEDOWN, K_DELETE, K_F1, K_F11 };
bool plat_open(const char *title, int w, int h);        // window that keeps this shape when resized, with an OpenGL 2.1 context, current on this thread
void plat_poll(std::vector<Event> &out);                // x, y in drawable pixels from the top left
void plat_held(void (*frame)());                        // draws a frame. For systems that keep control while a window is resized or a menu is open: call it meanwhile, from inside plat_poll
void plat_size(int &w, int &h);                         // drawable size in pixels
void plat_screen(int &w, int &h);                       // the part of the display a full-screen window gets, in pixels
void plat_swap(); void *plat_gl(const char *name);
void plat_fullscreen(); void plat_clipboard(const std::string &s);
void plat_text(bool on);                                // typed characters are wanted
bool plat_audio(void (*fill)(int16_t *stereo, int frames), int rate);
bool plat_decode(const uint8_t *mp3, size_t n, int rate, std::vector<int16_t> &stereo);
std::string plat_save_dir(); std::string plat_bundled(const char *name);
struct TextImage { int w, h, left, base, advance; float capital; std::vector<uint8_t> alpha; };       // left, base: where the text's start and baseline are in the picture
bool plat_glyphs(const std::string &text, float px, int weight, TextImage &out);    // the system's nearest font to the game's. weight: 0 light, 1 medium, 2 bold
void plat_folder(const std::string &path);               // shows a folder in Finder or Explorer
void plat_message(const std::string &title, const std::string &text);
