// The Controls screen: shows every key and lets the player change them. Drawn by us in the game's own style, the same on every system.
#pragma once
#include "platform.h"
void controls_load(const std::string &file, const std::string &saves);        // the player's own keys, saved whenever they change one; and the folder the SAVES button opens
int controls_key(int pressed);                      // what the pressed key stands for, as the default key of that action; 0 for nothing
void controls_show(double now); bool controls_shown();
void controls_help();                               // the card that says where to report a bug; it counts as shown too
bool controls_event(const Event &e, int x, int y, int w, int h);     // true: it was for this screen. x, y, w, h: the picture in the window
void controls_place(float x0, float y0, float x1, float y1);     // its place, in parts of the picture
void controls_button(bool on);                      // the button in the game's own settings
bool controls_button_rect(float &x0, float &y0, float &x1, float &y1);       // where it is, in parts of the picture; false while hidden
void controls_draw(int x, int y, int w, int h, double now);
