#!/usr/bin/env python3
"""Static recompiler: libstardomkim.so (ARM64) -> C.   recomp.py <lib.so> <outdir> [--report]"""
import sys, os, re, time, pickle
from collections import Counter, defaultdict
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))      # not a given with every Python
from cfg import Program, branch
import a64

X = lambda *r: sum(1 << n for n in r)
XR = lambda a, b: sum(1 << n for n in range(a, b + 1))
VR = lambda a, b: XR(32 + a, 32 + b)
SP, FL, LR = 1 << 31, 1 << 64, 1 << 30
ALL = (1 << 64) - 1
CSAVE = XR(19, 29) | SP | VR(8, 15)        # preserved over calls
CSCR = ALL & ~CSAVE                        # clobbered by calls (x30 included)
ARGS = XR(0, 8) | VR(0, 7)
RES = XR(0, 1) | VR(0, 3)
BLOCK_TERM = ("bl", "blr", "ret", "br", "b", "bcond", "trap")

class Block:
    __slots__ = ("a", "b", "U", "D", "kind", "t", "succ", "callee", "ret", "ins", "live", "dirty", "flush", "fU", "fD", "fout", "after")

class Recomp:
    def __init__(self, path):
        self.cache = {}
        self.P = Program(path, lambda w, pc: branch(w, pc)[0] not in ("trap",) and self.dec(w, pc) is not None)
        self.unknown = {}; self.imports = {}
        for v in self.P.plt.values():
            if v[0] is None: self.imports[v[1]] = v[2]
        self.build(); self.oddities(); self.interproc()

    def dec(self, w, pc):
        # position dependent: branches, adr/adrp, literal loads
        if w & 0x1f000000 == 0x10000000 or w & 0x3b000000 == 0x18000000 or branch(w, pc)[0]: return a64.decode(w, pc)
        try: return self.cache[w]
        except KeyError:
            r = self.cache[w] = a64.decode(w, 0); return r

    def callee(self, t):
        """-> ('f', addr) local function, ('i', name) import"""
        P = self.P
        if t in P.plt:
            a, n, slot = P.plt[t]
            if a is None: return ("i", n)
            t = a
        return ("f", t) if t in P.funcs else ("x", t)

    def build(self):
        W = self.P.e.words; self.B = {}
        for s, f in self.P.funcs.items():
            bl = {}; f.blocks_ranges = f.blocks; starts = {a for a, _ in f.blocks}
            for a, b in f.blocks:
                k = Block(); k.a, k.b = a, b; k.U = k.D = 0; k.kind = None; k.succ = []; k.callee = None; k.ret = 0; k.ins = ins = []; k.t = 0
                for pc in range(a, b, 4):
                    i = self.dec(W[pc >> 2], pc)
                    if i is None:
                        self.unknown.setdefault(pc, W[pc >> 2]); k.kind = "trap"; ins.append((pc, None)); break
                    ins.append((pc, i))
                    k.U |= i.use & ~k.D; k.D |= i.df
                    if i.kind: k.kind, k.t = i.kind, i.target
                if k.kind in ("bl", "blr"):
                    k.D &= ~LR; k.ret = b
                    k.callee = self.callee(k.t) if k.kind == "bl" else ("r", k.t)
                    if b in starts: k.succ = [b]
                    if k.callee == ("i", "sigsetjmp"): f.pads.add(b)
                elif k.kind == "br":
                    if a_ := f.jt.get(b - 4): k.succ = sorted(a_); k.kind = "jt"
                    else: k.kind = "tail"; k.callee = ("r", k.t)
                elif k.kind in ("b", "bcond"):
                    # out-of-function targets are tail calls; for a conditional one the callee is noted too
                    if k.t in starts: k.succ = [k.t]
                    else: k.callee = self.callee(k.t); k.kind = "tail" if k.kind == "b" else "bcond"
                    if k.kind == "bcond" and b in starts: k.succ.append(b)
                elif k.kind is None and b in starts: k.succ = [b]
                if k.kind in (None, "bl", "blr", "bcond") and b not in starts: k.after = self.callee(b)   # falls out of f
                else: k.after = None
                bl[a] = k
            f.blocks = bl; f.tails = None
            f.pads = {p for p in f.pads if p in bl}
            # __builtin_eh_return epilogue (libgcc unwinder): add sp, sp, x4 ... ret goes to the landing pad
            f.ehret = any(W[pc >> 2] == 0x8b2463ff for a, b in f.blocks_ranges for pc in range(a, b, 4))

    strict = False              # True: only registers certainly read (used by the ABI check, not for code)
    def need(self, c):
        if c is None or self.strict and c[0] != "f": return 0
        if self.strict and (self.strict == 2 or self.P.funcs[c[1]].ehret): return 0
        if c[0] == "f": return self.LI.get(c[1], 0) & CSCR
        return ARGS

    def interproc(self):
        """registers (caller-saved ones and flags) each function may read on entry"""
        F = self.P.funcs; self.LI = {s: 0 for s in F}; callers = defaultdict(set)
        order = {}
        for s, f in F.items():
            for k in f.blocks.values():
                for c in (k.callee, k.after):
                    if c and c[0] == "f": callers[c[1]].add(s)
            order[s] = sorted(f.blocks, reverse=True)
            for k in f.blocks.values(): k.live = 0
        M = CSCR | FL
        todo = set(F); self.rounds = 0
        while todo:
            self.rounds += 1; nxt = set()
            for s in sorted(todo, reverse=True):
                f = F[s]; bl = f.blocks; ch = True
                while ch:
                    ch = False
                    for a in order[s]:
                        k = bl[a]; o = 0
                        for t in k.succ: o |= bl[t].live
                        if k.kind in ("bl", "blr"): o = (self.need(k.callee) | (o if not self.strict and self.isodd(k) else 0)) & ~LR      # everything else is clobbered
                        elif k.kind == "ret": o = 0 if self.strict else RES
                        elif k.kind == "tail": o = self.need(k.callee) | LR
                        elif k.kind == "bcond" and k.callee: o |= self.need(k.callee) | LR
                        if k.after and k.kind not in ("bl", "blr"): o |= self.need(k.after) | LR
                        n = (k.U | o & ~k.D) & M
                        if n != k.live: k.live = n; ch = True
                n = bl[s].live & M
                if n != self.LI[s]: self.LI[s] = n; nxt |= callers[s]
            todo = nxt

    def oddities(self):
        """odd: functions that need not keep to the calling convention, with the preserved registers they write. These are pieces inside
        another function's range (patches put there by tools/patch_apk.py) and code that writes a preserved register without ever having
        read, and so saved, the caller's value. Around a call to one of them the caller writes back every register it still needs and
        reads all of those again that the callee may have changed; the callee in turn writes back all it changed."""
        F = self.P.funcs; keep = XR(19, 28) | VR(8, 15); self.odd = {}
        for s, f in F.items():
            if f.fde and not f.extra: continue
            w = 0
            for k in f.blocks.values(): w |= k.D
            live = {a: 0 for a in f.blocks}; ch = not f.extra and w & keep
            while ch:
                ch = False
                for a in sorted(f.blocks, reverse=True):
                    k = f.blocks[a]; o = 0
                    for t in k.succ: o |= live[t]
                    n = (k.U | o & ~k.D) & keep
                    if n != live[a]: live[a] = n; ch = True
            if f.extra or w & keep & ~live[s]: self.odd[s] = w & keep
        for s, f in F.items():                                   # a tail call passes it on
            for k in f.blocks.values():
                for c in (k.kind in ("tail", "bcond") and k.callee, k.after):
                    if c and c[0] == "f" and c[1] in self.odd and not (f.fde and not f.extra): self.odd[s] = self.odd.get(s, 0) | self.odd[c[1]]

    def isodd(self, k): return k.kind in ("bl", "blr") and k.callee[0] == "f" and k.callee[1] in self.odd
    def kept(self, k, cons):
        """registers whose local copy stays valid over the call that ends block k"""
        return 0 if cons else CSAVE & ~(self.odd[k.callee[1]] if self.isodd(k) else 0)

    def abicheck(self):
        """Reads of clobbered registers after a call, and arguments in unusual registers. Both must be absent (or
        explained) because functions with unwind data are translated on the assumption that they follow the ABI."""
        P = self.P; keep = self.LI; self.strict = True; self.interproc(); odd = []
        livein = {s: v & ~ARGS & ~LR for s, v in self.LI.items() if P.funcs[s].fde and v & ~ARGS & ~LR}
        self.strict = 2; self.interproc()                            # now only reads by the function itself
        stop = {a for a, n in P.syms.items() if n in ("__cxa_throw", "_ZSt9terminatev", "__cxa_rethrow", "__cxa_bad_cast")}
        for s, f in P.funcs.items():                                 # functions that never return
            if not any(k.kind in ("ret", "tail") or k.after or k.kind == "bcond" and k.callee for k in f.blocks.values()): stop.add(s)
        for s, f in P.funcs.items():
            if not f.fde: continue
            for k in f.blocks.values():
                if k.kind in ("bl", "blr") and k.succ and k.callee not in (("i", "__stack_chk_fail"), ("i", "abort")) and not (k.callee[0] == "f" and k.callee[1] in stop):
                    o = f.blocks[k.succ[0]].live & (CSCR | FL) & ~RES & ~LR
                    if o: odd.append((s, k.b - 4, k.callee, o))
        self.LI = keep; self.strict = False
        return odd, livein

    # ---- per function
    def analyse(self, f):
        bl = f.blocks; order = sorted(bl); cons = f.fde is None or f.extra; past = {}
        preds = defaultdict(list)
        for a in order:
            k = bl[a]; k.dirty = 0; k.live = 0; k.fout = 0
            for t in k.succ: preds[t].append(a)
        # dirty (local newer than Cpu) on block entry
        ch = True
        while ch:
            ch = False
            for a in order:
                d = 0
                for p in preds[a]:
                    q = bl[p]
                    if q.kind not in ("bl", "blr"): d |= q.dirty | q.D
                d &= ALL
                if d | bl[a].dirty != bl[a].dirty: bl[a].dirty |= d; ch = True
        if any(self.isodd(k) for k in bl.values()):             # registers in use after such a call
            lv = {a: 0 for a in order}; ch = True
            while ch:
                ch = False
                for a in order[::-1]:
                    k = bl[a]; o = 0
                    for t in k.succ: o |= lv[t]
                    if self.isodd(k): past[a] = o & ~FL
                    elif k.kind in ("bl", "blr"): o &= CSAVE
                    n = k.U | o & ~k.D
                    if n != lv[a]: lv[a] = n; ch = True
        for a in order:
            k = bl[a]; N = 0
            if k.kind in ("bl", "blr"): N = (ALL if cons else CSAVE | self.need(k.callee) | past.get(a, 0)) & ~LR
            elif k.kind == "ret": N = ALL if cons else CSAVE | RES | (LR if f.ehret else 0)
            elif k.kind == "tail" or k.callee or k.after: N = ALL if cons else CSAVE | LR | self.need(k.callee) | self.need(k.after)
            k.flush = (k.dirty | k.D) & N & ALL
            k.fU = k.U | k.flush & ~k.D
            if f.pads and k.kind in ("bl", "blr") and not k.D & SP: k.fU |= SP
        ch = True; rev = order[::-1]
        while ch:
            ch = False
            for a in rev:
                k = bl[a]; o = 0
                for t in k.succ: o |= bl[t].live
                if k.kind in ("bl", "blr"): o &= self.kept(k, cons)
                n = k.fU | o & ~k.D & ~FL
                fo = 0
                if k.kind not in ("bl", "blr"):
                    for t in k.succ: fo |= bl[t].live & FL
                k.fout = fo
                if fo and not k.D & FL: n |= FL
                if n != k.live: k.live = n; ch = True
        return order, cons

    def emit(self, s, out, protos):
        f = self.P.funcs[s]; bl = f.blocks; order, cons = self.analyse(f)
        if bl[s].live & FL: self.flagin.append(s)
        targets = set(); L = []; used = 0
        for a in order:
            k = bl[a]; used |= k.live | k.D | k.U
            nx = k.succ
            if k.kind in ("b", "bcond") and nx and not (k.kind == "bcond" and k.callee): targets.add(nx[0])
            if k.kind == "jt": targets.update(nx)
        targets |= f.pads
        pos = {a: i for i, a in enumerate(order)}
        def nextis(i, t): return i + 1 < len(order) and order[i + 1] == t
        for i, a in enumerate(order):
            for t in bl[a].succ:
                if bl[a].kind in (None, "bcond", "bl", "blr") and t == bl[a].b and not nextis(i, t): targets.add(t)
        if order[0] != s: targets.add(s)
        def loads(m): return " ".join(self.ld(m))
        def flush(m): return "".join(" " + x for x in self.st(m))
        def call(c, k):
            if c[0] == "f": protos.add(c[1]); return f"f_{c[1]:x}(c)"
            if c[0] == "i": return f"CALLI(c, G({self.imports[c[1]]:#x}))"
            if c[0] == "r": return f"CALLR(c, x{c[1]})" if c[1] != 31 else None
            return f"kkh_call_slow(c, G({c[1]:#x}))"
        anycall = False
        for i, a in enumerate(order):
            k = bl[a]
            if a in targets: L.append(f"L_{a:x}:;")
            ins = k.ins; cond = self.block(ins, k.fout, L)
            kd = k.kind
            if ins and ins[-1][1] is None: continue
            fl = flush(k.flush)
            if kd in ("bl", "blr"):
                anycall = True
                c_ = k.callee
                if c_ == ("r", 30): L.append("  u64a = x30;"); cs = "CALLR(c, u64a)"
                else: cs = call(c_, k)
                rl = bl[k.succ[0]].live & ALL & ~self.kept(k, cons) if k.succ else 0
                post = loads(rl & ~LR) + (f" x30 = G({k.ret:#x});" if rl & LR else "")
                L.append(f" {fl} LX(30) = G({k.ret:#x}); if (UNLIKELY({cs})) goto U; {post}")
                if k.after: L.append(f"  return {call(k.after, k)};")
                elif not nextis(i, k.b): L.append(f"  goto L_{k.b:x};")
            elif kd == "ret":
                if k.t != 30: L.append(f"  /* ret x{k.t} */")
                L.append(f" {fl} " + ("return EHRET(c, esp, elr);" if f.ehret else "return 0;"))
            elif kd == "tail":
                L.append(f" {fl} return {call(k.callee, k)};")
            elif kd == "jt":
                cs = " ".join(f"case {t:#x}: goto L_{t:x};" for t in k.succ)
                L.append(f"  switch (x{k.t} - G(0)) {{ {cs} default: kkh_trap(c, {k.b - 4:#x}, \"jump table\"); }}")
            elif kd == "trap":
                L.append(f"  kkh_trap(c, {k.b - 4:#x}, \"brk\");")
            else:
                if kd == "b": self.jump(L, k, k.t, None, nextis(i, k.t))
                elif kd == "bcond":
                    if k.callee: L.append(f"  if ({cond}) {{{fl} return {call(k.callee, k)}; }}")
                    else: self.jump(L, k, k.t, cond, False)
                if kd != "b":
                    if k.after: L.append(f" {fl} return {call(k.after, k)};")
                    elif not nextis(i, k.b): L.append(f"  goto L_{k.b:x};")
        # ---- prologue
        o = [f"/* {f.name} */" if f.name else "", f"int f_{s:x}(Cpu *c) {{ ENTER({s:#x})"]
        xs = [f"x{n}" for n in range(31) if used >> n & 1] + (["sp"] if used & SP else [])
        if xs: o.append("  u64 " + ", ".join(xs) + ";")
        vs = [f"v{n}" for n in range(32) if used >> 32 + n & 1]
        if vs: o.append("  V " + ", ".join(vs) + ";")
        body = "\n".join(L)
        o += self.temps(body)
        if f.ehret: o.append("  u64 esp = c->sp, elr = LX(30);")
        o.append("  " + loads(bl[s].live & ALL))
        if order[0] != s: o.append(f"  goto L_{s:x};")
        o.append(body)
        if anycall:
            if f.pads:
                o.append("U: if (c->sp == sp) switch (c->pc - G(0)) {")
                for p in sorted(f.pads): o.append(f"  case {p:#x}: c->unwinding = 0; {loads(bl[p].live & ALL)} goto L_{p:x};")
                o.append("  default:; }\n  return 1;")
            else: o.append("U: return 1;")
        o.append("}\n"); out.append("\n".join(o))

    def block(self, ins, fout, L):
        """C for the straight-line part of a block; returns the condition of a closing conditional branch"""
        ctx = None; lastf = max((j for j, (pc, x) in enumerate(ins) if x and x.df & FL), default=-1)
        for j, (pc, x) in enumerate(ins):
            if x is None:
                L.append(f"  kkh_trap(c, {pc:#x}, \"unknown instruction {self.unknown[pc]:08x}\");"); break
            code = x.cond if x.kind == "bcond" else x.code if not x.kind else ""
            if x.use & FL: code = re.sub(r"@(\w\w)@", lambda m: self.cond(m[1], ctx), code)
            if x.kind: return code
            if x.flag:
                if x.flag[0] == "eager": ctx = None
                else:
                    kd, bits, p, q = x.flag; ctx = (kd, bits); t = "f" if kd == "fcmp" else "u"
                    if fout or any(y and y.use & FL for _, y in ins[j + 1:]):
                        L.append(f"  {t}{bits}a = {p};" + ("" if kd == "log" else f" {t}{bits}b = {q};"))
                        if j == lastf and fout:
                            T = f"u{bits}, {bits - 1}, "
                            L.append({"sub": f"  FL_SUB({T}u{bits}a, u{bits}b);", "add": f"  FL_ADD({T}u{bits}a, u{bits}b);",
                                      "log": f"  FL_LOG({T}u{bits}a);", "fcmp": f"  FL_FCMP(f{bits}a, f{bits}b);"}[kd])
            if code != ";": L.append("  " + code)
        return None

    @staticmethod
    def temps(body):
        o = [f"  {dict(u32='u32', u64='u64', f32='float', f64='double')[v[:3]]} {v} = 0;"
             for v in ("u32a", "u32b", "u64a", "u64b", "f32a", "f32b", "f64a", "f64b") if re.search(r"\b" + v + r"\b", body)]
        if re.search(r"\bf[NZCV]\b|FL_|ADC_", body): o.append("  u32 fN = 0, fZ = 0, fC = 0, fV = 0; (void)fN, (void)fZ, (void)fC, (void)fV;")
        if "exa" in body: o.append("  u64 exa = ~0ull, exv = 0; (void)exa, (void)exv;")
        return o

    def jump(self, L, k, t, cond, adj):
        g = f"goto L_{t:x};"
        if t <= k.b - 4: g = "{ BAR; " + g + " }"
        L.append(f"  if ({cond}) {g}" if cond else "" if adj else "  " + g)

    def cond(self, cc, ctx):
        if ctx is None:
            return {"eq": "fZ", "ne": "!fZ", "hs": "fC", "lo": "!fC", "mi": "fN", "pl": "!fN", "vs": "fV", "vc": "!fV", "hi": "(fC && !fZ)",
                    "ls": "(!fC || fZ)", "ge": "(fN == fV)", "lt": "(fN != fV)", "gt": "(!fZ && fN == fV)", "le": "(fZ || fN != fV)"}[cc]
        kd, b = ctx
        if kd == "fcmp":
            a, q = f"f{b}a", f"f{b}b"
            return {"eq": f"({a} == {q})", "ne": f"({a} != {q})", "hs": f"!({a} < {q})", "lo": f"({a} < {q})", "mi": f"({a} < {q})", "pl": f"!({a} < {q})",
                    "vs": f"__builtin_isunordered({a}, {q})", "vc": f"!__builtin_isunordered({a}, {q})", "hi": f"!({a} <= {q})", "ls": f"({a} <= {q})",
                    "ge": f"({a} >= {q})", "lt": f"!({a} >= {q})", "gt": f"({a} > {q})", "le": f"!({a} > {q})"}[cc]
        T, S = f"u{b}", f"s{b}"; a, q = f"u{b}a", f"u{b}b"
        if kd == "sub":
            o = {"eq": "==", "ne": "!=", "hs": ">=", "lo": "<", "hi": ">", "ls": "<="}.get(cc)
            if o: return f"({a} {o} {q})"
            o = {"ge": ">=", "lt": "<", "gt": ">", "le": "<="}.get(cc)
            if o: return f"(({S}){a} {o} ({S}){q})"
            if cc in ("mi", "pl"): return f"(({S})({a} - {q}) {'<' if cc == 'mi' else '>='} 0)"
            return f"({'!' if cc == 'vc' else ''}({T})((({a} ^ {q}) & ({a} ^ ({a} - {q}))) >> {b - 1}))"
        if kd == "add":
            r = f"({T})({a} + {q})"; W = "s64" if b == 32 else "s128"; w = f"(({W})({S}){a} + ({S}){q})"
            return {"eq": f"({r} == 0)", "ne": f"({r} != 0)", "hs": f"({r} < {a})", "lo": f"({r} >= {a})", "mi": f"(({S}){r} < 0)", "pl": f"(({S}){r} >= 0)",
                    "vs": f"({w} != ({S}){r})", "vc": f"({w} == ({S}){r})", "hi": f"({r} < {a} && {r} != 0)", "ls": f"({r} >= {a} || {r} == 0)",
                    "ge": f"({w} >= 0)", "lt": f"({w} < 0)", "gt": f"({w} > 0)", "le": f"({w} <= 0)"}[cc]
        s = f"({S}){a}"
        return {"eq": f"({a} == 0)", "ne": f"({a} != 0)", "hs": "0", "lo": "1", "mi": f"({s} < 0)", "pl": f"({s} >= 0)", "vs": "0", "vc": "1", "hi": "0", "ls": "1",
                "ge": f"({s} >= 0)", "lt": f"({s} < 0)", "gt": f"({s} > 0)", "le": f"({s} <= 0)"}[cc]

    def ld(self, m):
        return [f"x{n} = LX({n});" for n in range(31) if m >> n & 1] + (["sp = c->sp;"] if m & SP else []) + [f"v{n} = LV({n});" for n in range(32) if m >> 32 + n & 1]
    def st(self, m):
        return [f"LX({n}) = x{n};" for n in range(31) if m >> n & 1] + (["c->sp = sp;"] if m & SP else []) + [f"LV({n}) = v{n};" for n in range(32) if m >> 32 + n & 1]

    def run(self, outdir, per=9000):
        os.makedirs(outdir, exist_ok=True); P = self.P
        for n in os.listdir(outdir):
            if re.fullmatch(r"g\d+\.c|table\.c|kkh_layout\.h", n): os.unlink(os.path.join(outdir, n))
        self.flagin = []; files = 0
        out = []; pr = set(); cnt = 0; sizes = []
        def close():
            nonlocal out, pr, cnt, files
            with open(os.path.join(outdir, f"g{files:03d}.c"), "w") as h:
                h.write('#include "kkh_layout.h"\n#include "kkh_gen.h"\n' + "".join(f"int f_{a:x}(Cpu *);\n" for a in sorted(pr)) + "\n" + "\n".join(out))
            files += 1; out = []; pr = set(); cnt = 0
        for s in sorted(P.funcs):
            n = sum((k.b - k.a) >> 2 for k in P.funcs[s].blocks.values()); sizes.append((n, s))
            if cnt and cnt + n > per: close()
            self.emit(s, out, pr); cnt += n
        close()
        fs = sorted(P.funcs)
        with open(os.path.join(outdir, "kkh_layout.h"), "w") as h:
            h.write(f"#define KKH_TEXT_LO {P.lo:#x}\n#define KKH_TEXT_HI {P.hi:#x}\n#define KKH_IMAGE_SIZE {(P.e.memsize + 0x1000 + 0xffff) & ~0xffff:#x}\n"
                    f"#define KKH_NFUNCS {len(fs)}\n#ifdef KKH_TRACE\nvoid kkh_enter(void *c, unsigned a);\n#define ENTER(a) kkh_enter(c, a);\n#else\n#define ENTER(a)\n#endif\n")
        import hashlib
        with open(os.path.join(outdir, "table.c"), "w") as h:
            h.write('#include "kkh_layout.h"\n#include "kkh_gen.h"\n' + "".join(f"int f_{a:x}(Cpu *);\n" for a in fs))
            h.write("static const KkhFn funcs[] = {0,\n" + "".join(f"f_{a:x},\n" for a in fs) + "};\nconst KkhFn *kkh_funcs = funcs;\n")
            h.write("const u32 kkh_func_off[] = {0,\n" + "".join(f"{a:#x},\n" for a in fs) + "};\n")
            miss = [(i, x.name) for i, x in enumerate(P.e.syms) if x.name and not x.shndx and x.info & 15 != 1]
            h.write("void kkh_missing(Cpu *, u32);\n" + "".join(f"static void m{k}(Cpu *c) {{ kkh_missing(c, {k}); }} /* {n} */\n" for k, (i, n) in enumerate(miss)))
            h.write("const KkhHostFn kkh_missing_stubs[] = {" + ", ".join(f"m{k}" for k in range(len(miss))) + ", 0};\n")
            h.write("const u16 kkh_missing_sym[] = {" + ", ".join(str(i) for i, _ in miss) + "};\n")
            h.write(f'const char kkh_so_sha256[] = "{hashlib.sha256(P.e.data).hexdigest()}";\n')
        return files, sorted(sizes, reverse=True)[:5]

if __name__ == "__main__":
    t = time.time(); R = Recomp(sys.argv[1]); t1 = time.time()
    n, big = R.run(sys.argv[2]); P = R.P
    ni = len(P.reach)
    print(f"functions {len(P.funcs)} ({sum(1 for f in P.funcs.values() if f.fde)} with unwind data)  instructions {ni}  files {n}")
    print(f"unknown instructions {len(R.unknown)}  imports {len(R.imports)}  landing pads {sum(len(f.pads) for f in P.funcs.values())}  indirect branches {dict(Counter(P.brstat.values()))}")
    print(f"rejected data pointers {len(P.rejected)}  analysis {t1 - t:.0f}s  total {time.time() - t:.0f}s  largest {[(a, hex(b)) for a, b in big]}")
    if "--report" in sys.argv:
        for pc, w in sorted(R.unknown.items()): print("unknown", hex(pc), f"{w:08x}")
        print("flags live on entry:", [hex(a) for a in R.flagin])
        odd, li = R.abicheck()
        rn = lambda v: [n for n in range(65) if v >> n & 1]
        print("reads of clobbered registers after a call:", len(odd))
        for a, pc, cl, o in odd[:60]: print("  in", hex(a), "at", hex(pc), cl[0], hex(cl[1]) if isinstance(cl[1], int) else cl[1], rn(o))
        print("unusual argument registers:", [(hex(a), rn(v)) for a, v in li.items()])
