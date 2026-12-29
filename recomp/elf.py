"""Minimal ELF64 reader for libstardomkim.so plus .eh_frame / LSDA parsing."""
import struct, array

class Sym:
    __slots__ = ("name", "info", "shndx", "value", "size")
    def __init__(s, name, info, shndx, value, size):
        s.name, s.info, s.shndx, s.value, s.size = name, info, shndx, value, size
    @property
    def is_func(s): return (s.info & 15) in (2, 10)

class Elf:
    def __init__(self, path):
        d = self.data = open(path, "rb").read()
        assert d[:4] == b"\x7fELF" and struct.unpack_from("<H", d, 18)[0] == 183
        phoff, shoff = struct.unpack_from("<QQ", d, 32)
        phes, phn, shes, shn, shstr = struct.unpack_from("<HHHHH", d, 54)
        self.phoff, self.phnum = phoff, phn
        self.ph = [struct.unpack_from("<IIQQQQQQ", d, phoff + i * phes) for i in range(phn)]
        self.load = [p for p in self.ph if p[0] == 1]
        self.memsize = max(p[3] + p[6] for p in self.load)
        raw = [struct.unpack_from("<IIQQQQIIQQ", d, shoff + i * shes) for i in range(shn)]
        so = raw[shstr][4]
        self.sec = {}
        for r in raw:
            n = d[so + r[0]:d.index(b"\0", so + r[0])].decode()
            self.sec[n] = r            # name,type,flags,addr,off,size,link,info,align,entsize
        # flat image, as the loader lays it out (without .bss tail)
        end = max(p[3] + p[5] for p in self.load)
        m = bytearray((end + 0xffff) & ~0xffff)
        for p in self.load: m[p[3]:p[3] + p[5]] = d[p[2]:p[2] + p[5]]
        self.mem = bytes(m)
        self.words = array.array("I", self.mem[: len(self.mem) & ~3])
        s = self.sec[".dynsym"]; st = self.sec[".dynstr"][4]
        self.syms = []
        for i in range(s[5] // 24):
            n, info, oth, shn, val, sz = struct.unpack_from("<IBBHQQ", d, s[4] + i * 24)
            self.syms.append(Sym(d[st + n:d.index(b"\0", st + n)].decode(), info, shn, val, sz))
        self.relocs = []               # (offset, type, symidx, addend)
        for n in (".rela.dyn", ".rela.plt"):
            r = self.sec[n]
            for i in range(r[5] // 24):
                off, inf, add = struct.unpack_from("<QQq", d, r[4] + i * 24)
                self.relocs.append((off, inf & 0xffffffff, inf >> 32, add))
    def u8(s, a): return s.mem[a]
    def u16(s, a): return struct.unpack_from("<H", s.mem, a)[0]
    def u32(s, a): return struct.unpack_from("<I", s.mem, a)[0]
    def s32(s, a): return struct.unpack_from("<i", s.mem, a)[0]
    def u64(s, a): return struct.unpack_from("<Q", s.mem, a)[0]
    def rng(s, n): r = s.sec[n]; return r[3], r[3] + r[5]

def uleb(m, p):
    r = sh = 0
    while True:
        b = m[p]; p += 1; r |= (b & 127) << sh; sh += 7
        if b < 128: return r, p
def sleb(m, p):
    r = sh = 0
    while True:
        b = m[p]; p += 1; r |= (b & 127) << sh; sh += 7
        if b < 128: return (r - (1 << sh) if b & 64 else r), p

def encval(e, m, p, enc):
    """DWARF EH pointer; pcrel handled, indirect flag left to the caller."""
    if enc == 0xff: return 0, p
    st = p; f = enc & 15
    if f == 0 or f == 4 or f == 12: v = struct.unpack_from("<Q", m, p)[0]; p += 8
    elif f == 1: v, p = uleb(m, p)
    elif f == 2: v = struct.unpack_from("<H", m, p)[0]; p += 2
    elif f == 3: v = struct.unpack_from("<I", m, p)[0]; p += 4
    elif f == 9: v, p = sleb(m, p)
    elif f == 10: v = struct.unpack_from("<h", m, p)[0]; p += 2
    elif f == 11: v = struct.unpack_from("<i", m, p)[0]; p += 4
    else: raise ValueError(hex(enc))
    if v and enc & 0x70 == 0x10: v += st
    return v & (2**64 - 1), p

def eh_frame(e):
    """-> list of (start, size, lsda or 0)"""
    m = e.mem; p, end = e.rng(".eh_frame"); cies = {}; out = []
    while p + 4 <= end:
        ln = e.u32(p)
        if ln == 0: p += 4; continue
        q = p + 4; nxt = q + ln; cid = e.u32(q)
        if cid == 0:
            r = q + 5; z = m.index(b"\0", r); aug = m[r:z].decode(); r = z + 1
            _, r = uleb(m, r); _, r = sleb(m, r); _, r = uleb(m, r)
            fe = 0; le = 0xff
            if aug[:1] == "z":
                _, r = uleb(m, r)
                for ch in aug[1:]:
                    if ch == "R": fe = m[r]; r += 1
                    elif ch == "L": le = m[r]; r += 1
                    elif ch == "P": pe = m[r]; _, r = encval(e, m, r + 1, pe)
                    elif ch == "S": pass
                    else: raise ValueError(aug)
            cies[p] = (aug, fe, le)
        else:
            aug, fe, le = cies[q - cid]
            st, r = encval(e, m, q + 4, fe); sz, r = encval(e, m, r, fe & 15)
            ls = 0
            if aug[:1] == "z":
                _, r = uleb(m, r)
                if le != 0xff: ls, r = encval(e, m, r, le)
            out.append((st, sz, ls))
        p = nxt
    return out

def lsda_pads(e, fstart, a):
    """-> set of landing pad addresses"""
    m = e.mem; enc = m[a]; p = a + 1; lp = fstart
    if enc != 0xff: lp, p = encval(e, m, p, enc)
    if m[p] != 0xff: _, p = uleb(m, p + 1)
    else: p += 1
    ce = m[p]; n, p = uleb(m, p + 1); end = p + n; r = set()
    while p < end:
        _, p = encval(e, m, p, ce); _, p = encval(e, m, p, ce); l, p = encval(e, m, p, ce); _, p = uleb(m, p)
        if l: r.add(lp + l)
    return r
