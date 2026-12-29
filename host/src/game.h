// Shared between the main loop and the Java stand-in.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
extern std::string g_files, g_cache, g_device_id;
extern int g_game_w, g_game_h; extern bool g_quit;
void app_create(int w, int h); void app_resume(); void app_pause(); void app_update(); void app_render(); void app_back();
void app_touch(int what, float x, float y);     // 0 down, 1 move, 2 up
void app_text(const std::string &s, uint64_t mgr); void app_text_done(const std::string &s, uint64_t mgr, bool ok);
void text_begin(const char *initial, int filter, int max, uint64_t mgr); void text_end();
int http_local(const std::string &url, const std::string &method, const std::vector<std::pair<std::string, std::string>> &headers, const std::string &body, std::string &reply);
void save_picture(const uint8_t *rgba, int w, int h, const char *path);
bool make_dirs(const std::string &path);
void md5(const uint8_t *p, size_t n, uint8_t out[16]);
