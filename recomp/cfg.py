"""Function discovery and control-flow recovery."""
import bisect
from elf import Elf, eh_frame, lsda_pads

def sx(v, b): return v - (1 << b) if v >> (b - 1) & 1 else v

# kinds: None = falls through
def branch(w, pc):
    """-> (kind, target) ; kind in b bl bcond br blr ret trap None"""
    if w & 0x7c000000 == 0x14000000:
        return ("bl" if w >> 31 else "b"), pc + 4 * sx(w & 0x3ffffff, 26)
    if w & 0xff000010 == 0x54000000: return "bcond", pc + 4 * sx(w >> 5 & 0x7ffff, 19)
    if w & 0x7e000000 == 0x34000000: return "bcond", pc + 4 * sx(w >> 5 & 0x7ffff, 19)
    if w & 0x7e000000 == 0x36000000: return "bcond", pc + 4 * sx(w >> 5 & 0x3fff, 14)
    if w & 0xfffffc1f == 0xd61f0000: return "br", w >> 5 & 31
    if w & 0xfffffc1f == 0xd63f0000: return "blr", w >> 5 & 31
    if w & 0xfffffc1f == 0xd65f0000: return "ret", w >> 5 & 31
    if w & 0xffe0001f == 0xd4200000 or w >> 16 == 0: return "trap", 0
    return None, 0

class Func:
    __slots__ = ("start", "lo", "hi", "fde", "blocks", "pads", "jt", "name", "extra", "bad", "calls", "ehret", "tails", "blocks_ranges")

class Program:
    def __init__(self, path, valid=None):
        self.valid = valid or (lambda w, pc: w >> 16 != 0)      # instruction check for speculative entries
        e = self.e = Elf(path)
        self.lo, self.hi = e.rng(".text"); self.plo, self.phi = e.rng(".plt")
        self.fdes = sorted(eh_frame(e)); self.fdestart = [f[0] for f in self.fdes]
        self.syms = {}; self.symsize = {}
        for s in e.syms:
            if s.is_func and s.shndx:
                self.syms.setdefault(s.value, s.name); self.symsize[s.value] = max(s.size, self.symsize.get(s.value, 0))
        self._plt()
        self.discover()

    def _plt(self):
        """.plt stub address -> local vaddr or import name"""
        e = self.e; slot = {}
        for off, ty, si, add in e.relocs:
            if ty == 1026: slot[off] = e.syms[si]
        self.plt = {}
        a = self.plo
        while a < self.phi:
            w = e.u32(a)
            if w & 0x9f00001f == 0x90000010 and e.u32(a + 12) == 0xd61f0220:
                page = (a & ~0xfff) + (sx((w >> 5 & 0x7ffff) << 2 | w >> 29 & 3, 21) << 12)
                s = slot.get(page + ((e.u32(a + 4) >> 10 & 0xfff) << 3))
                if s: self.plt[a] = (s.value if s.shndx else None, s.name, page + ((e.u32(a + 4) >> 10 & 0xfff) << 3))
                a += 16
            else: a += 4

    def fde_of(self, a):
        i = bisect.bisect_right(self.fdestart, a) - 1
        if i >= 0 and a < self.fdes[i][0] + self.fdes[i][1]: return self.fdes[i]
        return None

    def intext(self, a): return self.lo <= a < self.hi and not a & 3

    def discover(self):
        e = self.e; W = e.words
        ent = set(self.syms) | set(self.fdestart)
        spec = set()
        for off, ty, si, add in e.relocs:
            if ty == 1027 and self.intext(add): spec.add(add)
            if ty in (257, 1025) and e.syms[si].shndx and self.intext(e.syms[si].value + add): spec.add(e.syms[si].value + add)
        self.reloc_code = set(spec)
        self.funcs = {}; self.rejected = {}; self.unresolved_br = {}; self.jts = {}
        self.brstat = {}
        work = sorted(ent); hard = set(ent)
        self._hard = sorted(hard)
        done = set()
        self.codeptr = set()
        while True:
            while work:
                # bl targets become hard boundaries first, so ranges are stable for the later passes
                new = set()
                for s in work:
                    if s in done: continue
                    done.add(s)
                    f = self.trace(s, s not in hard)
                    if f is None: continue
                    self.funcs[s] = f
                    for t in f.calls | f.tails:
                        t = self.res(t)
                        if t is not None and t not in done and self.intext(t): new.add(t)
                    self.codeptr |= self.ptrs(f)
                hard |= {t for t in new}
                self._hard = sorted(hard)
                work = sorted(new)
            more = {a for a in (spec | self.codeptr) if a not in done}
            if not more: break
            work = sorted(more)
        # re-trace functions without an FDE: their extent may have shrunk after later discoveries
        self.reach = set()
        for s, f in sorted(self.funcs.items()):
            for a, b in f.blocks: self.reach.update(range(a, b, 4))

    def res(self, t):
        if t in self.plt: return self.plt[t][0]
        return t

    def trace(self, s, speculative=False):
        e = self.e; W = e.words
        f = Func(); f.start = s; f.fde = self.fde_of(s); f.pads = set(); f.jt = {}; f.bad = []
        f.calls = set(); f.tails = set(); f.name = self.syms.get(s, ""); f.extra = False; f.ehret = False
        if f.fde:
            f.lo, f.hi = f.fde[0], f.fde[0] + f.fde[1]; f.extra = s != f.lo
            if f.fde[2]: f.pads = {p for p in lsda_pads(e, f.lo, f.fde[2])}
        else:
            i = bisect.bisect_right(self._hard, s)
            f.lo = s; f.hi = min(self._hard[i] if i < len(self._hard) else self.hi, self.hi)
            if s in self.symsize: f.hi = max(f.hi, s + self.symsize[s])      # entries found inside a sized function do not split it
            j = bisect.bisect_right(self.fdestart, s)
            if j < len(self.fdestart): f.hi = min(f.hi, self.fdestart[j])
        leaders = {s} | f.pads; seen = set(); st = list(leaders); ext = set()
        while st:
            pc = st.pop()
            while pc not in seen:
                if not f.lo <= pc < f.hi and pc not in ext:
                    f.tails.add(pc); break
                if speculative and not self.valid(W[pc >> 2], pc):
                    self.rejected[s] = pc; return None
                seen.add(pc)
                w = W[pc >> 2]; k, t = branch(w, pc)
                if k is None:
                    pc += 4; continue
                if k == "trap":
                    f.bad.append(pc); break
                if k == "bl":
                    f.calls.add(t); pc += 4; leaders.add(pc); continue
                if k == "blr": pc += 4; leaders.add(pc); continue
                if k == "ret": break
                if k == "br":
                    ts = self.jumptable(f, pc, t)
                    if ts:
                        f.jt[pc] = ts
                        for x in ts:
                            leaders.add(x); st.append(x)
                    break
                if f.lo <= t < f.hi: leaders.add(t); st.append(t)
                elif self.veneer(f, t): ext |= {t, t + 4}; leaders.add(t); st.append(t)
                else: f.tails.add(t)
                if k == "b": break
                pc += 4; leaders.add(pc)
        # blocks = maximal runs, split at leaders and after terminators
        f.blocks = []; cur = None; prev = None
        for a in sorted(seen):
            if cur is None or a in leaders or a != prev + 4:
                if cur is not None: f.blocks.append((cur, prev + 4))
                cur = a
            prev = a
            k = branch(W[a >> 2], a)[0]
            if k is not None:
                f.blocks.append((cur, a + 4)); cur = None
        if cur is not None: f.blocks.append((cur, prev + 4))
        return f

    def veneer(self, f, t):
        """linker erratum patch: one instruction, then a branch back into f"""
        W = self.e.words
        if not self.intext(t) or branch(W[t >> 2], t)[0]: return False
        k, b = branch(W[t + 4 >> 2], t + 4)
        return k == "b" and f.lo <= b < f.hi and not f.lo <= t < f.hi

    # ---- jump tables
    def finddef(self, f, pc, r):
        """nearest textually previous instruction in f writing xr (integer dest in bits 0-4, or ldp/ldr)"""
        W = self.e.words
        while pc > f.lo:
            pc -= 4; w = W[pc >> 2]
            k, _ = branch(w, pc)
            if k: continue
            top = w >> 25 & 15
            if top in (8, 9, 5, 13):                      # data processing: Rd
                if w & 31 == r: return pc, w
            elif top & 5 == 4 and not w >> 26 & 1:         # integer load/store
                isload = w >> 22 & 1 or (w >> 23 & 1 and (w >> 27 & 7) == 7)
                if isload and (w & 31 == r or ((w >> 27 & 7) == 5 and (w >> 10 & 31) == r)): return pc, w
            elif top & 5 == 4 and w >> 26 & 1 == 0 and w >> 5 & 31 == r: return pc, w
        return None, 0

    def tbase(self, f, pc, r, depth=0):
        """resolve xr = adrp+add constant"""
        p, w = self.finddef(f, pc, r)
        if p is None or depth > 3: return None
        if w & 0xffc00000 == 0x91000000:
            b = self.tbase(f, p, w >> 5 & 31, depth + 1)
            return None if b is None else b + (w >> 10 & 0xfff)
        if w & 0x9f000000 == 0x90000000: return (p & ~0xfff) + (sx((w >> 5 & 0x7ffff) << 2 | w >> 29 & 3, 21) << 12)
        if w & 0x9f000000 == 0x10000000: return p + sx((w >> 5 & 0x7ffff) << 2 | w >> 29 & 3, 21)
        return None

    def jumptable(self, f, pc, r):
        e = self.e; W = e.words
        p, w = self.finddef(f, pc, r)
        if p is None or pc - p > 64: self.brstat[pc] = "tail"; return None
        out = []
        if w & 0xffe00000 in (0x8b000000, 0x8b200000):     # add xd, xn, xm{, ext/shift}
            n, m = w >> 5 & 31, w >> 16 & 31
            ext = w >> 21 & 1; amt = w >> 10 & 7 if ext else w >> 10 & 63
            po, wo = self.finddef(f, p, m); base = self.tbase(f, p, n)
            if amt == 0 and not ext and (wo >> 21) not in (0x5c5,):   # P2 with operands swapped
                po2, wo2 = self.finddef(f, p, n)
                if wo2 and wo2 >> 21 == 0x5c5: n, m = m, n; po, wo = po2, wo2; base = self.tbase(f, p, n)
            if po is None or p - po > 128 or base is None: self.brstat[pc] = "tail"; return None
            size = wo >> 30; tr = wo >> 5 & 31; sc = 4 if amt == 2 else 1
            if wo & 0x3f200c00 == 0x38200800 and size < 3:     # ldr{b,h,sw} rt, [xt, idx]
                sg = (wo >> 23 & 1) or (ext and (w >> 13 & 7) >= 4 and (w >> 13 & 3) == size)
                t = self.tbase(f, po, tr)
                if t is None:                                 # any value the table could hold
                    if size:                                  # table address kept in memory: any instruction of f
                        self.brstat[pc] = "anywhere"; return set(range(f.lo, f.hi, 4))
                    self.brstat[pc] = "anybyte"
                    rg = range(-128, 128) if sg else range(256)
                    return {base + v * sc for v in rg if f.lo <= base + v * sc < f.hi}
                n = 0; sz = 1 << size; cap = self.bound(f, po, wo >> 16 & 31)
                while n < cap and t + sz <= len(e.mem):
                    v = int.from_bytes(e.mem[t:t + sz], "little", signed=bool(sg)); a = base + v * sc
                    if not f.lo <= a < f.hi or a & 3: break
                    out.append(a); t += sz; n += 1
                self.brstat[pc] = "table" if out and (cap == 4096 or n == cap) else "SHORT"; return set(out) or None
        self.brstat[pc] = "tail"; return None

    def bound(self, f, pc, idx):
        """entry count from the nearest `cmp idx, #k; b.hi default` before the table load, else unlimited.
        A wrong guess is loud: the emitted switch traps on any target that is not listed."""
        W = self.e.words; lim = max(f.lo, pc - 160)
        while pc > lim:
            pc -= 4; w = W[pc >> 2]
            if w & 0x7fc0001f == 0x7100001f and w >> 5 & 31 == idx:          # cmp idx, #imm
                n = W[pc + 4 >> 2]
                for q in range(pc + 4, pc + 48, 4):
                    n = W[q >> 2]
                    if n & 0xff00001f in (0x54000008, 0x54000009): return (w >> 10 & 0xfff) + 1
                    if branch(n, q)[0]: break
                return 4096
            if branch(w, pc)[0] in ("ret", "br", "b"): break
            if w >> 25 & 15 in (8, 9, 5, 13) and w & 31 == idx and w & 0x7f000000 not in (0x71000000, 0x6b000000): break
        return 4096

    def ptrs(self, f):
        """code addresses formed by adr / adrp+add in f"""
        W = self.e.words; r = set()
        for a, b in f.blocks:
            for pc in range(a, b, 4):
                w = W[pc >> 2]
                if w & 0x9f000000 == 0x10000000:
                    t = pc + sx((w >> 5 & 0x7ffff) << 2 | w >> 29 & 3, 21)
                    if self.intext(t) and not f.lo <= t < f.hi: r.add(t)
                elif w & 0xffc00000 == 0x91000000:
                    t = self.tbase(f, pc + 4, w & 31)
                    if t is not None and self.intext(t): r.add(t)
        return r

if __name__ == "__main__":
    import sys, time
    from collections import Counter
    t = time.time(); P = Program(sys.argv[1]); print("time", time.time() - t)
    print("functions", len(P.funcs), "with fde", sum(1 for f in P.funcs.values() if f.fde), "extra entries", sum(1 for f in P.funcs.values() if f.extra))
    print("plt local", sum(1 for v in P.plt.values() if v[0]), "imports", sum(1 for v in P.plt.values() if v[0] is None))
    print("reached instrs", len(P.reach), "of", (P.hi - P.lo) // 4, "br", Counter(P.brstat.values()))
    print("rejected spec", len(P.rejected)); print("functions containing trap", sum(1 for f in P.funcs.values() if f.bad))
    print("pads", sum(len(f.pads) for f in P.funcs.values()))
    # coverage inside FDEs / symbols
    miss = 0; gaps = []
    for s, z, l in P.fdes:
        m = [a for a in range(s, s + z, 4) if a not in P.reach]
        miss += len(m)
        if m: gaps.append((len(m), hex(s), hex(m[0]), [hex(P.e.words[a >> 2]) for a in m[:3]]))
    gaps.sort(reverse=True); print("unreached inside FDEs", miss, len(gaps), gaps[:12])
    for a, k in P.brstat.items():
        if k in ("anywhere", "anybyte", "SHORT"): print(k, hex(a))
    # every remaining br must jump to a 64-bit pointer that was loaded or passed in, never to a computed address
    kind = Counter(); odd = []
    owner = {pc: f for f in P.funcs.values() for a, b in f.blocks for pc in (b - 4,)}
    for a, k in P.brstat.items():
        if k != "tail": continue
        r = P.e.words[a >> 2] >> 5 & 31; p, w = P.finddef(owner[a], a, r)
        if p is None: kind["argument register"] += 1
        elif w >> 22 == 0x3e5 or w & 0xffe00000 == 0xf8400000 or w & 0xffc00000 in (0xa9400000, 0xa8c00000): kind["64-bit pointer load"] += 1
        else: odd.append((hex(a), hex(p), hex(w)))
    print("br that are not tables:", dict(kind), "computed:", odd)
    inner = [a for a in P.reloc_code if a not in P.funcs]
    print("relocated code pointers that are not translated functions:", [hex(a) for a in inner][:20])
