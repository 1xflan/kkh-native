#!/usr/bin/env python3
"""gen_insn.py <lib.so> <outdir>: C for one test per instruction form that occurs in the library, through the
translator's own emitter, plus compare/consumer pairs for every condition. insn_test.c runs them."""
import sys, os
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(HERE)); sys.dont_write_bytecode = True
from cfg import branch, sx
import a64, recomp
from recomp import Recomp, FL, SP, ALL
R = Recomp(sys.argv[1]); P = R.P; out = sys.argv[2]; os.makedirs(out, exist_ok=True)

def regs(w):  # any field that may name a register; only used to choose a free one
    return {w & 31, w >> 5 & 31, w >> 10 & 31, w >> 16 & 31}
def mem(w):
    """(base, offset, index, ext, amount) of a load/store"""
    n = w >> 5 & 31; g = w >> 27 & 7
    if g == 5:
        md = w >> 23 & 3; sz = 4 << (w >> 30) if w >> 26 & 1 else 8 if w >> 30 == 2 else 4
        return n, 0 if md == 1 else sx(w >> 15 & 127, 7) * sz, 31, 0, 0
    if g == 7:
        size = 4 if w >> 26 & 1 and w >> 23 & 1 else w >> 30
        if w >> 24 & 1: return n, (w >> 10 & 0xfff) << size, 31, 0, 0
        if w >> 21 & 1: return n, 0, w >> 16 & 31, w >> 13 & 7, size if w >> 12 & 1 else 0
        return n, 0 if w >> 10 & 3 == 1 else sx(w >> 12 & 0x1ff, 9), 31, 0, 0
    return n, 0, 31, 0, 0

groups = {}; skipped = {"position dependent (adr, literal, call, jump)": 0, "system register": 0, "uses x18": 0}; seen = set()
for a in sorted(P.reach):
    w = P.e.words[a >> 2]
    if w in seen: continue
    seen.add(w); k = branch(w, 0)[0]
    if k and k != "bcond": skipped["position dependent (adr, literal, call, jump)"] += 1; continue
    if w & 0x1f000000 == 0x10000000 or w & 0x3b000000 == 0x18000000: skipped["position dependent (adr, literal, call, jump)"] += 1; continue
    if w >> 20 == 0xd53: skipped["system register"] += 1; continue
    if k == "bcond": w = w & 0xfff8001f | 2 << 5 if w >> 25 & 63 == 0x1b else w & 0xff00001f | 2 << 5   # retarget to pc+8
    i = R.dec(w, 0)
    if (i.use | i.df) >> 18 & 1: skipped["uses x18"] += 1; continue
    l = groups.setdefault(w >> 5 if k else w >> 10, [])
    if w not in l and (len(l) < 2 or len(l) < 4 and (31 in (w & 31, w >> 5 & 31) or w & 31 == w >> 5 & 31)): l.append(w)
tests = [(w,) for l in groups.values() for w in l]; nsingle = len(tests)
# flag producers x consumers, fused by the emitter
prod = [0x6b02003f, 0xeb02003f, 0x2b02003f, 0xab02003f, 0x6a02003f, 0xea02003f, 0x7100043f, 0xf1000c3f, 0x3100043f, 0xb100043f,
        0x6b020021, 0xeb010042, 0xab020021, 0x2b010042, 0x1e222020, 0x1e622020, 0x1e202028, 0x1e602028, 0x3a020021, 0xfa020021, 0x7a421820, 0x1e620420 & ~0xf0000]
for p in prod:
    if R.dec(p, 0) is None: continue
    for cc in range(14):
        tests += [(p, 0x9a9f07e3 | cc << 12), (p, 0x54000040 | cc), (p, 0xfa420020 | cc << 12 | 5), (p, 0x1e620c23 | cc << 12)]
    tests += [(p, 0x1a020023), (p, 0xfa020023)]
files = 8; decl = []; body = [[] for _ in range(files)]; tab = []
for n, ws in enumerate(tests):
    ins = [(4 * j, R.dec(w, 0)) for j, w in enumerate(ws)]
    use = df = 0
    for _, x in ins: use |= x.use & ~df; df |= x.df
    L = []; cond = R.block(ins, bool(df & FL), L)
    if cond is not None: L.append(f"  if (!({cond})) c->sp += 16;")
    r = use | df; b = "\n".join(L)
    o = [f"void t{n}(Cpu *c) {{"] + [f"  u64 x{k} = LX({k});" for k in range(31) if r >> k & 1] + (["  u64 sp = c->sp;"] if r & SP else [])
    o += [f"  V v{k} = LV({k});" for k in range(32) if r >> 32 + k & 1]
    o += R.temps(b + (" fN" if r & FL else ""))
    if r & FL: o.append("  fN = c->nzcv >> 31; fZ = c->nzcv >> 30 & 1; fC = c->nzcv >> 29 & 1; fV = c->nzcv >> 28 & 1;")
    o += [b, "  " + " ".join(R.st(df & ALL))]
    if df & FL: o.append("  c->nzcv = (fN & 1) << 31 | (fZ & 1) << 30 | (fC & 1) << 29 | (fV & 1) << 28;")
    body[n % files].append("\n".join(o) + "\n}")
    used = {k for k in range(31) if r >> k & 1}
    for w in ws: used |= regs(w)
    h = next(k for k in range(28, -1, -1) if k not in used and k != 18)
    m = mem(ws[0]) if ins[0][1].mem else None
    ex = ins[0][1].mem and ws[0] >> 27 & 7 == 1 and not ws[0] >> 26 & 1
    tab.append(f"{{t{n}, {{{ws[0]:#x}u, {ws[1] if len(ws) > 1 else 0:#x}u}}, {h}, " + (f"{m[0]}, {m[1]}, {m[2]}, {m[3]}, {m[4]}, {int(bool(ex))}" if m else "255, 0, 31, 0, 0, 0") + "},")
for k in range(files):
    open(os.path.join(out, f"it{k}.c"), "w").write('#include "kkh_layout.h"\n#include "kkh_gen.h"\n' + "\n".join(body[k]) + "\n")
open(os.path.join(out, "itab.h"), "w").write("".join(f"void t{n}(Cpu *);\n" for n in range(len(tests))) + "static const Test tests[] = {\n" + "\n".join(tab) + "\n};\n")
print(f"distinct words {len(seen)}, forms (word without Rd, Rn) {len(groups)}, tests {nsingle} single + {len(tests) - nsingle} flag pairs, skipped {skipped}")
