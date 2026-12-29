// Sockets with Linux constants and structures. Every connection to the game's old local server port goes to ours.
#include "host.h"
#include "os.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <io.h>
typedef SOCKET Sock; typedef int Len;
static int sock_err() { int e = WSAGetLastError();
    switch (e) { case WSAEWOULDBLOCK: return 11; case WSAEINPROGRESS: return 115; case WSAECONNREFUSED: return 111; case WSAECONNRESET: return 104; case WSAETIMEDOUT: return 110; case WSAENOTCONN: return 107; case WSAEISCONN: return 106; case WSAEADDRINUSE: return 98; case WSAEINTR: return 4; case WSAEALREADY: return 114; }
    return 5; }
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Sock; typedef socklen_t Len;
static int sock_err() { return linux_errno(errno); }
#define closesocket close
#define INVALID_SOCKET (-1)
#endif

// Descriptors from here on are sockets, so read, write and close can tell them from files on every system.
static const int BASE = 0x40000000, MAXS = 256;
static Sock g_s[MAXS]; static bool g_used[MAXS]; static int g_nb[MAXS]; static std::mutex g_lock;
static bool is_sock(int fd) { return fd >= BASE && fd < BASE + MAXS && g_used[fd - BASE]; }
static Sock hs(int fd) { return is_sock(fd) ? g_s[fd - BASE] : (Sock)INVALID_SOCKET; }
// Guest fd_set and similar only hold small numbers, so the game sees 512 + slot and files stay below that.
static const int SHOW = 512;
static int real(int fd) { return fd >= SHOW && fd < SHOW + MAXS ? fd - SHOW + BASE : -1; }
static int add(Sock s) {
    if (s == (Sock)INVALID_SOCKET) { guest_errno = sock_err(); return -1; }
#ifdef SO_NOSIGPIPE
    int on = 1; setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
    std::lock_guard<std::mutex> l(g_lock);
    for (int i = 0; i < MAXS; i++) if (!g_used[i]) { g_used[i] = true; g_s[i] = s; g_nb[i] = 0; return SHOW + i; }
    closesocket(s); guest_errno = 24; return -1;
}
#define S(fd) hs(real(fd))
static int64_t ck(int64_t r) { if (r < 0) guest_errno = sock_err(); return r; }

static int fam_in(int f) { return f == 10 ? AF_INET6 : f; }
static int fam_out(int f) { return f == AF_INET6 ? 10 : f; }
static Len addr_in(const uint8_t *g, uint32_t n, sockaddr_storage &h) {
    memset(&h, 0, sizeof h); if (n > sizeof h) n = sizeof h;
    memcpy(&h, g, n); h.ss_family = 0;
#ifdef __APPLE__
    h.ss_len = (uint8_t)n;
#endif
    h.ss_family = (decltype(h.ss_family))fam_in(*(const uint16_t *)g);
    if (h.ss_family == AF_INET) {
        auto *a = (sockaddr_in *)&h;
        if (ntohs(a->sin_port) == 8377) a->sin_port = htons((uint16_t)g_server_port);
    }
    return (Len)n;
}
static void addr_out(const sockaddr_storage &h, Len n, uint8_t *g, uint32_t *gn) {
    if (!g || !gn) return;
    uint32_t m = (uint32_t)n < *gn ? (uint32_t)n : *gn; memcpy(g, &h, m); if (m >= 2) *(uint16_t *)g = (uint16_t)fam_out(h.ss_family); *gn = (uint32_t)n;
}
static bool opt(int lv, int nm, int &hl, int &hn) {
    if (lv == 1) {
        hl = SOL_SOCKET;
        switch (nm) { case 2: hn = SO_REUSEADDR; return true; case 4: hn = SO_ERROR; return true; case 6: hn = SO_BROADCAST; return true; case 7: hn = SO_SNDBUF; return true;
            case 8: hn = SO_RCVBUF; return true; case 9: hn = SO_KEEPALIVE; return true; case 13: hn = SO_LINGER; return true; case 20: hn = SO_RCVTIMEO; return true; case 21: hn = SO_SNDTIMEO; return true; case 3: hn = SO_TYPE; return true; }
        return false;
    }
    if (lv == 6 && nm == 1) { hl = IPPROTO_TCP; hn = TCP_NODELAY; return true; }
    return false;
}
static int set_block(int fd, bool nb) {
#ifdef _WIN32
    u_long v = nb; int r = ioctlsocket(S(fd), FIONBIO, &v);
#else
    int v = nb, r = ioctl(S(fd), FIONBIO, &v);
#endif
    if (!r) g_nb[fd - SHOW] = nb;
    return (int)ck(r);
}

struct GAddrinfo { int flags, family, type, proto; uint32_t len; uint8_t *addr; char *canon; GAddrinfo *next; };
static int resolve(const char *host, const char *port, const GAddrinfo *hint, GAddrinfo **out) {
    *out = nullptr;
    // Offline by design: only this computer is reachable.
    if (host && strcmp(host, "127.0.0.1") && strcmp(host, "localhost")) { LOG("no name lookup for %s", host); return 8; }
    auto *a = (GAddrinfo *)calloc(1, sizeof(GAddrinfo) + 16); a->family = 2; a->type = hint && hint->type ? hint->type : 1; a->proto = a->type == 1 ? 6 : 17; a->len = 16; a->addr = (uint8_t *)(a + 1);
    *(uint16_t *)a->addr = 2; int p = port ? atoi(port) : 0; a->addr[2] = (uint8_t)(p >> 8); a->addr[3] = (uint8_t)p;
    bool any = !host && hint && (hint->flags & 1); if (!any) { a->addr[4] = 127; a->addr[7] = 1; }
    *out = a; return 0;
}
struct GPoll { int fd; int16_t ev, rev; };
static int do_poll(GPoll *p, uint64_t n, int ms) {
    std::vector<pollfd> h; std::vector<size_t> at; int ready = 0;
    for (size_t i = 0; i < n; i++) {
        p[i].rev = 0;
        if (is_sock(real(p[i].fd))) { pollfd f{}; f.fd = S(p[i].fd); f.events = (short)((p[i].ev & 1 ? POLLIN : 0) | (p[i].ev & 4 ? POLLOUT : 0)); h.push_back(f); at.push_back(i); }
        else if (p[i].fd >= 0) { p[i].rev = p[i].ev & 5; ready++; }     // plain files are always ready
    }
#ifdef _WIN32
    int r = h.empty() ? 0 : WSAPoll(h.data(), (ULONG)h.size(), ready ? 0 : ms);
#else
    int r = h.empty() ? 0 : poll(h.data(), (nfds_t)h.size(), ready ? 0 : ms);
#endif
    if (h.empty() && !ready && ms > 0) os_sleep_ns((int64_t)ms * 1000000);
    if (r < 0) return (int)ck(r);
    for (size_t k = 0; k < h.size(); k++) { short e = h[k].revents; p[at[k]].rev = (int16_t)((e & POLLIN ? 1 : 0) | (e & POLLOUT ? 4 : 0) | (e & POLLERR ? 8 : 0) | (e & POLLHUP ? 16 : 0)); }
    return r + ready;
}
static int do_select(int n, uint64_t *rd, uint64_t *wr, uint64_t *ex, const int64_t *tv) {
    std::vector<GPoll> p;
    auto has = [](uint64_t *s, int i) { return s && (s[i / 64] >> (i % 64) & 1); };
    for (int i = 0; i < n && i < 1024; i++) if (has(rd, i) || has(wr, i)) p.push_back({i, (int16_t)((has(rd, i) ? 1 : 0) | (has(wr, i) ? 4 : 0)), 0});
    int r = do_poll(p.data(), p.size(), tv ? (int)(tv[0] * 1000 + tv[1] / 1000) : -1);
    if (r < 0) return r;
    for (uint64_t *s : {rd, wr, ex}) if (s) memset(s, 0, (n + 63) / 64 * 8);
    int c = 0;
    for (auto &q : p) { if ((q.rev & 25) && (q.ev & 1)) { rd[q.fd / 64] |= 1ull << (q.fd % 64); c++; } if ((q.rev & 12) && (q.ev & 4)) { wr[q.fd / 64] |= 1ull << (q.fd % 64); c++; } }
    return c;
}
static int64_t file_io(int fd, void *b, size_t n, bool w) {
    errno = 0; int64_t r = w ? ::write(fd, b, (unsigned)n) : ::read(fd, b, (unsigned)n); if (r < 0) take_errno(); return r;
}
static int64_t s_recv(int fd, void *b, size_t n, int fl) { return ck(recv(S(fd), (char *)b, (int)n, fl & 2 ? MSG_PEEK : 0)); }
static int64_t s_send(int fd, const void *b, size_t n) { return ck(send(S(fd), (const char *)b, (int)n, 0)); }

static const Import tab[] = {
    F(socket, (int f, int t, int p)->int, int s = add(socket(fam_in(f), t & 15, p)); if (s >= 0 && (t & 0x800)) set_block(s, true); return s;)
    F(connect, (int fd, const uint8_t *a, uint32_t n)->int, sockaddr_storage h; Len l = addr_in(a, n, h); int r = connect(S(fd), (sockaddr *)&h, l); if (r) { guest_errno = sock_err(); if (guest_errno == 11) guest_errno = 115; } return r;)
    F(bind, (int fd, const uint8_t *a, uint32_t n)->int, sockaddr_storage h; Len l = addr_in(a, n, h); return (int)ck(bind(S(fd), (sockaddr *)&h, l));)
    F(listen, (int fd, int n)->int, return (int)ck(listen(S(fd), n));)
    F(accept, (int fd, uint8_t *a, uint32_t *n)->int, sockaddr_storage h; Len l = sizeof h; Sock s = accept(S(fd), (sockaddr *)&h, &l); if (s == (Sock)INVALID_SOCKET) { guest_errno = sock_err(); return -1; } addr_out(h, l, a, n); return add(s);)
    F(getsockname, (int fd, uint8_t *a, uint32_t *n)->int, sockaddr_storage h; Len l = sizeof h; int r = getsockname(S(fd), (sockaddr *)&h, &l); if (!r) addr_out(h, l, a, n); return (int)ck(r);)
    F(getpeername, (int fd, uint8_t *a, uint32_t *n)->int, sockaddr_storage h; Len l = sizeof h; int r = getpeername(S(fd), (sockaddr *)&h, &l); if (!r) addr_out(h, l, a, n); return (int)ck(r);)
    F(shutdown, (int fd, int how)->int, return (int)ck(shutdown(S(fd), how));)
    F(send, (int fd, const void *b, size_t n, int)->int64_t, return s_send(fd, b, n);)
    F(sendto, (int fd, const void *b, size_t n, int, const uint8_t *a, uint32_t al)->int64_t, if (!a) return s_send(fd, b, n); sockaddr_storage h; Len l = addr_in(a, al, h); return ck(sendto(S(fd), (const char *)b, (int)n, 0, (sockaddr *)&h, l));)
    F(recv, (int fd, void *b, size_t n, int fl)->int64_t, return s_recv(fd, b, n, fl);)
    F(recvfrom, (int fd, void *b, size_t n, int fl, uint8_t *a, uint32_t *al)->int64_t, sockaddr_storage h; Len l = sizeof h; int64_t r = recvfrom(S(fd), (char *)b, (int)n, fl & 2 ? MSG_PEEK : 0, (sockaddr *)&h, &l); if (r >= 0) addr_out(h, l, a, al); return ck(r);)
    F(read, (int fd, void *b, size_t n)->int64_t, return is_sock(real(fd)) ? s_recv(fd, b, n, 0) : file_io(fd, b, n, false);)
    F(__read_chk, (int fd, void *b, size_t n)->int64_t, return is_sock(real(fd)) ? s_recv(fd, b, n, 0) : file_io(fd, b, n, false);)
    F(write, (int fd, void *b, size_t n)->int64_t, return is_sock(real(fd)) ? s_send(fd, b, n) : file_io(fd, b, n, true);)
    F(close, (int fd)->int, int r = real(fd); if (is_sock(r)) { std::lock_guard<std::mutex> l(g_lock); closesocket(g_s[r - BASE]); g_used[r - BASE] = false; return 0; } errno = 0; int k = ::close(fd); if (k) take_errno(); return k;)
    F(setsockopt, (int fd, int lv, int nm, const void *v, uint32_t n)->int, int hl; int hn; if (!opt(lv, nm, hl, hn)) return 0; int ms; struct timeval tv; if (hn == SO_RCVTIMEO || hn == SO_SNDTIMEO) { auto *t = (const int64_t *)v; ms = (int)(t[0] * 1000 + t[1] / 1000); tv.tv_sec = (long)t[0]; tv.tv_usec = (int)t[1]; v = sizeof(Sock) == 8 ? (void *)&ms : (void *)&tv; n = sizeof(Sock) == 8 ? 4 : sizeof tv; } return (int)ck(setsockopt(S(fd), hl, hn, (const char *)v, (Len)n));)
    F(getsockopt, (int fd, int lv, int nm, void *v, uint32_t *n)->int, int hl; int hn; if (!opt(lv, nm, hl, hn)) { guest_errno = 92; return -1; } Len l = (Len)*n; int r = getsockopt(S(fd), hl, hn, (char *)v, &l); *n = (uint32_t)l; if (!r && hn == SO_ERROR) *(int *)v = linux_errno(*(int *)v); return (int)ck(r);)
    F(fcntl, (int fd, int cmd, int64_t a)->int, if (!is_sock(real(fd))) return 0; if (cmd == 3) return 2 | (g_nb[fd - SHOW] ? 0x800 : 0); if (cmd == 4) return set_block(fd, a & 0x800); return 0;)
    F(ioctl, (int fd, int req, int *a)->int, if (is_sock(real(fd)) && req == 0x5421) return set_block(fd, *a); guest_errno = 25; return -1;)
    F(poll, (GPoll *p, uint64_t n, int ms)->int, return do_poll(p, n, ms);)
    F(select, (int n, uint64_t *r, uint64_t *w, uint64_t *e, const int64_t *tv)->int, return do_select(n, r, w, e, tv);)
    F(__FD_SET_chk, (int fd, uint64_t *s)->void, if (fd >= 0 && fd < 1024) s[fd / 64] |= 1ull << (fd % 64);)
    F(__FD_ISSET_chk, (int fd, const uint64_t *s)->int, return fd >= 0 && fd < 1024 && (s[fd / 64] >> (fd % 64) & 1);)
    F(socketpair, ()->int, guest_errno = 95; return -1;)
    F(getaddrinfo, (const char *h, const char *p, const GAddrinfo *hint, GAddrinfo **o)->int, return resolve(h, p, hint, o);)
    F(freeaddrinfo, (GAddrinfo *a)->void, free(a);)
    F(gai_strerror, (int)->const char *, return "name not found";)
    F(getnameinfo, (const uint8_t *a, uint32_t, char *h, uint32_t hn, char *s, uint32_t sn, int)->int, if (h && hn) snprintf(h, hn, "%d.%d.%d.%d", a[4], a[5], a[6], a[7]); if (s && sn) snprintf(s, sn, "%d", a[2] << 8 | a[3]); return 0;)
    F(gethostbyname, (const char *)->void *, return nullptr;)
    F(gethostname, (char *b, size_t n)->int, snprintf(b, n, "localhost"); return 0;)
    F(if_nametoindex, (const char *)->unsigned, return 0u;)
    F(inet_ntop, (int f, const void *a, char *b, uint32_t n)->const char *, return inet_ntop(fam_in(f), a, b, n);)
    F(inet_pton, (int f, const char *s, void *o)->int, return inet_pton(fam_in(f), s, o);)
};
IMPORTS(tab);
