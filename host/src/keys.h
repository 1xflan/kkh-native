// Playing with the keyboard: arrows jump between the things that can be tapped, Enter taps.
#pragma once
#include "platform.h"
void keys_event(const Event &e, double now);    // Event::KEY and KEYUP while no text is being typed
void keys_frame(double now);                    // every frame, before the game's update
void keys_mouse();                              // the mouse was used: the frame around the chosen item goes away
void keys_draw(int x, int y, int w, int h);     // over the finished picture, which fills this part of the window
