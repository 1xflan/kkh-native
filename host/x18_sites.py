"""List every instruction of the game's library that uses x18, with the same instruction on another register.
Usage: x18_sites.py libstardomkim.so > src/x18_sites.h   (needs objdump and clang)"""
import re, struct, subprocess, sys, tempfile, os
lib = sys.argv[1]
dis = subprocess.run(['objdump', '-d', '--no-show-raw-insn', lib], capture_output=True, text=True).stdout
use = re.compile(r'(?<![0-9a-zA-Z])([xw])18(?![0-9a-f])')
# OpenSSL keeps constant tables between its functions; they only look like code
tables = {'sha256_block_data_order', 'sha512_block_data_order', 'bn_mul_mont', 'gcm_ghash_v8', 'aes_v8_ctr32_encrypt_blocks', 'Camellia_decrypt'}
f, sites = None, []
for l in dis.splitlines():
    if l.endswith('>:'): f = l.split('<')[1][:-2]; continue
    if not re.match(r' *[0-9a-f]+: ', l): continue
    at, ins = l.split(':', 1); ins = ins.split('//')[0].strip().replace('\t', ' ')
    if not use.search(ins) or f in tables or ins.startswith('stnp'): continue
    if re.match(r'(cbn?z|tbn?z|adrp?|br|blr)\b', ins) or ']!' in ins and '[sp' in ins:
        print(f'by hand: {at} {f} {ins}', file=sys.stderr); continue
    regs = {int(r) for r in re.findall(r'(?<![0-9a-zA-Z])[xw](\d+)(?![0-9a-f])', ins)}
    t, u = [r for r in (9, 10, 11, 12, 13) if r not in regs][:2]
    sites.append((int(at, 16), t, u, use.sub(lambda m: f'{m[1]}{t}', ins)))
with tempfile.TemporaryDirectory() as d:
    s = os.path.join(d, 'a.s'); o = os.path.join(d, 'a.o')
    open(s, 'w').write('.text\n' + '\n'.join(x[3] for x in sites) + '\n')
    subprocess.run(['clang', '-c', '-arch', 'arm64', s, '-o', o], check=True)
    out = subprocess.run(['objdump', '-s', '-j', '__text', o], capture_output=True, text=True).stdout
words = []
for l in out.splitlines():
    m = re.match(r' ([0-9a-f]+) ((?:[0-9a-f]+ ){1,4})', l)
    if m: words += [struct.unpack('<I', bytes.fromhex(w))[0] for w in m[2].split()]
assert len(words) == len(sites), (len(words), len(sites))
data = open(lib, 'rb').read()      # the first segment has file offset = address
print('// Made by x18_sites.py: address, instruction, the same on register t, scratch registers t and u.')
print('static const struct { uint32_t at, old, now; uint8_t t, u; } g_x18[] = {')
for (at, t, u, _), w in zip(sites, words): print(f'{{0x{at:x},0x{struct.unpack_from("<I", data, at)[0]:x},0x{w:x},{t},{u}}},')
print('};')
