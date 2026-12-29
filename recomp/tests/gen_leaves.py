#!/usr/bin/env python3
"""gen_leaves.py <lib.so> <out>: offsets of functions that call nothing"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); sys.dont_write_bytecode = True
from recomp import Recomp
R = Recomp(sys.argv[1]); o = []
for s, f in sorted(R.P.funcs.items()):
    if f.extra or any(k.kind in ("bl", "blr", "tail", "trap") or k.callee or k.after for k in f.blocks.values()): continue
    if all(k.b - k.a == 4 and k.kind == "ret" for k in f.blocks.values()): continue
    o.append(s)
open(sys.argv[2], "w").write("\n".join(f"{a:x}" for a in o)); print(len(o), "leaf functions of", len(R.P.funcs))
