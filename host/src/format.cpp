// printf and scanf for guest callers: arguments follow AAPCS64, long is 64 bits, long double is IEEE quad.
#include "host.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cctype>

double VaArgs::quad_to_double(const uint64_t q[2]) {
    uint64_t hi = q[1], lo = q[0]; int e = (hi >> 48) & 0x7fff; uint64_t m = hi & 0xffffffffffffULL;
    double s = hi >> 63 ? -1.0 : 1.0;
    if (e == 0x7fff) return (m | lo) ? NAN : s * INFINITY;
    if (!e && !m && !lo) return s * 0.0;
    double f = (e ? 1.0 : 0.0) + ldexp((double)m, -48) + ldexp((double)lo, -112);
    return s * ldexp(f, (e ? e : 1) - 16383);
}
void double_to_quad(double d, uint64_t q[2]) {
    uint64_t u; memcpy(&u, &d, 8);
    uint64_t s = u >> 63 << 63; int e = (u >> 52) & 0x7ff; uint64_t m = u & 0xfffffffffffffULL;
    if (e == 0x7ff) { q[1] = s | 0x7fffULL << 48 | m >> 4; q[0] = m << 60; return; }
    if (!e) {
        if (!m) { q[0] = 0; q[1] = s; return; }
        while (!(m >> 52)) { m <<= 1; e--; }
        m &= 0xfffffffffffffULL; e++;
    }
    q[1] = s | (uint64_t)(e - 1023 + 16383) << 48 | m >> 4; q[0] = m << 60;
}

static std::string wide(const uint32_t *w, long max) {
    std::string r;
    for (long i = 0; (max < 0 || i < max) && w[i]; i++) {
        uint32_t c = w[i];
        if (c < 0x80) r += (char)c;
        else if (c < 0x800) { r += (char)(0xc0 | c >> 6); r += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { r += (char)(0xe0 | c >> 12); r += (char)(0x80 | (c >> 6 & 63)); r += (char)(0x80 | (c & 63)); }
        else { r += (char)(0xf0 | c >> 18); r += (char)(0x80 | (c >> 12 & 63)); r += (char)(0x80 | (c >> 6 & 63)); r += (char)(0x80 | (c & 63)); }
    }
    return r;
}

std::string guest_format(const char *f, VaArgs &a) {
    std::string out;
    while (*f) {
        if (*f != '%') { const char *e = strchr(f, '%'); size_t n = e ? e - f : strlen(f); out.append(f, n); f += n; continue; }
        if (f[1] == '%') { out += '%'; f += 2; continue; }
        const char *start = f++;
        std::string flags; int width = -1, prec = -1; bool haveprec = false;
        while (*f && strchr("-+ #0'", *f)) { if (*f != '\'') flags += *f; f++; }
        if (*f == '*') { width = (int)a.i(); f++; if (width < 0) { flags += '-'; width = -width; } }
        else if (isdigit((uint8_t)*f)) width = (int)strtol(f, (char **)&f, 10);
        if (*f == '.') {
            f++; haveprec = true;
            if (*f == '*') { prec = (int)a.i(); f++; if (prec < 0) haveprec = false; }
            else if (isdigit((uint8_t)*f)) prec = (int)strtol(f, (char **)&f, 10); else prec = 0;
        }
        int size = 4; bool quad = false, lng = false;
        for (;; f++) {
            if (*f == 'h') size = size == 2 ? 1 : 2;
            else if (*f == 'l') { size = 8; lng = true; }
            else if (*f == 'z' || *f == 'j' || *f == 't' || *f == 'q') size = 8;
            else if (*f == 'L') { quad = true; size = 8; }
            else break;
        }
        std::string spec = "%" + flags;
        if (width >= 0) spec += std::to_string(width);
        if (haveprec) spec += "." + std::to_string(prec);
        char buf[512]; char conv = *f ? *f++ : 0;
        auto emit = [&](auto v) {
            int n = snprintf(buf, sizeof buf, spec.c_str(), v);
            if (n < (int)sizeof buf) { out.append(buf, n > 0 ? n : 0); return; }
            std::string big(n + 1, 0); snprintf(&big[0], n + 1, spec.c_str(), v); big.resize(n); out += big;
        };
        switch (conv) {
        case 'd': case 'i': {
            uint64_t u = a.i(); long long v = size == 8 ? (int64_t)u : size == 4 ? (int32_t)u : size == 2 ? (int16_t)u : (int8_t)u;
            spec += "lld"; emit(v); break; }
        case 'u': case 'x': case 'X': case 'o': {
            uint64_t u = a.i(); unsigned long long v = size == 8 ? u : size == 4 ? (uint32_t)u : size == 2 ? (uint16_t)u : (uint8_t)u;
            spec += "ll"; spec += conv; emit(v); break; }
        case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': case 'a': case 'A': {
            double v = quad ? a.ld() : a.d(); spec += conv; emit(v); break; }
        case 'c': spec += 'c'; emit((int)a.i()); break;
        case 's': case 'S': {
            const char *s = (const char *)a.i(); std::string t;
            if (!s) t = "(null)"; else if (lng || conv == 'S') t = wide((const uint32_t *)s, haveprec ? prec : -1);
            else if (haveprec) t.assign(s, strnlen(s, prec)); else t = s;
            if (haveprec && (int)t.size() > prec) t.resize(prec);
            int pad = width - (int)t.size();
            bool left = flags.find('-') != std::string::npos;
            if (pad > 0 && !left) out.append(pad, ' ');
            out += t;
            if (pad > 0 && left) out.append(pad, ' ');
            break; }
        case 'p': { unsigned long long v = a.i(); spec = "%#llx"; if (v) emit(v); else out += "0x0"; break; }
        case 'n': *(int *)a.i() = (int)out.size(); break;
        case 'm': out += "error"; break;
        default: out.append(start, f - start);
        }
    }
    return out;
}

int guest_scan(const char *s0, const char *f, VaArgs &a) {
    const char *s = s0; int got = 0;
    while (*f) {
        if (isspace((uint8_t)*f)) { while (isspace((uint8_t)*s)) s++; f++; continue; }
        if (*f != '%') { if (*s != *f) return got ? got : (*s ? 0 : -1); s++; f++; continue; }
        f++;
        if (*f == '%') { while (isspace((uint8_t)*s)) s++; if (*s != '%') return got; s++; f++; continue; }
        bool skip = false; if (*f == '*') { skip = true; f++; }
        int width = 0; while (isdigit((uint8_t)*f)) width = width * 10 + *f++ - '0';
        int size = 4; bool quad = false;
        for (;; f++) {
            if (*f == 'h') size = size == 2 ? 1 : 2; else if (strchr("lzjtq", *f) && *f) size = 8; else if (*f == 'L') quad = true, size = 8; else break;
        }
        char conv = *f++;
        if (conv != 'c' && conv != '[' && conv != 'n') { while (isspace((uint8_t)*s)) s++; }
        if (conv != 'n' && !*s) return got ? got : -1;
        switch (conv) {
        case 'n': if (!skip) *(int *)a.i() = (int)(s - s0); break;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
            int base = conv == 'd' || conv == 'u' ? 10 : conv == 'o' ? 8 : conv == 'i' ? 0 : 16;
            std::string t(s, strnlen(s, width ? width : 64)); char *e;
            unsigned long long v = conv == 'd' || conv == 'i' ? (unsigned long long)strtoll(t.c_str(), &e, base) : strtoull(t.c_str(), &e, base);
            if (e == t.c_str()) return got;
            s += e - t.c_str();
            if (skip) break;
            void *p = (void *)a.i(); if (conv == 'p') size = 8;
            if (size == 8) *(uint64_t *)p = v; else if (size == 4) *(uint32_t *)p = (uint32_t)v; else if (size == 2) *(uint16_t *)p = (uint16_t)v; else *(uint8_t *)p = (uint8_t)v;
            got++; break; }
        case 'f': case 'e': case 'g': case 'a': case 'E': case 'G': case 'F': {
            std::string t(s, strnlen(s, width ? width : 128)); char *e; double v = strtod(t.c_str(), &e);
            if (e == t.c_str()) return got;
            s += e - t.c_str();
            if (skip) break;
            void *p = (void *)a.i();
            if (quad) double_to_quad(v, (uint64_t *)p); else if (size == 8) *(double *)p = v; else *(float *)p = (float)v;
            got++; break; }
        case 's': case '[': case 'c': {
            bool set[256]; bool neg = false;
            if (conv == 's') for (int i = 0; i < 256; i++) set[i] = !isspace(i);
            else if (conv == 'c') { for (bool &b : set) b = true; if (!width) width = 1; }
            else {
                for (bool &b : set) b = false;
                if (*f == '^') { neg = true; f++; }
                bool first = true;
                while (*f && (first || *f != ']')) {
                    uint8_t lo = *f++; first = false;
                    if (*f == '-' && f[1] && f[1] != ']') { uint8_t hi = f[1]; f += 2; for (int i = lo; i <= hi; i++) set[i] = true; } else set[lo] = true;
                }
                if (*f) f++;
                if (neg) for (bool &b : set) b = !b;
            }
            const char *b = s; while (*s && set[(uint8_t)*s] && (!width || s - b < width)) s++;
            if (s == b) return got;
            if (skip) break;
            char *p = (char *)a.i(); memcpy(p, b, s - b); if (conv != 'c') p[s - b] = 0;
            got++; break; }
        default: return got;
        }
    }
    return got;
}
