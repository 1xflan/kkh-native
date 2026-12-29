"""A64 decoder that yields C for one instruction.

decode(w, pc) -> Ins or None if the encoding is not implemented (the translator then emits a trap).
Register masks: bits 0-30 x, 31 sp, 32-63 v, 64 flags.  '@cond@' in the text is replaced by the emitter with an
expression for that condition, so compares and branches of one block combine without materialising NZCV.
"""
from cfg import sx, branch
SP = 1 << 31; FL = 1 << 64
CC = ["eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le", "al", "al"]

class Ins:
    __slots__ = ("code", "use", "df", "flag", "kind", "target", "cond", "mem")
    def __init__(s): s.code = ""; s.use = 0; s.df = 0; s.flag = None; s.kind = None; s.target = 0; s.cond = None; s.mem = 0

class Ctx:
    """builds one Ins"""
    def __init__(s, w, pc): s.i = Ins(); s.w = w; s.pc = pc
    # integer registers
    def r(s, n, sf):
        if n == 31: return "0ull" if sf else "0u"
        s.i.use |= 1 << n; return f"x{n}" if sf else f"(u32)x{n}"
    def rsp(s, n, sf=1):
        if n < 31: return s.r(n, sf)
        s.i.use |= SP; return "sp" if sf else "(u32)sp"
    def w_(s, n, sf, e):
        if n == 31: return f"(void)({e});"
        s.i.df |= 1 << n; return f"x{n} = {e};" if sf else f"x{n} = (u32)({e});"
    def wsp(s, n, sf, e):
        if n < 31: return s.w_(n, sf, e)
        s.i.df |= SP; return f"sp = {e};" if sf else f"sp = (u32)({e});"
    def v(s, n): s.i.use |= 1 << 32 + n; return f"v{n}"
    def wv(s, n, e): s.i.df |= 1 << 32 + n; return f"v{n} = {e};"
    def c(s, cond): s.i.use |= FL if cond < 14 else 0; return f"@{CC[cond]}@"
    def fl(s, kind, bits, a, b=None): s.i.df |= FL; s.i.flag = (kind, bits, a, b)

def bitmask(n, imms, immr, ds):
    ln = (n << 6 | (~imms & 63)).bit_length() - 1
    if ln < 1: return None
    sz = 1 << ln; lv = sz - 1; S = imms & lv; R = immr & lv
    if S == lv: return None
    e = (1 << S + 1) - 1; e = (e >> R | e << (sz - R)) & ((1 << sz) - 1) if R else e
    r = 0
    for i in range(0, ds, sz): r |= e << i
    return r & ((1 << ds) - 1)

def shifted(e, ty, amt, sf):
    if not amt: return e
    if ty == 3: return f"ror{64 if sf else 32}({e}, {amt})"
    if ty == 2: return f"(u{64 if sf else 32})((s{64 if sf else 32}){e} >> {amt})"
    return f"({e} {'<<' if ty == 0 else '>>'} {amt})"

def extend(e, opt, amt):
    """e is a 64-bit expression; result u64"""
    t = ["(u64)(u8)", "(u64)(u16)", "(u64)(u32)", "", "(u64)(s64)(s8)", "(u64)(s64)(s16)", "(u64)(s64)(s32)", ""][opt]
    return f"({t}{e} << {amt})" if amt else f"({t}{e})" if t else e

def decode(w, pc):
    c = Ctx(w, pc); i = c.i
    k, t = branch(w, pc)
    if k: return control(c, w, pc, k, t)
    g = w >> 25 & 15
    if g in (8, 9): t = dp_imm(c, w, pc)
    elif g in (10, 11): t = system(c, w)
    elif g in (5, 13): t = dp_reg(c, w)
    elif g & 5 == 4: t = ldst(c, w)
    elif g in (7, 15): t = simd(c, w)
    else: t = None
    if t is None: return None
    i.code = t; return i

def control(c, w, pc, k, t):
    i = c.i; i.kind = k; i.target = t
    if k == "bcond":
        if w >> 24 == 0x54:
            i.cond = c.c(w & 15) if w & 15 < 14 else "1"
        elif w & 0x7e000000 == 0x34000000:
            i.cond = f"{c.r(w & 31, w >> 31)} {'!=' if w >> 24 & 1 else '=='} 0"
        else:
            b = (w >> 31) << 5 | w >> 19 & 31
            i.cond = f"{'' if w >> 24 & 1 else '!'}({c.r(w & 31, 1)} >> {b} & 1)"
    elif k in ("br", "blr", "ret"): i.code = c.r(t, 1)
    return i

def system(c, w):
    if w & 0xfffff01f == 0xd503201f: return ";"                               # hints: nop, paciasp, autiasp, yield, bti
    if w & 0xfffff01f == 0xd503301f:                                           # barriers
        op = w >> 5 & 7; crm = w >> 8 & 15
        if op == 2: return "exa = ~0ull;"
        if op in (4, 5): return "FENCE_LD();" if crm & 3 == 1 else "FENCE_ST();" if crm & 3 == 2 else "FENCE();"
        if op == 6: return "FENCE();"
        return None
    if w & 0xfff00000 == 0xd5300000:
        r = w >> 5 & 0x7fff; t = w & 31
        e = {0x5e82: "c->tpidr", 0x5a20: "c->fpcr", 0x5a21: "c->fpsr", 0x5f02: "kkh_cntvct()", 0x5f00: "1000000000ull"}.get(r)
        return c.w_(t, 1, e) if e else None
    return None

def dp_imm(c, w, pc):
    sf = w >> 31; g = w >> 23 & 7; d = w & 31; n = w >> 5 & 31; B = 64 if sf else 32
    if g < 2:
        v = sx((w >> 5 & 0x7ffff) << 2 | w >> 29 & 3, 21)
        a = (pc & ~0xfff) + (v << 12) if sf else pc + v
        if a < 0: return None
        return c.w_(d, 1, f"G({a:#x})")
    if g == 2:
        im = (w >> 10 & 0xfff) << (12 if w >> 22 & 1 else 0); sub = w >> 30 & 1; S = w >> 29 & 1
        a = c.rsp(n, sf); k = f"{im}{'ull' if sf else 'u'}"
        e = f"{a} {'-' if sub else '+'} {k}" if im or S else a
        if S:
            c.fl("sub" if sub else "add", B, a, k); return c.w_(d, sf, e) if d != 31 else ";"
        return c.wsp(d, sf, e)
    if g == 3: return None
    if g == 4:
        op = w >> 29 & 3; N = w >> 22 & 1
        if N and not sf: return None
        m = bitmask(N, w >> 10 & 63, w >> 16 & 63, B)
        if m is None: return None
        k = f"{m:#x}{'ull' if sf else 'u'}"
        if op == 1 and n == 31: return c.wsp(d, sf, k)
        e = f"{c.r(n, sf)} {'&|^&'[op]} {k}"
        if op == 3: c.fl("log", B, e); return c.w_(d, sf, e) if d != 31 else ";"
        return c.wsp(d, sf, e)
    if g == 5:
        op = w >> 29 & 3; hw = (w >> 21 & 3) * 16; im = w >> 5 & 0xffff
        if hw >= B or op == 1: return None
        if op == 3:
            return c.w_(d, sf, f"({c.r(d, sf)} & {((1 << B) - 1) ^ 0xffff << hw:#x}{'ull' if sf else 'u'}) | {im << hw:#x}{'ull' if sf else 'u'}")
        v = im << hw
        if op == 0: v = ~v & ((1 << B) - 1)
        return c.w_(d, sf, f"{v:#x}ull")
    if g == 6:
        op = w >> 29 & 3; r = w >> 16 & 63; s = w >> 10 & 63
        if (w >> 22 & 1) != sf or r >= B or s >= B: return None
        T, ST = f"u{B}", f"s{B}"; a = c.r(n, sf)
        if op == 0:
            if s == B - 1: return c.w_(d, sf, f"({T})(({ST}){a} >> {r})")
            if s >= r:
                L = B - 1 - s; return c.w_(d, sf, f"({T})(({ST})({a} << {L}) >> {L + r})")
            L = B - 1 - s; return c.w_(d, sf, f"({T})(({ST})({a} << {L}) >> {L}) << {B - r}")
        if op == 2:
            if s == B - 1: return c.w_(d, sf, f"{a} >> {r}")
            if s >= r:
                return c.w_(d, sf, f"{a} >> {r} & {(1 << s - r + 1) - 1:#x}{'ull' if sf else 'u'}")
            return c.w_(d, sf, f"({a} & {(1 << s + 1) - 1:#x}{'ull' if sf else 'u'}) << {B - r}")
        if op == 1:
            u = "ull" if sf else "u"; o = c.r(d, sf)
            if s >= r:
                m = (1 << s - r + 1) - 1; return c.w_(d, sf, f"({o} & {((1 << B) - 1) ^ m:#x}{u}) | ({a} >> {r} & {m:#x}{u})")
            m = (1 << s + 1) - 1; sh = B - r
            return c.w_(d, sf, f"({o} & {((1 << B) - 1) ^ (m << sh):#x}{u}) | ({a} & {m:#x}{u}) << {sh}")
        return None
    if g == 7:
        s = w >> 10 & 63; m = w >> 16 & 31
        if w >> 29 & 3 or (w >> 22 & 1) != sf or w >> 21 & 1 or s >= B: return None
        if m == n: return c.w_(d, sf, f"ror{B}({c.r(n, sf)}, {s})")
        if s == 0: return c.w_(d, sf, c.r(m, sf))
        return c.w_(d, sf, f"{c.r(m, sf)} >> {s} | {c.r(n, sf)} << {B - s}")
    return None

def dp_reg(c, w):
    sf = w >> 31; B = 64 if sf else 32; d = w & 31; n = w >> 5 & 31; m = w >> 16 & 31; T = f"u{B}"; top = w >> 24 & 31
    if top == 0x0a:
        op = w >> 29 & 3; N = w >> 21 & 1; amt = w >> 10 & 63
        if amt >= B: return None
        b = shifted(c.r(m, sf), w >> 22 & 3, amt, sf)
        if N: b = f"~({b})"
        if op == 1 and n == 31: return c.w_(d, sf, b)
        e = f"{c.r(n, sf)} {'&|^&'[op]} {b}"
        if op == 3: c.fl("log", B, e); return c.w_(d, sf, e) if d != 31 else ";"
        return c.w_(d, sf, e)
    if top == 0x0b:
        sub = w >> 30 & 1; S = w >> 29 & 1; o = "-" if sub else "+"
        if w >> 21 & 1:
            amt = w >> 10 & 7
            if amt > 4 or w >> 22 & 3: return None
            b = extend(c.r(m, 1), w >> 13 & 7, amt); a = c.rsp(n, sf)
            if not sf: b = f"(u32){b}"
        else:
            amt = w >> 10 & 63; ty = w >> 22 & 3
            if amt >= B or ty == 3: return None
            a = c.r(n, sf); b = shifted(c.r(m, sf), ty, amt, sf)
        e = f"{a} {o} {b}"
        if S:
            c.fl("sub" if sub else "add", B, a, b); return c.w_(d, sf, e) if d != 31 else ";"
        return c.wsp(d, sf, e) if w >> 21 & 1 else c.w_(d, sf, e)
    if top == 0x1a:
        g = w >> 21 & 7; op = w >> 30 & 1; S = w >> 29 & 1
        if g == 0:                                                           # adc/sbc
            if w >> 10 & 63: return None
            b = c.r(m, sf); b = f"({T})~{b}" if op else b; a = c.r(n, sf); ci = c.c(2)
            if S:
                i = c.i; i.df |= FL; i.flag = ("eager",)
                x = c.w_(d, sf, "r_") if d != 31 else ""
                return f"{{ {T} r_; ADC_({T}, {B - 1}, r_, {a}, {b}, {ci}); {x} }}"
            return c.w_(d, sf, f"{a} + {b} + ({ci})")
        if g == 2:                                                           # ccmp
            if not S or w >> 10 & 1 or w >> 4 & 1: return None
            b = f"{m}{'ull' if sf else 'u'}" if w >> 11 & 1 else c.r(m, sf); a = c.r(n, sf); cc = w >> 12 & 15
            c.i.df |= FL; c.i.flag = ("eager",)
            return f"if ({c.c(cc) if cc < 14 else 1}) FL_{'SUB' if op else 'ADD'}({T}, {B - 1}, {a}, {b}); else FL_IMM({w & 15});"
        if g == 4:
            if S or w >> 11 & 1: return None
            cc = w >> 12 & 15; o2 = w >> 10 & 1; a = c.r(n, sf); b = c.r(m, sf); q = c.c(cc) if cc < 14 else "1"
            if op: b = f"({T})~{b}" if not o2 else f"({T})(0 - {b})"
            elif o2: b = f"({T})({b} + 1)"
            return c.w_(d, sf, f"{q} ? {a} : {b}")
        if g == 6:
            o = w >> 10 & 63; a = c.r(n, sf)
            if S: return None
            if op:
                if m: return None
                e = {0: f"rbit{B}({a})", 1: f"rev16_64({a})", 4: f"clz{B}({a})", 5: f"cls{B}({a})"}.get(o)
                if o == 1 and not sf: e = f"(u32)rev16_64({a})"
                if o == 2: e = f"rev32_64({a})" if sf else f"__builtin_bswap32({a})"
                if o == 3 and sf: e = f"__builtin_bswap64({a})"
                return c.w_(d, sf, e) if e else None
            b = c.r(m, sf); s = f"({b} & {B - 1})"
            e = {2: f"udiv{B}({a}, {b})", 3: f"sdiv{B}({a}, {b})", 8: f"{a} << {s}", 9: f"{a} >> {s}",
                 10: f"({T})((s{B}){a} >> {s})", 11: f"ror{B}({a}, (u32){b})"}.get(o)
            return c.w_(d, sf, e) if e else None
        return None
    if top == 0x1b:
        if w >> 29 & 3: return None
        g = w >> 21 & 7; o0 = w >> 15 & 1; ra = w >> 10 & 31; o = "-" if o0 else "+"
        if g == 0:
            p = f"{c.r(n, sf)} * {c.r(m, sf)}"
            return c.w_(d, sf, p if ra == 31 and not o0 else f"{c.r(ra, sf)} {o} {p}")
        if not sf: return None
        if g in (1, 5):
            t = "(u64)(s64)(s32)" if g == 1 else "(u64)(u32)"
            p = f"{t}{c.r(n, 1)} * {t}{c.r(m, 1)}"
            return c.w_(d, 1, p if ra == 31 and not o0 else f"{c.r(ra, 1)} {o} {p}")
        if g == 2: return c.w_(d, 1, f"(u64)((s128)(s64){c.r(n, 1)} * (s64){c.r(m, 1)} >> 64)")
        if g == 6: return c.w_(d, 1, f"(u64)((u128){c.r(n, 1)} * {c.r(m, 1)} >> 64)")
    return None

# ---- loads and stores
def ldst(c, w):
    g = w >> 27 & 7; V = w >> 26 & 1; t = w & 31; n = w >> 5 & 31; c.i.mem = 1
    if g == 1 and not V:                                                      # 001000: exclusive / ordered
        if w >> 24 & 63 != 8: return None
        sz = w >> 30; B = 8 << sz; o2, L, o1, o0 = w >> 23 & 1, w >> 22 & 1, w >> 21 & 1, w >> 15 & 1; rs = w >> 16 & 31
        sf = sz == 3; a = c.rsp(n)
        if o1: return None
        if o2:
            if not o0: return None                                            # LORegions
            return c.w_(t, 1, f"LDA{B}({a})") if L else f"STL{B}({a}, {c.r(t, sf)});"
        if L: return f"{{ exa = {a}; exv = LDA{B}(exa); {c.w_(t, 1, 'exv')} }}"
        v = c.r(t, sf)
        return f"{{ u64 a_ = {a}; u32 s_ = a_ != exa || !CAS{B}(a_, exv, {v}); exa = ~0ull; {c.w_(rs, 1, 's_')} }}"
    if g == 1: return simd_ldst(c, w)
    if g == 3 and not w >> 24 & 1:                                            # literal
        a = c.pc + 4 * sx(w >> 5 & 0x7ffff, 19); op = w >> 30
        if V: return None if op == 3 else c.wv(t, [f"WS(LD32(G({a:#x})))", f"WD(LD64(G({a:#x})))", f"LDV(G({a:#x}))"][op])
        if op == 3: return ";"
        return c.w_(t, 1, [f"LD32(G({a:#x}))", f"LD64(G({a:#x}))", f"(u64)(s64)(s32)LD32(G({a:#x}))"][op])
    if g == 5:                                                                # pairs
        op = w >> 30; md = w >> 23 & 3; L = w >> 22 & 1; t2 = w >> 10 & 31; im = sx(w >> 15 & 127, 7)
        sz = 4 << op if V else 8 if op == 2 else 4
        if op == 3 or (not V and op == 1 and not L): return None
        im *= sz; b = c.rsp(n); o = []
        a = b if md == 1 or not im else f"{b} + {im}ull" if im > 0 else f"{b} - {-im}ull"
        o.append(f"u64 a_ = {a};")
        if V:
            ld = {4: "WS(LD32(%s))", 8: "WD(LD64(%s))", 16: "LDV(%s)"}[sz]; st = {4: "ST32(%s, RS(%s));", 8: "ST64(%s, RD(%s));", 16: "STV(%s, %s);"}[sz]
            for r, ad in ((t, "a_"), (t2, f"a_ + {sz}")): o.append(c.wv(r, ld % ad) if L else st % (ad, c.v(r)))
        else:
            for r, ad in ((t, "a_"), (t2, f"a_ + {sz}")):
                if L: o.append(c.w_(r, 1, f"(u64)(s64)(s32)LD32({ad})" if op == 1 else f"LD{sz * 8}({ad})"))
                else: o.append(f"ST{sz * 8}({ad}, {c.r(r, sz == 8)});")
        if md == 1: o.append(c.wsp(n, 1, f"a_ + {im}ull" if im >= 0 else f"a_ - {-im}ull"))
        if md == 3: o.append(c.wsp(n, 1, "a_"))
        return "{ " + " ".join(o) + " }"
    if g == 7:
        size = w >> 30; opc = w >> 22 & 3; pre = post = None
        if V:
            if opc & 2:
                if size: return None
                scale = 4
            else: scale = size
        else: scale = size
        if w >> 24 & 1:
            im = (w >> 10 & 0xfff) << scale; b = c.rsp(n); a = f"{b} + {im}ull" if im else b
        elif w >> 21 & 1:
            if w >> 10 & 3 != 2 or not w >> 14 & 1: return None
            a = f"{c.rsp(n)} + {extend(c.r(w >> 16 & 31, 1), w >> 13 & 7, scale if w >> 12 & 1 else 0)}"
        else:
            im = sx(w >> 12 & 0x1ff, 9); md = w >> 10 & 3; b = c.rsp(n)
            if md == 2: return None
            a = f"{b} + {im}ull" if im > 0 else f"{b} - {-im}ull" if im else b
            if md == 1: post = f"a_ + {im}ull" if im >= 0 else f"a_ - {-im}ull"; a = b
            if md == 3: pre = "a_"
        A = "a_" if pre or post else a
        if V:
            L = opc & 1; r = ("LDV(%s)" if scale == 4 else "W" + "BHSD"[scale] + f"(LD{8 << scale}(%s))") % A
            s = c.wv(t, r) if L else (f"STV({A}, {c.v(t)});" if scale == 4 else f"ST{8 << scale}({A}, R{'BHSD'[scale]}({c.v(t)}));")
        else:
            B = 8 << size
            if opc == 0: s = f"ST{B}({A}, {c.r(t, size == 3)});"
            elif opc == 1: s = c.w_(t, 1, f"LD{B}({A})")
            elif size == 3: return ";" if opc == 2 and not (pre or post) else None      # prfm
            elif size == 2 and opc == 3: return None
            elif opc == 2: s = c.w_(t, 1, f"(u64)(s64)(s{B})LD{B}({A})")
            else: s = c.w_(t, 1, f"(u32)(s32)(s{B})LD{B}({A})")
        if pre or post: return f"{{ u64 a_ = {a}; {s} {c.wsp(n, 1, pre or post)} }}"
        return s
    return None

def simd_ldst(c, w):
    if w >> 31: return None
    q = w >> 30 & 1; L = w >> 22 & 1; post = w >> 23 & 1; m = w >> 16 & 31; op = w >> 12 & 15; sz = w >> 10 & 3; n = w >> 5 & 31; t = w & 31
    o = [f"u64 a_ = {c.rsp(n)};"]; nb = 16 if q else 8
    if not post and m: return None
    if w >> 24 & 63 == 0x0c:
        if w >> 21 & 1: return None
        sel = {7: (1, 1), 10: (2, 1), 6: (3, 1), 2: (4, 1), 8: (1, 2), 4: (1, 3), 0: (1, 4)}.get(op)
        if not sel: return None
        rpt, se = sel; tot = rpt * se * nb
        if se == 1:
            for k in range(rpt):
                r = (t + k) % 32; ad = f"a_ + {k * nb}"
                o.append(c.wv(r, f"LDV({ad})" if q else f"WD(LD64({ad}))") if L else (f"STV({ad}, {c.v(r)});" if q else f"ST64({ad}, RD({c.v(r)}));"))
        else:
            if sz == 3 and not q: return None
            B = 8 << sz; es = 1 << sz; N = nb // es; T = ["v16u8", "v8u16", "v4u32", "v2u64"][sz]
            if L:
                o.append(f"{T} t_[{se}] = {{{{0}}}}; EACH({N}) for (int j = 0; j < {se}; j++) t_[j][i] = LD{B}(a_ + (u64)(i * {se} + j) * {es});")
                for k in range(se): o.append(c.wv((t + k) % 32, f"(V)t_[{k}]"))
            else:
                o.append(f"{T} t_[{se}] = {{{', '.join('(' + T + ')' + c.v((t + k) % 32) for k in range(se))}}}; EACH({N}) for (int j = 0; j < {se}; j++) ST{B}(a_ + (u64)(i * {se} + j) * {es}, t_[j][i]);")
    elif w >> 24 & 63 == 0x0d:
        R = w >> 21 & 1; o3 = op >> 1; S = op & 1; se = ((o3 & 1) << 1 | R) + 1; sc = o3 >> 1
        if sc == 3:
            if not L or S: return None
            es = 1 << sz
            for k in range(se):
                e = f"DUP{8 << sz}(LD{8 << sz}(a_ + {k * es}))"; o.append(c.wv((t + k) % 32, e if q else f"LOW({e})"))
        else:
            if sc == 0: ix = q << 3 | S << 2 | sz
            elif sc == 1:
                if sz & 1: return None
                ix = q << 2 | S << 1 | sz >> 1
            else:
                if sz > 1 or (sz == 1 and S): return None
                if sz == 1: sc = 3; ix = q
                else: ix = q << 1 | S
            es = 1 << sc; B = 8 << sc; T = ["v16u8", "v8u16", "v4u32", "v2u64"][sc]
            for k in range(se):
                r = (t + k) % 32
                o.append(c.wv(r, f"INS{B}({c.v(r)}, {ix}, LD{B}(a_ + {k * es}))") if L else f"ST{B}(a_ + {k * es}, (({T}){c.v(r)})[{ix}]);")
        tot = se * es
    else: return None
    if post: o.append(c.wsp(n, 1, f"a_ + {tot}" if m == 31 else f"a_ + {c.r(m, 1)}"))
    return "{ " + " ".join(o) + " }"

# ---- floating point and SIMD
def fpimm(b):
    s = b >> 7; e = b >> 4 & 7; f = b & 15
    return (-1.0 if s else 1.0) * (1 + f / 16) * 2.0 ** ((e ^ 4) - 3)

def f32bits(x): import struct; return struct.unpack("<I", struct.pack("<f", x))[0]
def f64bits(x): import struct; return struct.unpack("<Q", struct.pack("<d", x))[0]
U = ["v16u8", "v8u16", "v4u32", "v2u64"]; S_ = ["v16s8", "v8s16", "v4s32", "v2s64"]

def scalar_fp(c, w):
    d = w & 31; n = w >> 5 & 31; m = w >> 16 & 31; ty = w >> 22 & 3; sf = w >> 31
    if ty > 1 and not (w & 0xfffe0000 == 0x9eae0000): return None
    D = ty == 1; RF = "RDF" if D else "RF"; WF = "WDF" if D else "WF"; P = "D" if D else "F"; B = 64 if D else 32
    if w >> 24 & 31 == 0x1f: return None                                       # fused multiply-add: does not occur
    if w >> 29 & 3: return None
    if not w >> 21 & 1:                                                         # fixed point
        rm = w >> 19 & 3; op = w >> 16 & 7; fb = 64 - (w >> 10 & 63)
        if fb > (64 if sf else 32): return None
        if rm == 0 and op in (2, 3):
            a = c.r(n, sf); t = f"({'s' if op == 2 else 'u'}{64 if sf else 32}){a}"
            return c.wv(d, f"{WF}(({'double' if D else 'float'})({t}) * {'0x1p-%d' % fb}{'' if D else 'f'})")
        if rm == 3 and op in (0, 1):
            if not D: return c.w_(d, 1, f"D2{'SU'[op]}{64 if sf else 32}((double)RF({c.v(n)}) * 0x1p{fb})")
            return c.w_(d, 1, f"D2{'SU'[op]}{64 if sf else 32}(RDF({c.v(n)}) * 0x1p{fb})")
        return None
    if w >> 10 & 63 == 0:                                                       # integer conversions
        rm = w >> 19 & 3; op = w >> 16 & 7
        if ty == 2:
            return c.w_(d, 1, f"{c.v(n)}[1]") if op == 6 else c.wv(d, f"(V){{{c.v(n)}[0], {c.r(n, 1)}}}") if False else \
                   c.wv(d, f"(V){{{c.v(d)}[0], {c.r(n, 1)}}}")
        if op in (6, 7):
            if rm or sf != D: return None
            if op == 6: return c.w_(d, 1, f"{'RD' if D else 'RS'}({c.v(n)})")
            return c.wv(d, f"{'WD' if D else 'WS'}({c.r(n, sf)})")
        if op in (2, 3):
            if rm: return None
            return c.wv(d, f"{WF}(({'double' if D else 'float'})({'s' if op == 2 else 'u'}{64 if sf else 32}){c.r(n, sf)})")
        if op in (0, 1, 4, 5):
            if op > 3 and rm: return None
            r = "ROUNDA" if op > 3 else ["NEAREST", "CEIL", "FLOOR", "TRUNC"][rm]
            a = f"{RF}({c.v(n)})"
            if r != "TRUNC": a = f"{P}{r}({a})"
            return c.w_(d, 1, f"D2{'SU'[op & 1]}{64 if sf else 32}({a})")
        return None
    if sf: return None
    if w >> 10 & 31 == 16:
        op = w >> 15 & 63; a = f"{RF}({c.v(n)})"
        if op == 0: return c.wv(d, f"{'WD(RD' if D else 'WS(RS'}({c.v(n)}))")
        e = {1: "ABS", 2: "NEG", 3: "SQRT", 8: "NEAREST", 9: "CEIL", 10: "FLOOR", 11: "TRUNC", 12: "ROUNDA", 14: "NEAREST", 15: "NEAREST"}.get(op)
        if e: return c.wv(d, f"{WF}({P}{e}({a}))")
        if op == 5 and not D: return c.wv(d, f"WDF(CVT_SD({a}))")
        if op == 4 and D: return c.wv(d, f"WF(CVT_DS({a}))")
        return None
    if w >> 10 & 15 == 8:
        if w >> 14 & 3 or w & 7: return None
        z = w >> 3 & 1
        if z and m: return None
        a = f"{RF}({c.v(n)})"; c.fl("fcmp", B, a, ("0.0" if D else "0.0f") if z else f"{RF}({c.v(m)})"); return ";"
    if w >> 10 & 7 == 4:
        if n: return None
        x = fpimm(w >> 13 & 255); return c.wv(d, f"WD({f64bits(x):#x}ull)" if D else f"WS({f32bits(x):#x}u)")
    o = w >> 10 & 3
    if o == 1:
        cc = w >> 12 & 15; a = f"{RF}({c.v(n)})"; b = f"{RF}({c.v(m)})"; q = c.c(cc) if cc < 14 else "1"
        c.i.df |= FL; c.i.flag = ("eager",)
        return f"if ({q}) FL_FCMP({a}, {b}); else FL_IMM({w & 15});"
    if o == 3:
        cc = w >> 12 & 15; q = c.c(cc) if cc < 14 else "1"; r = "RD" if D else "RS"
        return c.wv(d, f"{'WD' if D else 'WS'}({q} ? {r}({c.v(n)}) : {r}({c.v(m)}))")
    if o == 2:
        op = w >> 12 & 15; r = "RD" if D else "RS"; W = "WD" if D else "WS"; s = "d" if D else "s"
        if op in (0, 1, 2, 3, 8):
            e = f"{['fmul', 'fdiv', 'fadd', 'fsub'][op & 3]}{s}({r}({c.v(n)}), {r}({c.v(m)}))"
            if op == 8: e += f" ^ {'1ull << 63' if D else '0x80000000u'}"
            return c.wv(d, f"{W}({e})")
        if op in (4, 5, 6, 7): return c.wv(d, f"{WF}({P}{['MAX', 'MIN', 'MAXNM', 'MINNM'][op - 4]}({RF}({c.v(n)}), {RF}({c.v(m)})))")
    return None

def simd(c, w):
    t = w >> 24 & 0x5f
    if t in (0x1e, 0x1f): return scalar_fp(c, w)
    if w >> 24 == 0xce: return crypto3(c, w)
    if w >> 31: return None
    q = w >> 30 & 1; u = w >> 29 & 1; top = w >> 24 & 31
    d = w & 31; n = w >> 5 & 31; m = w >> 16 & 31; sz = w >> 22 & 3
    if top & 0x1e == 0x1e:                                                       # scalar SIMD
        if not q: return None
        return simd_scalar(c, w, u, top & 1, sz, d, n, m)
    F = (lambda e: c.wv(d, e)) if q else (lambda e: c.wv(d, f"LOW({e})"))
    if top == 0x0e:
        if w >> 21 & 1:
            if w >> 10 & 1: return three_same(c, w, q, u, sz, d, n, m, F)
            if not w >> 11 & 1: return three_diff(c, w, q, u, sz, d, n, m)
            z = w >> 17 & 31; op = w >> 12 & 31
            if z == 16: return misc(c, w, q, u, sz, op, d, n, F)
            if z == 24: return across(c, q, u, sz, op, d, n)
            if z == 20 and w >> 24 == 0x4e and sz == 0:
                a = c.v(n)
                if op == 4: return c.wv(d, f"kkh_aese({c.v(d)}, {a})")
                if op == 5: return c.wv(d, f"kkh_aesd({c.v(d)}, {a})")
                if op == 6: return c.wv(d, f"kkh_aesmc({a})")
                if op == 7: return c.wv(d, f"kkh_aesimc({a})")
            return None
        if w >> 15 & 1: return None
        if w >> 10 & 1:                                                          # copy
            if sz: return None
            i5 = m; i4 = w >> 11 & 15
            if i5 & 15 == 0: return None
            s = (i5 & -i5).bit_length() - 1; ix = i5 >> s + 1; B = 8 << s
            if u:
                return c.wv(d, f"INS{B}({c.v(d)}, {ix}, (({U[s]}){c.v(n)})[{i4 >> s}])") if q else None
            if i4 == 0: return None if s == 3 and not q else F(f"DUP{B}((({U[s]}){c.v(n)})[{ix}])")
            if i4 == 1: return None if s == 3 and not q else F(f"DUP{B}((u{B}){c.r(n, s == 3)})")
            if i4 == 3: return c.wv(d, f"INS{B}({c.v(d)}, {ix}, (u{B}){c.r(n, s == 3)})") if q else None
            if i4 == 7: return None if (s == 3) != q else c.w_(d, 1, f"(({U[s]}){c.v(n)})[{ix}]")
            if i4 == 5: return None if s == 3 or (s == 2 and not q) else c.w_(d, 1, f"(u{64 if q else 32})(s{64 if q else 32})(({S_[s]}){c.v(n)})[{ix}]")
            return None
        if u:
            if sz or w >> 10 & 1: return None
            k = w >> 11 & 15
            if q: return c.wv(d, f"EXT({c.v(n)}, {c.v(m)}, {k})")
            return None if k > 7 else c.wv(d, f"EXT8({c.v(n)}, {c.v(m)}, {k})")
        if w >> 10 & 3 == 2:                                                     # permute
            op = w >> 12 & 7; nm = {1: "UZP1", 2: "TRN1", 3: "ZIP1", 5: "UZP2", 6: "TRN2", 7: "ZIP2"}.get(op)
            if not nm or (sz == 3 and not q): return None
            B = 8 << sz; a, b = c.v(n), c.v(m)
            if q: return c.wv(d, f"{nm}_{B}({a}, {b})")
            if nm[:3] == "UZP": return c.wv(d, f"LOW({nm}_{B}((V){{{a}[0], {b}[0]}}, (V){{0, 0}}))")
            if nm == "ZIP2": return c.wv(d, f"UP(ZIP1_{B}({a}, {b}))")
            return c.wv(d, f"LOW({nm}_{B}({a}, {b}))")
        if w >> 10 & 3 == 0:
            if sz: return None
            ln = (w >> 13 & 3) + 1; tbx = w >> 12 & 1
            tb = ", ".join(c.v((n + k) % 32) for k in range(ln))
            return F(f"TBL((const V[]){{{tb}}}, {ln}, {c.v(m)}, {c.v(d) if tbx else 'WD(0)'}, {tbx})")
        return None
    if w >> 10 & 1:
        if w >> 23 & 1: return None
        return modimm(c, w, q, u, d) if w >> 19 & 15 == 0 else shift_imm(c, w, q, u, d, n, F)
    return by_elem(c, w, q, u, sz, d, n, F)

def modimm(c, w, q, op, d):
    cm = w >> 12 & 15; o2 = w >> 11 & 1; b = (w >> 16 & 7) << 5 | w >> 5 & 31
    def rep(v, n): return sum(v << k for k in range(0, 64, n))
    if o2: return None
    if cm < 8: x = rep(b << 8 * (cm >> 1 & 3), 32)
    elif cm < 12: x = rep(b << 8 * (cm >> 1 & 1), 16)
    elif cm < 14: x = rep(b << 8 | 0xff if cm == 12 else b << 16 | 0xffff, 32)
    elif cm == 14: x = sum(0xff << 8 * k for k in range(8) if b >> k & 1) if op else rep(b, 8)
    else:
        if op and not q: return None
        x = f64bits(fpimm(b)) if op else rep(f32bits(fpimm(b)), 32)
    M = (1 << 64) - 1; hi = lambda v: v if q else 0
    if cm < 12 and cm & 1:
        if op: k = ~x & M; return c.wv(d, f"{c.v(d)} & (V){{{k:#x}ull, {hi(k):#x}ull}}")
        return c.wv(d, f"(V){{{c.v(d)}[0], {c.v(d) + '[1]' if q else 0}}} | (V){{{x:#x}ull, {hi(x):#x}ull}}")
    if op and cm < 14: x = ~x & M
    return c.wv(d, f"(V){{{x:#x}ull, {hi(x):#x}ull}}")

def shift_imm(c, w, q, u, d, n, F, scalar=False):
    imm = w >> 16 & 127; op = w >> 11 & 31; s = (imm >> 3).bit_length() - 1; B = 8 << s; a = c.v(n)
    if s == 3 and not q and op not in (16, 20): return None
    r = 2 * B - imm; l = imm - B; T = (U if u else S_)[s]
    shr = f"(V)(({T}){a} >> {r})" if r < B else ("WD(0) ^ WD(0)" if u else f"(V)(({T}){a} >> {B - 1})")
    if r == B and u: shr = "(V){0, 0}"
    if op == 0: return F(shr)
    if op == 2: return F(f"(V)(({U[s]}){c.v(d)} + ({U[s]})({shr}))")
    if op == 10 and not u: return F(f"(V)(({U[s]}){a} << {l})")
    if op == 10: return F(f"(V)((({U[s]}){a} << {l}) | (({U[s]}){c.v(d)} & (u{B}){(1 << l) - 1:#x}ull))")
    if op == 8 and u:
        if r == B: return F(c.v(d))
        m = ((1 << B) - 1) >> r; return F(f"(V)((({U[s]}){a} >> {r}) | (({U[s]}){c.v(d)} & (u{B}){m ^ (1 << B) - 1:#x}ull))")
    if scalar: return None
    if op == 16 and not u and s < 3:
        x = f"XTN{B}({a}, {r})"; return c.wv(d, f"HI2({c.v(d)}, {x})" if q else x)
    if op == 20 and s < 3:
        x = f"{'U' if u else 'S'}XTL{B}({f'UP({a})' if q else a})"; W = U[s + 1]
        return c.wv(d, f"(V)(({W}){x} << {l})" if l else x)
    if op in (28, 31) and s >= 2:
        fb = r; X = "SD"[s - 2]; f = "f" if s == 2 else ""
        if op == 28: return F(f"(V)(({'v4f' if s == 2 else 'v2d'})V{'U' if u else 'S'}CVTF_{X}({a}) * 0x1p-{fb}{f})")
    return None

def three_same(c, w, q, u, sz, d, n, m, F):
    op = w >> 11 & 31; B = 8 << sz; a, b = c.v(n), c.v(m); T, ST = U[sz], S_[sz]
    if op == 3:
        k = u << 2 | sz
        if k < 4: return F([f"{a} & {b}", f"{a} & ~{b}", f"{a} | {b}" if n != m else a, f"{a} | ~{b}"][k])
        o = c.v(d) if k > 4 else ""
        return F([f"{a} ^ {b}", f"({a} & {o}) | ({b} & ~{o})", f"({a} & {b}) | ({o} & ~{b})", f"({a} & ~{b}) | ({o} & {b})"][k - 4])
    if op < 24:
        if sz == 3 and not q: return None
        e = {(6, 0): f"(V)(({ST}){a} > ({ST}){b})", (6, 1): f"(V)(({T}){a} > ({T}){b})", (7, 0): f"(V)(({ST}){a} >= ({ST}){b})",
             (7, 1): f"(V)(({T}){a} >= ({T}){b})", (8, 0): f"SSHL{B}({a}, {b})", (8, 1): f"USHL{B}({a}, {b})",
             (16, 0): f"(V)(({T}){a} + ({T}){b})", (16, 1): f"(V)(({T}){a} - ({T}){b})",
             (17, 0): f"(V)((({T}){a} & ({T}){b}) != 0)", (17, 1): f"(V)(({T}){a} == ({T}){b})"}.get((op, u))
        if e: return F(e)
        if op in (12, 13) and sz < 3: return F(f"{'U' if u else 'S'}{'MAX' if op == 12 else 'MIN'}{B}({a}, {b})")
        if op == 23 and not u:
            return F(f"ADDP{B}({a}, {b})") if q else c.wv(d, f"LOW(ADDP{B}((V){{{a}[0], {b}[0]}}, (V){{0, 0}}))")
        if op == 18 and sz < 3: return F(f"(V)(({T}){c.v(d)} {'-' if u else '+'} ({T}){a} * ({T}){b})")
        if op == 19 and not u and sz < 3: return F(f"(V)(({T}){a} * ({T}){b})")
        return None
    D = sz & 1; h = sz >> 1; X = "D" if D else "S"; FT = "v2d" if D else "v4f"
    if D and not q: return None
    e = {(26, 0, 0): f"VFADD_{X}({a}, {b})", (26, 0, 1): f"VFSUB_{X}({a}, {b})", (27, 1, 0): f"VFMUL_{X}({a}, {b})", (31, 1, 0): f"VFDIV_{X}({a}, {b})",
         (30, 0, 0): f"VFMAX_{X}({a}, {b})", (30, 0, 1): f"VFMIN_{X}({a}, {b})", (24, 0, 0): f"VFMAXNM_{X}({a}, {b})", (24, 0, 1): f"VFMINNM_{X}({a}, {b})",
         (28, 0, 0): f"(V)(({FT}){a} == ({FT}){b})", (28, 1, 0): f"(V)(({FT}){a} >= ({FT}){b})", (28, 1, 1): f"(V)(({FT}){a} > ({FT}){b})",
         (26, 1, 1): f"VFSUB_{X}({a}, {b}) & (V){{{'0x7fffffffffffffffull, 0x7fffffffffffffffull' if D else '0x7fffffff7fffffffull, 0x7fffffff7fffffffull'}}}"}.get((op, u, h))
    return F(e) if e else None

def three_diff(c, w, q, u, sz, d, n, m):
    op = w >> 12 & 15; B = 8 << sz; a, b = c.v(n), c.v(m); s = "U" if u else "S"
    if op == 14 and not u:
        if sz == 3: return c.wv(d, f"PMULL64({a}[{q}], {b}[{q}])")
        if sz == 0: return c.wv(d, f"kkh_pmull8({f'UP({a})' if q else a}, {f'UP({b})' if q else b})")
        return None
    if sz == 3: return None
    W = U[sz + 1]; x, y = (f"UP({a})", f"UP({b})") if q else (a, b)
    if op in (0, 2): return c.wv(d, f"(V)(({W}){s}XTL{B}({x}) {'+' if op == 0 else '-'} ({W}){s}XTL{B}({y}))")
    if op in (1, 3): return c.wv(d, f"(V)(({W}){a} {'+' if op == 1 else '-'} ({W}){s}XTL{B}({y}))")
    if op == 12: return c.wv(d, f"{s}MULL{B}({x}, {y})")
    if op in (8, 10): return c.wv(d, f"(V)(({W}){c.v(d)} {'+' if op == 8 else '-'} ({W}){s}MULL{B}({x}, {y}))")
    return None

def by_elem(c, w, q, u, sz, d, n, F):
    op = w >> 12 & 15; L, M, H = w >> 21 & 1, w >> 20 & 1, w >> 11 & 1; rm = w >> 16 & 15
    a = c.v(n); s = "U" if u else "S"
    if op in (1, 5, 9):                                                          # fmla/fmls/fmul
        if op != 9 or u or sz < 2: return None
        D = sz == 3; ix = H if D else H << 1 | L
        if D and (L or not q): return None
        b = c.v(M << 4 | rm); X = "D" if D else "S"; B = 64 if D else 32
        return F(f"VFMUL_{X}({a}, DUP{B}((({U[sz]}){b})[{ix}]))")
    if sz not in (1, 2): return None
    if sz == 1: ix = H << 2 | L << 1 | M; b = c.v(rm)
    else: ix = H << 1 | L; b = c.v(M << 4 | rm)
    B = 8 << sz; T = U[sz]; e = f"DUP{B}((({T}){b})[{ix}])"
    if op == 8 and not u: return F(f"(V)(({T}){a} * ({T}){e})")
    if op in (0, 4) and u: return F(f"(V)(({T}){c.v(d)} {'+' if op == 0 else '-'} ({T}){a} * ({T}){e})")
    W = U[sz + 1]; x = f"UP({a})" if q else a
    if op == 10: return c.wv(d, f"{s}MULL{B}({x}, {e})")
    if op in (2, 6): return c.wv(d, f"(V)(({W}){c.v(d)} {'+' if op == 2 else '-'} ({W}){s}MULL{B}({x}, {e}))")
    return None

def across(c, q, u, sz, op, d, n):
    if op == 27 and not u and sz < 3 and not (sz == 2 and not q):
        return c.wv(d, f"WD(ADDV{8 << sz}({c.v(n)}, {(16 if q else 8) >> sz}))")
    return None

def misc(c, w, q, u, sz, op, d, n, F):
    a = c.v(n); T, ST = U[sz], S_[sz]; B = 8 << sz
    if op == 0 and sz < 3 - u: return F(f"REV{32 if u else 64}_{B}({a})")
    if op == 1 and not u and sz == 0: return F(f"REV16_8({a})")
    if op == 5 and u and sz == 0: return F(f"~{a}")
    if op == 5 and u and sz == 1:
        return None
    if op == 5 and not u and sz == 0: return F(f"CNT8({a})")
    if op == 18 and not u and sz < 3:
        x = f"XTN{B}({a}, 0)"; return c.wv(d, f"HI2({c.v(d)}, {x})" if q else x)
    if op == 19 and u and sz < 3:                                                # shll
        return c.wv(d, f"(V)(({U[sz + 1]})UXTL{B}({f'UP({a})' if q else a}) << {B})")
    if op in (8, 9, 10, 11):
        if sz == 3 and not q: return None
        e = {(8, 0): f"(V)(({ST}){a} > 0)", (8, 1): f"(V)(({ST}){a} >= 0)", (9, 0): f"(V)(({ST}){a} == 0)", (9, 1): f"(V)(({ST}){a} <= 0)",
             (10, 0): f"(V)(({ST}){a} < 0)", (11, 0): f"(V)((({T}){a} ^ ({T})(({ST}){a} >> {B - 1})) - ({T})(({ST}){a} >> {B - 1}))", (11, 1): f"(V)(-({T}){a})"}.get((op, u))
        return F(e) if e else None
    if op == 23 and not u and sz == 1: return c.wv(d, f"FCVTL_({f'UP({a})' if q else a})")
    if op == 22 and not u and sz == 1:
        x = f"FCVTN_({a})"; return c.wv(d, f"HI2({c.v(d)}, {x})" if q else x)
    D = sz & 1; h = sz >> 1; X = "D" if D else "S"; FT = "v2d" if D else "v4f"
    if D and not q: return None
    M = "0x8000000000000000ull" if D else "0x8000000080000000ull"
    e = {(15, 0, 1): f"{a} & ~(V){{{M}, {M}}}", (15, 1, 1): f"{a} ^ (V){{{M}, {M}}}", (31, 1, 1): f"VFSQRT_{X}({a})",
         (12, 0, 1): f"(V)(({FT}){a} > 0)", (12, 1, 1): f"(V)(({FT}){a} >= 0)", (13, 0, 1): f"(V)(({FT}){a} == 0)", (13, 1, 1): f"(V)(({FT}){a} <= 0)", (14, 0, 1): f"(V)(({FT}){a} < 0)",
         (27, 0, 1): f"VFCVTZS_{X}({a})", (27, 1, 1): f"VFCVTZU_{X}({a})", (29, 0, 0): f"VSCVTF_{X}({a})", (29, 1, 0): f"VUCVTF_{X}({a})"}.get((op, u, h))
    return F(e) if e else None

def simd_scalar(c, w, u, idx, sz, d, n, m):
    a = c.v(n); D = sz & 1; X = "D" if D else "S"; FT = "v2d" if D else "v4f"; R = "RDF" if D else "RF"; r = "RD" if D else "RS"; WF = "WDF" if D else "WF"; W = "WD" if D else "WS"
    B = 64 if D else 32
    if idx:
        if w >> 10 & 1:
            if w >> 23 & 1 or w >> 19 & 15 == 0: return None
            op = w >> 11 & 31; im = w >> 16 & 127
            if op == 28 and im >= 32:
                D = im >= 64; fb = (128 if D else 64) - im; t = ("u" if u else "s") + ("64" if D else "32")
                return c.wv(d, f"{'WDF((double)' if D else 'WF((float)'}(({t}){'RD' if D else 'RS'}({a})) * 0x1p-{fb}{'' if D else 'f'})")
            if im < 64: return None
            return shift_imm(c, w, 0, u, d, n, lambda e: c.wv(d, f"LOW({e})"), True)
        if w >> 12 & 15 == 9 and not u and sz > 1:
            H, L, M = w >> 11 & 1, w >> 21 & 1, w >> 20 & 1
            if D and L: return None
            b = c.v(M << 4 | w >> 16 & 15); ix = H if D else H << 1 | L
            return c.wv(d, f"{W}(fmul{'d' if D else 's'}({r}({a}), (({U[2 + D]}){b})[{ix}]))")
        return None
    if w >> 21 & 1:
        if w >> 10 & 1:
            op = w >> 11 & 31; b = c.v(m)
            if op < 24:
                if sz != 3: return None
                e = {(16, 0): f"{a}[0] + {b}[0]", (16, 1): f"{a}[0] - {b}[0]", (17, 1): f"-(u64)({a}[0] == {b}[0])", (17, 0): f"-(u64)(({a}[0] & {b}[0]) != 0)",
                     (6, 0): f"-(u64)((s64){a}[0] > (s64){b}[0])", (6, 1): f"-(u64)({a}[0] > {b}[0])", (7, 0): f"-(u64)((s64){a}[0] >= (s64){b}[0])", (7, 1): f"-(u64)({a}[0] >= {b}[0])"}.get((op, u))
                if op == 8: return c.wv(d, f"LOW({'U' if u else 'S'}SHL64({a}, {b}))")
                return c.wv(d, f"WD({e})") if e else None
            h = sz >> 1
            if op == 26 and u and h: return c.wv(d, f"{W}(fsub{'d' if D else 's'}({r}({a}), {r}({b})) & {'~(1ull << 63)' if D else '0x7fffffffu'})")
            o = {(28, 0, 0): "==", (28, 1, 0): ">=", (28, 1, 1): ">"}.get((op, u, h))
            return c.wv(d, f"{W}(-(u{B})({R}({a}) {o} {R}({b})))") if o else None
        z = w >> 17 & 31; op = w >> 12 & 31; h = sz >> 1
        if w >> 10 & 3 != 2: return None
        if z == 16:
            if op == 29 and not h: return c.wv(d, f"{WF}(({'double' if D else 'float'})({'u' if u else 's'}{B}){r}({a}))")
            if op == 27 and h: return c.wv(d, f"{W}(D2{'U' if u else 'S'}{B}({R}({a})))")
            if h and (op, u) in ((12, 0), (12, 1), (13, 0), (13, 1), (14, 0)):
                o = {(12, 0): ">", (12, 1): ">=", (13, 0): "==", (13, 1): "<=", (14, 0): "<"}[op, u]
                return c.wv(d, f"{W}(-(u{B})({R}({a}) {o} 0))")
            if sz == 3 and (op, u) in ((8, 0), (8, 1), (9, 0), (9, 1), (10, 0)):
                o = {(8, 0): ">", (8, 1): ">=", (9, 0): "==", (9, 1): "<=", (10, 0): "<"}[op, u]
                return c.wv(d, f"WD(-(u64)((s64){a}[0] {o} 0))")
            if sz == 3 and op == 11: return c.wv(d, f"WD({'0 - ' + a + '[0]' if u else f'(s64){a}[0] < 0 ? 0 - {a}[0] : {a}[0]'})")
            return None
        if z == 24:
            if op == 27 and not u and sz == 3: return c.wv(d, f"WD({a}[0] + {a}[1])")
            if u and op == 13 and not h: return c.wv(d, f"{W}(fadd{'d' if D else 's'}({'%s[0], %s[1]' % (a, a) if D else f'((v4u32){a})[0], ((v4u32){a})[1]'}))")
            return None
        if z == 20 and not u and sz == 0:
            if op == 0: return c.wv(d, f"WS(ror32(RS({a}), 2))")
            if op == 1: return c.wv(d, f"kkh_sha1su1({c.v(d)}, {a})")
            if op == 2: return c.wv(d, f"kkh_sha256su0({c.v(d)}, {a})")
        return None
    if u:
        return None
    if w >> 10 & 1:                                                              # dup scalar
        if sz or w >> 11 & 31 or m & 15 == 0: return None
        s = (m & -m).bit_length() - 1; return c.wv(d, f"W{'BHSD'[s]}((({U[s]}){a})[{m >> s + 1}])")
    if sz == 0 and w >> 10 & 3 == 0 and not w >> 15 & 1:
        op = w >> 12 & 7; b = c.v(m); o = c.v(d)
        if op < 3: return c.wv(d, f"kkh_sha1({o}, {a}, {b}, {op})")
        if op == 3: return c.wv(d, f"kkh_sha1su0({o}, {a}, {b})")
        if op < 7: return c.wv(d, f"kkh_sha256{['h', 'h2', 'su1'][op - 4]}({o}, {a}, {b})")
    return None

def crypto3(c, w):
    d = w & 31; n = w >> 5 & 31; m = w >> 16 & 31; o = w >> 21 & 7
    if o in (0, 1):
        if w >> 15 & 1: return None
        a, b, e = c.v(n), c.v(m), c.v(w >> 10 & 31); return c.wv(d, f"{a} ^ {b} ^ {e}" if o == 0 else f"{a} ^ ({b} & ~{e})")
    if o == 4:
        k = w >> 10 & 63; x = f"({c.v(n)} ^ {c.v(m)})"; return c.wv(d, f"{x} >> {k} | {x} << {64 - k}" if k else x)
    if o == 3 and w >> 12 & 15 == 8:
        k = w >> 10 & 3; a, b = c.v(n), c.v(m)
        if k == 3: return c.wv(d, f"{a} ^ ({b} << 1 | {b} >> 63)")
        return c.wv(d, f"kkh_sha512{['h', 'h2', 'su1'][k]}({c.v(d)}, {a}, {b})")
    if w & 0xfffffc00 == 0xcec08000: return c.wv(d, f"kkh_sha512su0({c.v(d)}, {c.v(n)})")
    return None
