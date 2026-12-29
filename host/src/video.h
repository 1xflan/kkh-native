#pragma once
#include <cstdint>
#include <vector>
bool video_init(void *(*get)(const char *)); bool video_target(int w, int h); void video_begin(); void video_present(int ww, int wh);
void video_fit(int ww, int wh, int &x, int &y, int &w, int &h); void video_read(std::vector<uint8_t> &rgba); void video_read_window(std::vector<uint8_t> &rgba, int w, int h); uint32_t video_error();
struct VideoRect { int x, y, w, h; float r, g, b; }; void video_rects(const std::vector<VideoRect> &l);   // window pixels from the top left, after video_present
void video_picture(uint32_t &tex, const uint8_t *rgba, int w, int h);       // a picture of our own, colours already multiplied by alpha
void video_show(uint32_t tex, float x, float y, float w, float h, float alpha);     // over the window, after video_present, in window pixels from the top left
extern long g_draws;
