// A save is one file: "BLFF", a 40-byte header (BLSZ, version 3, a checksum of the rest, its size, whether it is compressed, ..., the time),
// then sections with a table of texts behind them, sealed with a SHA-256. Nothing in it is tied to a phone or an account.
// Phones with 32-bit fields and iPhones store five kinds of section slightly shorter; the engine recognises those by size and converts them itself.
// So nothing is rewritten here: the file is found, checked and put in place.
#include "saves.h"
#include "host.h"
#include "os.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>
using std::string; using Bytes = std::vector<uint8_t>;
extern "C" { void *kkh_z_new(int deflate, int level, int zlib_header); void kkh_z_free(void *); int kkh_z_run(void *, const uint8_t *in, size_t *in_len, uint8_t *out, size_t *out_len, int flush); }
static const size_t MOST = 64 << 20;        // no save comes near this
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }

static string sha256(const uint8_t *p, size_t n) {
    static const uint32_t K[64] = {0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    auto block = [&](const uint8_t *b) {
        uint32_t w[64], s[8]; for (int i = 0; i < 16; i++) w[i] = (uint32_t)b[i * 4] << 24 | (uint32_t)b[i * 4 + 1] << 16 | (uint32_t)b[i * 4 + 2] << 8 | b[i * 4 + 3];
        auto r = [](uint32_t x, int k) { return x >> k | x << (32 - k); };
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (r(w[i - 15], 7) ^ r(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (r(w[i - 2], 17) ^ r(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(s, h, 32);
        for (int i = 0; i < 64; i++) {
            uint32_t a = s[7] + (r(s[4], 6) ^ r(s[4], 11) ^ r(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i], b2 = (r(s[0], 2) ^ r(s[0], 13) ^ r(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            memmove(s + 1, s, 28); s[4] += a; s[0] = a + b2;
        }
        for (int i = 0; i < 8; i++) h[i] += s[i];
    };
    size_t i = 0; for (; i + 64 <= n; i += 64) block(p + i);
    uint8_t t[128] = {}; size_t r = n - i, e = r < 56 ? 64 : 128; memcpy(t, p + i, r); t[r] = 0x80; for (int k = 0; k < 8; k++) t[e - 1 - (size_t)k] = (uint8_t)((uint64_t)n * 8 >> (8 * k));
    block(t); if (e == 128) block(t + 64);
    char o[65]; for (int k = 0; k < 8; k++) snprintf(o + k * 8, 9, "%08x", h[k]); return o;
}

// Inflates and hands on the pieces; false if the data is damaged or `take` has had enough
static bool inflate(const uint8_t *p, size_t n, bool header, const std::function<bool(const uint8_t *, size_t)> &take) {
    void *z = kkh_z_new(0, 0, header); Bytes o(1 << 18); int r = 0;
    while (r == 0) { size_t a = n, b = o.size(); r = kkh_z_run(z, p, &a, o.data(), &b, 0); p += a; n -= a; if (b && !take(o.data(), b)) { r = -1; break; } if (r == 0 && !a && !b) r = -5; }
    kkh_z_free(z); return r == 1;
}

struct Found { Bytes data; uint32_t time; bool plain; };
struct Search { std::vector<Found> good; int bad = 0, newer = 0; };

// The save as a plain file, or nothing if it isn't whole
static void consider(Search &s, Bytes d) {
    if (d.size() < 0x34 || memcmp(d.data(), "BLFF", 4) || memcmp(d.data() + 4, "BLSZ", 4)) return;
    bool plain = !(u32(&d[20]) & 1); auto bad = [&](const char *why) { logf_("import: a save of %zu bytes was left out: %s", d.size(), why); s.bad++; };
    if (u32(&d[8]) != 3 || u32(&d[16]) != d.size() - 44) return bad("its length is wrong");
    if (!plain) {
        size_t want = u32(&d[44]); if (want > MOST) return bad("its length is wrong"); Bytes o(d.begin(), d.begin() + 44);
        if (!inflate(&d[48], d.size() - 48, true, [&](const uint8_t *p, size_t n) { o.insert(o.end(), p, p + n); return o.size() <= want + 44; }) || o.size() != want + 44) return bad("it can't be unpacked");
        uint32_t n = (uint32_t)want, zero = u32(&o[20]) & ~1u; memcpy(&o[16], &n, 4); memcpy(&o[20], &zero, 4); d.swap(o);
    }
    uint32_t sum = 5381; for (size_t i = 44; i < d.size(); i++) sum = sum * 33 + d[i]; if (sum != u32(&d[12]) || d.size() < 0x74) return bad("its checksum is wrong");
    const uint8_t *p = &d[44]; size_t n = d.size() - 44, at = 8, texts = u32(p + 4); uint32_t count = u32(p);
    if (count >> 31) { at = 72; if (sha256(p + at, n - at) != string((const char *)p + 8, 64)) return bad("its seal is wrong"); }
    bool player = false; if (texts > n) return bad("its sections are damaged");
    for (uint32_t i = 0; i < (count & 0x7fffffff); i++) {
        if (texts < 20 || at > texts - 20) return bad("its sections are damaged");
        uint32_t tag = u32(p + at), version = u32(p + at + 8), size = u32(p + at + 12); if (size > texts - at - 20) return bad("its sections are damaged");
        if (tag == 0x52594c50) { player = true; if (version > 21) { s.newer++; return bad("it is from a newer version"); } logf_("import: a whole save, player version %u in the %s layout", version, version == 21 && size == 0x21170 ? "iPhone and 32-bit" : "64-bit or older"); }
        at += 20 + size;
    }
    if (!player) return bad("there is no player in it");
    uint32_t t = u32(&d[40]); s.good.push_back({std::move(d), t, plain});
}

// The files inside an archive of the kind phones make (tar), given in pieces
struct Tar {
    Search &s; uint8_t h[512]; size_t have = 0; uint64_t left = 0, pad = 0; bool keep = false; Bytes d;
    bool take(const uint8_t *p, size_t n) {
        while (n) {
            if (left) { size_t k = (size_t)std::min<uint64_t>(n, left); if (keep) d.insert(d.end(), p, p + k); if (keep && d.size() >= 4 && memcmp(d.data(), "BLFF", 4)) { keep = false; d.clear(); } p += k; n -= k; if (!(left -= k) && keep) { consider(s, std::move(d)); d.clear(); } continue; }
            if (pad) { size_t k = (size_t)std::min<uint64_t>(n, pad); p += k; n -= k; pad -= k; continue; }
            size_t k = std::min(n, 512 - have); memcpy(h + have, p, k); have += k; p += k; n -= k; if (have < 512) continue;
            have = 0; char z[13] = {}; memcpy(z, h + 124, 12); left = strtoull(z, nullptr, 8); pad = (512 - left % 512) % 512; keep = left <= MOST && (h[156] == '0' || !h[156]); d.clear();
        }
        return true;
    }
};
static void unzip(Search &s, const uint8_t *f, size_t n) {
    size_t e = n >= 22 ? n - 22 : 0; while (e && n - e < 66000 && u32(f + e) != 0x06054b50) e--; if (n < 22 || u32(f + e) != 0x06054b50) return;
    size_t at = u32(f + e + 16); for (uint32_t i = 0, k = u16(f + e + 10); i < k && at + 46 <= n && u32(f + at) == 0x02014b50; i++) {
        uint32_t how = u16(f + at + 10), in = u32(f + at + 20), out = u32(f + at + 24); size_t h = u32(f + at + 42); at += 46 + u16(f + at + 28) + u16(f + at + 30) + u16(f + at + 32);
        if (out < 100 || out > MOST || h + 30 > n) continue; size_t b = h + 30 + u16(f + h + 26) + u16(f + h + 28); if (b > n || in > n - b) continue;
        if (how == 0) { if (in >= 4 && !memcmp(f + b, "BLFF", 4)) consider(s, Bytes(f + b, f + b + in)); continue; }
        if (how != 8) continue; Bytes d; inflate(f + b, in, false, [&](const uint8_t *p, size_t m) { d.insert(d.end(), p, p + m); return d.size() <= MOST && (d.size() < 4 || !memcmp(d.data(), "BLFF", 4)); }); consider(s, std::move(d));
    }
}
static void look(Search &s, const string &path, bool dir, int depth) {
    if (dir) {
        std::vector<std::pair<string, int>> l; void *d = os_opendir(path.c_str()); if (!d) return; string n; int k; while (os_readdir(d, n, k)) if (n != "." && n != "..") l.push_back({n, k}); os_closedir(d);
        if (depth < 12) for (auto &e : l) look(s, path + "/" + e.first, e.second, depth + 1); return;
    }
    FILE *f = os_fopen(path.c_str(), "rb"); if (!f) return; uint8_t h[24] = {}; size_t n = fread(h, 1, 24, f); fclose(f); if (n < 24) return;
    bool save = !memcmp(h, "BLFF", 4), zip = !memcmp(h, "PK\3\4", 4), ab = !memcmp(h, "ANDROID BACKUP\n", 15), tar = false; if (!save && !zip && !ab) { size_t l = path.size(); tar = l > 4 && path.substr(l - 4) == ".tar"; if (!tar) return; }
    size_t size = 0; const uint8_t *m = os_map_file(path, size); if (!m) return; logf_("import: looking at %s, %zu bytes", path.c_str(), size); struct Close { const uint8_t *p; size_t n; ~Close() { os_unmap_file(p, n); } } close{m, size};
    if (save) { if (size <= MOST) consider(s, Bytes(m, m + size)); } else if (zip) unzip(s, m, size);
    else {
        Tar t{s}; if (tar) { t.take(m, size); return; }
        size_t at = 15; string line[3]; for (auto &l : line) { while (at < size && m[at] != '\n' && l.size() < 40) l += (char)m[at++]; at++; }      // version, compressed, encryption
        if (line[2] != "none") { logf_("import: this Android backup has a password"); s.bad++; } else if (at < size) { if (line[1] == "1") inflate(m + at, size - at, true, [&](const uint8_t *p, size_t k) { return t.take(p, k); }); else t.take(m + at, size - at); }
    }
}

static const char NOTE[] = "Put your save here.txt";
string saves_import(const string &dir) {
    string in = dir + "/Import"; os_mkdir(in.c_str());
    if (OsStat st; os_stat((in + "/" + NOTE).c_str(), st)) if (FILE *f = os_fopen((in + "/" + NOTE).c_str(), "wb")) {
        fputs("Put a copy of your save in this folder, then start the game again.\r\n\r\n"
              "It can be the file default.sav from an Android phone, an iPhone or another computer,\r\n"
              "a folder or a zip with that file in it, or an Android backup (backup.ab).\r\n\r\n"
              "The progress you have now is kept in the folder Backups, next to this one.\r\n"
              "To go back to it, put the default.sav from there in this folder.\r\n", f); fclose(f);
    }
    std::vector<std::pair<string, int>> l; void *d = os_opendir(in.c_str()); if (!d) return ""; string n; int k;
    while (os_readdir(d, n, k)) if (n[0] != '.' && n != NOTE && n != "desktop.ini" && n != "Thumbs.db" && !(k && (n.rfind("Imported ", 0) == 0 || n.rfind("Not used ", 0) == 0))) l.push_back({n, k});
    os_closedir(d); if (l.empty()) return "";
    Search s; for (auto &e : l) look(s, in + "/" + e.first, e.second, 0);
    struct tm t; os_localtime(os_clock(0) / 1000000000, t); char when[40]; snprintf(when, sizeof when, "%04d-%02d-%02d %02d.%02d.%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    // Out of the way first: what stays in this folder would replace the player's progress again at the next start
    string to = in + (s.good.empty() ? "/Not used " : "/Imported ") + when; os_mkdir(to.c_str()); bool moved = true; for (auto &e : l) moved &= !os_rename((in + "/" + e.first).c_str(), (to + "/" + e.first).c_str());
    if (s.good.empty()) return s.newer ? "This save is from a newer version of the game than this one, so it can't be used. Your progress is unchanged." : s.bad ? "The save in the Import folder is damaged or has a password, so it wasn't used. Your progress is unchanged.\n\nTry copying it again." : "There is no save in what was put in the Import folder. Your progress is unchanged.\n\nThe file to look for is default.sav.";
    if (!moved) return "The save in the Import folder can't be moved, so it wasn't used. Your progress is unchanged.\n\nIs one of its files open in another program?";
    Found *best = &s.good[0]; for (auto &g : s.good) if (g.time > best->time || (g.time == best->time && g.plain && !best->plain)) best = &g;
    string files = dir + "/files", back = dir + "/Backups", fresh = files + "/import.tmp"; os_mkdir(files.c_str());
    FILE *f = os_fopen(fresh.c_str(), "wb"); bool ok = f && fwrite(best->data.data(), 1, best->data.size(), f) == best->data.size(); if (f) ok &= !fclose(f);
    if (!ok) { os_unlink(fresh.c_str()); return "The save couldn't be brought in: the disk may be full. Your progress is unchanged.\n\nThe save is still in the Import folder, in \"Imported " + string(when) + "\"."; }
    // Everything of the current career goes to one backup folder
    std::vector<string> old; if ((d = os_opendir(files.c_str()))) { while (os_readdir(d, n, k)) if (!k && (n.find(".sav") != string::npos || n == "permdata.blpd")) old.push_back(n); os_closedir(d); }
    bool had = false; if (!old.empty()) { os_mkdir(back.c_str()); back += string("/") + when; os_mkdir(back.c_str()); }
    for (auto &o : old) { if (os_rename((files + "/" + o).c_str(), (back + "/" + o).c_str())) { logf_("import: %s could not be backed up", o.c_str()); ok = false; break; } had |= o == "default.sav"; }
    ok = ok && !os_rename(fresh.c_str(), (files + "/default.sav").c_str());
    if (!ok) { for (auto &o : old) os_rename((back + "/" + o).c_str(), (files + "/" + o).c_str()); os_unlink(fresh.c_str()); return "The save couldn't be brought in, because the current one is in use. Your progress is unchanged."; }
    logf_("import: save of %zu bytes in place, chosen from %zu", best->data.size(), s.good.size());
    time_t w = best->time; struct tm m; char day[40] = ""; if (os_localtime(w, m)) snprintf(day, sizeof day, ", last played on %04d-%02d-%02d", m.tm_year + 1900, m.tm_mon + 1, m.tm_mday);
    return string("Your save is in") + day + "." + (had ? "\n\nThe progress you had here is kept in the folder Backups." : "");
}
