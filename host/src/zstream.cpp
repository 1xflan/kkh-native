// zlib's streaming calls, over the Rust library, plus the game package (a zip file) and its assets.
#include "host.h"
#include "os.h"
#include <cstdlib>
#include <map>
#include <mutex>
#include <unordered_map>
#include <sys/stat.h>
#include <fcntl.h>

extern "C" {
void *kkh_z_new(int deflate, int level, int zlib_header); void kkh_z_free(void *);
int kkh_z_run(void *z, const uint8_t *in, size_t *in_len, uint8_t *out, size_t *out_len, int flush);
int kkh_server_start(const char *dir, int log);
}
void server_start(const std::string &dir) { g_server_port = kkh_server_start(dir.c_str(), g_verbose); LOG("local server on port %d", g_server_port); }

struct GZ {                         // z_stream with 64-bit long
    const uint8_t *in; uint32_t in_n, p0; uint64_t in_t; uint8_t *out; uint32_t out_n, p1; uint64_t out_t;
    const char *msg; void *state; void *za, *zf, *op; int32_t type, p2; uint64_t adler, res;
};
static_assert(sizeof(GZ) == 112);
struct ZS { void *z; int gz; };     // gz: 0 plain, 1 header still to come, 2 trailer, 3 decide from the first bytes
static int z_open(GZ *s, bool def, int level, int bits) {
    int gz = bits > 47 ? 0 : bits >= 32 ? 3 : bits > 15 ? 1 : 0;
    if (gz) LOG("zlib stream with window bits %d", bits);
    s->state = new ZS{kkh_z_new(def, level, bits > 0), gz}; s->in_t = s->out_t = 0; s->msg = nullptr; s->adler = 1; return 0;
}
static int z_step(GZ *s, int flush) {
    auto *z = (ZS *)s->state; if (!z) return -2;
    if (z->gz == 3 && s->in_n) { z->gz = s->in[0] == 0x1f ? 1 : 0; }
    if (z->gz == 1) {               // gzip: skip the header (simple form), then raw data
        if (s->in_n < 18 || s->in[0] != 0x1f || s->in[1] != 0x8b) return -3;
        const uint8_t *p = s->in + 10; int fl = s->in[3];
        if (fl & 4) p += 2 + (p[0] | p[1] << 8);
        if (fl & 8) { while (*p) p++; p++; }
        if (fl & 16) { while (*p) p++; p++; }
        if (fl & 2) p += 2;
        size_t n = p - s->in; s->in += n; s->in_n -= (uint32_t)n; s->in_t += n;
        kkh_z_free(z->z); z->z = kkh_z_new(0, 6, 0); z->gz = 2;
    }
    size_t i = s->in_n, o = s->out_n; int r = kkh_z_run(z->z, s->in, &i, s->out, &o, flush);
    s->in += i; s->in_n -= (uint32_t)i; s->in_t += i; s->out += o; s->out_n -= (uint32_t)o; s->out_t += o;
    return r;
}
static int z_close(GZ *s) { auto *z = (ZS *)s->state; if (!z) return -2; kkh_z_free(z->z); delete z; s->state = nullptr; return 0; }

// ---- the package
static const uint8_t *g_map; static size_t g_size;
struct Entry { uint32_t at, packed, size; uint16_t method; };
static std::unordered_map<std::string, Entry> g_ent;
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t u16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static bool in_range(size_t at, size_t n, size_t end) { return at <= end && n <= end - at; }
bool assets_open(const std::string &path) {
    if (g_map) os_unmap_file(g_map, g_size);
    g_ent.clear(); g_size = 0; g_map = os_map_file(path, g_size);
    auto bad = [] { g_ent.clear(); if (g_map) os_unmap_file(g_map, g_size); g_map = nullptr; g_size = 0; return false; };
    if (!g_map || g_size < 22) return bad();
    size_t e = g_size - 22;
    while (u32(g_map + e) != 0x06054b50 || u16(g_map + e + 20) != g_size - e - 22) {
        if (!e || g_size - e - 22 >= 65535) return bad();
        e--;
    }
    size_t n = u16(g_map + e + 10), p = u32(g_map + e + 16), bytes = u32(g_map + e + 12);
    // The format uses ordinary single-disk ZIP, not multipart or Zip64 archives.
    if (!n || u16(g_map + e + 4) || u16(g_map + e + 6) || u16(g_map + e + 8) != n || !in_range(p, bytes, e)) return bad();
    size_t central = p, end = p + bytes;
    for (size_t i = 0; i < n; i++) {
        if (!in_range(p, 46, end) || u32(g_map + p) != 0x02014b50) return bad();
        size_t nl = u16(g_map + p + 28), length = 46 + nl + u16(g_map + p + 30) + u16(g_map + p + 32);
        uint32_t lh = u32(g_map + p + 42), packed = u32(g_map + p + 20), unpacked = u32(g_map + p + 24);
        uint16_t method = u16(g_map + p + 10), flags = u16(g_map + p + 8);
        if (!in_range(p, length, end) || !in_range(lh, 30, central) || u32(g_map + lh) != 0x04034b50 ||
            (flags & 1) || (method != 0 && method != 8) || (method == 0 && packed != unpacked) ||
            u16(g_map + lh + 8) != method || u16(g_map + lh + 26) != nl) return bad();
        size_t header = 30 + nl + u16(g_map + lh + 28);
        if (!in_range(lh, header, central) || !in_range((size_t)lh + header, packed, central) ||
            memcmp(g_map + lh + 30, g_map + p + 46, nl)) return bad();
        size_t data = (size_t)lh + header;
        if (data > UINT32_MAX) return bad();
        if (!g_ent.emplace(std::string((const char *)g_map + p + 46, nl), Entry{(uint32_t)data, packed, unpacked, method}).second) return bad();
        p += length;
    }
    if (p != end) return bad();
    return true;
}
static const uint8_t *body(const Entry &e) { return g_map + e.at; }
bool package_find(const char *name, std::vector<uint8_t> &out) {
    auto i = g_ent.find(name); if (i == g_ent.end()) return false;
    const Entry &e = i->second; out.resize(e.size);
    if (e.method == 0) { if (e.size) memcpy(out.data(), body(e), e.size); return true; }
    void *z = kkh_z_new(0, 0, 0); size_t a = e.packed, b = e.size; int r = kkh_z_run(z, body(e), &a, out.data(), &b, 4); kkh_z_free(z);
    if (r == 1 && b == e.size) return true;
    out.clear(); return false;
}
bool asset_find(const char *name, Asset &o) {
    static std::mutex m; static std::map<std::string, std::vector<uint8_t>> unpacked;
    while (name[0] == '.' && name[1] == '/') name += 2;
    std::string full = std::string("assets/") + name; auto i = g_ent.find(full); if (i == g_ent.end()) return false;
    const Entry &e = i->second;
    if (e.method == 0) { o = {body(e), e.size, 0, body(e) - g_map}; return true; }
    std::lock_guard<std::mutex> l(m); auto &u = unpacked[full]; if (u.empty() && e.size && !package_find(full.c_str(), u)) return false;
    o = {u.data(), (int64_t)u.size(), 0, -1}; return true;
}

static const Import tab[] = {
    F(zlibVersion, ()->const char *, return "1.2.11";)
    F(inflateInit_, (GZ *s, const char *, int)->int, return z_open(s, false, 0, 15);)
    F(inflateInit2_, (GZ *s, int bits, const char *, int)->int, return z_open(s, false, 0, bits);)
    F(inflate, (GZ *s, int f)->int, return z_step(s, f);) F(inflateEnd, (GZ *s)->int, return z_close(s);)
    F(deflateInit_, (GZ *s, int level, const char *, int)->int, return z_open(s, true, level, 15);)
    F(deflate, (GZ *s, int f)->int, return z_step(s, f);) F(deflateEnd, (GZ *s)->int, return z_close(s);)
    F(AAssetManager_fromJava, (void *, void *m)->void *, return m ? m : (void *)1;)
    F(AAssetManager_open, (void *, const char *n, int)->Asset *, Asset a; bool ok = asset_find(n, a); LOG("asset %s%s", n, ok ? "" : " (none)"); return ok ? new Asset(a) : nullptr;)
    F(AAsset_close, (Asset *a)->void, delete a;)
    F(AAsset_getLength, (Asset *a)->int64_t, return a->size;)
    F(AAsset_read, (Asset *a, void *b, size_t n)->int, int64_t k = a->size - a->pos; if ((int64_t)n < k) k = n; memcpy(b, a->data + a->pos, k); a->pos += k; return (int)k;)
    F(AAsset_seek, (Asset *a, int64_t o, int w)->int64_t, int64_t p = w == 0 ? o : w == 1 ? a->pos + o : a->size + o; if (p < 0 || p > a->size) return -1; return a->pos = p;)
    F(AAsset_openFileDescriptor, (Asset *a, int64_t *o, int64_t *n)->int, if (a->file_off < 0) return -1; *o = a->file_off; *n = a->size; return os_open(g_paths.assets.c_str(), O_RDONLY, 0);)
};
IMPORTS(tab);
