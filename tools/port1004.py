"""Find the game addresses the Final Foliage DLL uses in another game build (1.0.0.4), starting from 1.0.0.5.

usage: python port1004.py <exe 1.0.0.5> <exe 1.0.0.4> [name ...]

Data addresses (globals, UClass caches, uniform-buffer layouts): every RIP-relative instruction in 1.0.0.5 that points
at the address (or up to 0x40 bytes before it, e.g. the start of the struct it lives in) is a reference. For each one a
byte pattern of the surrounding instructions is made (operands that point into the image wildcarded) and looked up in
1.0.0.4; where it matches exactly once, the same instruction there gives the 1.0.0.4 address. The answer is the
address most references agree on; the report shows the votes.
Code addresses: the pattern starts at the address itself.
Read-only on both exes. Needs dumpbin (Visual Studio 2022).
"""
import collections, glob, json, os, re, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
IMAGE_BASE = 0x140000000
DUMPBIN = sorted(glob.glob(r'C:\Program Files\Microsoft Visual Studio\2022\*\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe'))[-1]

# name -> (kind, rva in 1.0.0.5)
DATA = {
    'GDynamicRHI':        0x8F49BC0,
    'ViewLayout':         0x90BCAF0,
    'RenderingGroupsLayout': 0x9094390,
    'CullingGroupsLayout':   0x90941B0,
    'NameBlocks':         0x90D3C10,
    'GUObjectArray':      0x871EB28,
    'ACharacterClass':    0x9176520,
    'PlayerCharClass':    0x90F7700,
    'DamageSrcClass':     0x90F0DB8,
    'WeaponClass':        0x90F8328,
    'WorldClass':         0x9179EE0,
    'SphereClass':        0x9179A38,
    'CapsuleClass':       0x9176538,
    'ShapeClass':         0x91795E0,
    'DSCompClass':        0x90F0D28,
    'ISMClass':           0x9176DA8,
    'HISMClass':          0x9176CF8,
    'FoliageClass':       0x9166CE0,
    'MEClass':            0x91774B8,
}
CODE = {
    'ProcessEvent':       0x19981F0,
    'SigSite':            0x10BE2DC,
    'WindHook':           0x163AE06,
}


class PE:
    def __init__(self, path):
        self.path = path; self.d = open(path, 'rb').read()
        pe = struct.unpack_from('<I', self.d, 0x3C)[0]
        nsec = struct.unpack_from('<H', self.d, pe + 6)[0]; opt = struct.unpack_from('<H', self.d, pe + 20)[0]
        self.secs = []
        for i in range(nsec):
            o = pe + 24 + opt + 40 * i
            name = self.d[o:o + 8].rstrip(b'\0').decode()
            vsize, va, rsize, raw = struct.unpack_from('<IIII', self.d, o + 8)
            self.secs.append((name, va, vsize, raw, rsize))
        self.text = next(s for s in self.secs if s[0] == '.text')

    def off(self, rva):
        for _, va, vs, raw, rs in self.secs:
            if va <= rva < va + min(vs, rs) or (va <= rva < va + rs): return raw + rva - va
        raise ValueError(hex(rva))

    def rva_of(self, off):
        for _, va, vs, raw, rs in self.secs:
            if raw <= off < raw + rs: return va + off - raw
        raise ValueError(hex(off))


def disasm(exe, rva, n):
    """[(rva, bytes, text)] for the instructions in [rva, rva+n)."""
    out = subprocess.run([DUMPBIN, '-nologo', '-disasm', '-range:%#x,%#x' % (IMAGE_BASE + rva, IMAGE_BASE + rva + n), exe],
                         capture_output=True, text=True).stdout
    ins = []
    for line in out.splitlines():
        m = re.match(r'\s+([0-9A-F]{16}): ((?:[0-9A-F]{2} )+)\s*(.*)$', line)
        if m:
            ins.append([int(m.group(1), 16) - IMAGE_BASE, bytes.fromhex(m.group(2).replace(' ', '')), m.group(3).strip()])
        else:
            m2 = re.match(r'\s+([0-9A-F]{2}(?: [0-9A-F]{2})*)\s*$', line)
            if m2 and ins: ins[-1][1] += bytes.fromhex(m2.group(1).replace(' ', ''))
    return ins


def rel_target(ins):
    """address an instruction points at (rel32 branch or [rip+disp32]), or None"""
    m = re.search(r'([0-9A-F]{16})', ins[2])
    if not m: return None
    v = int(m.group(1), 16)
    return v - IMAGE_BASE if IMAGE_BASE <= v < IMAGE_BASE + 0x10000000 else None


def mask_of(ins):
    """keep-mask for one instruction: bytes of a relative operand (rel32 / disp32) become wildcards"""
    b = ins[1]; n = len(b); keep = [True] * n
    if rel_target(ins) is None: return keep
    if b[0] in (0xE8, 0xE9) and n == 5: return [True] + [False] * 4
    if b[0] == 0x0F and n == 6 and 0x80 <= b[1] <= 0x8F: return [True, True] + [False] * 4
    # [rip+disp32]: find the disp32 whose value gives the target
    end = ins[0] + n; tgt = rel_target(ins)
    for k in range(n - 4, 0, -1):
        if struct.unpack_from('<i', b, k)[0] + end == tgt:
            keep[k:k + 4] = [False] * 4; return keep
    for k in range(1, n - 3):                      # instruction with an immediate after the displacement
        d = struct.unpack_from('<i', b, k)[0]
        if ins[0] + n + d == tgt: keep[k:k + 4] = [False] * 4; return keep
    keep[2:] = [False] * (n - 2)
    return keep


def find_all(data, pat, mask, lo, hi, limit=2):
    best, cur = (0, 0), 0
    for i, m in enumerate(mask + [False]):
        if m: cur += 1
        else:
            if cur > best[1] - best[0]: best = (i - cur, i)
            cur = 0
    k0, k1 = best; key = bytes(pat[k0:k1]); res = []
    if k1 - k0 < 4: return res
    i = data.find(key, lo + k0, hi)
    while i != -1:
        s = i - k0
        if s >= lo and s + len(pat) <= hi and all(not mask[j] or data[s + j] == pat[j] for j in range(len(pat))):
            res.append(s)
            if len(res) >= limit: break
        i = data.find(key, i + 1, hi)
    return res


_REFS = {}


def all_refs(pe):
    """every [rip+disp32] operand in .text (ModRM mod=00 rm=101) pointing into data: {target: [(file_off, imm)]}.
    The instruction may carry 0, 1 or 4 immediate bytes after the displacement, so each is recorded for all three ends;
    wrong guesses are dropped later when the instruction is disassembled."""
    if pe.path in _REFS: return _REFS[pe.path]
    _, tva, tvs, traw, trs = pe.text
    d = pe.d; refs = collections.defaultdict(list); end = traw + trs - 8
    lo, hi = 0x8000000, 0x9800000                 # .data / .rdata range of both builds
    for m in re.finditer(rb'[\x05\x0D\x15\x1D\x25\x2D\x35\x3D]', d[traw:end]):
        o = traw + m.start() + 1
        disp = struct.unpack_from('<i', d, o)[0]
        base = tva + (o - traw) + 4 + disp
        if not (lo - 8 <= base < hi): continue
        op, reg = d[o - 2], (d[o - 1] >> 3) & 7         # opcode byte before ModRM decides the immediate size
        if op in (0x80, 0x83, 0xC6, 0x6B, 0xC0, 0xC1) or (op == 0xF6 and reg == 0): imm = 1
        elif op in (0x81, 0xC7, 0x69) or (op == 0xF7 and reg == 0): imm = 4
        else: imm = 0
        t = base + imm
        if lo <= t < hi: refs[t].append((o, imm))
    _REFS[pe.path] = refs
    return refs


def refs_to(pe, rva, span=0x40, maxn=60):
    """reference sites whose target lies in [rva-span, rva], nearest target first: [(disp_file_off, target, imm)]"""
    refs = all_refs(pe); out = []
    for t in range(rva, rva - span - 1, -1):
        out += [(o, t, imm) for o, imm in refs.get(t, ())]
    return out[:maxn * 4]


def port_data(a, b, name, rva, verbose=False):
    _, tva, _, traw, trs = a.text
    _, tvb, _, trawb, trsb = b.text
    votes = collections.Counter(); tried = 0; examples = {}
    for site_off, tgt, imm in refs_to(a, rva):
        site = a.rva_of(site_off)
        ins = disasm(a.path, site - 64, 112)
        idx = next((i for i, x in enumerate(ins) if x[0] < site < x[0] + len(x[1]) and rel_target(x) == tgt), None)
        if idx is None: continue
        tried += 1
        delta = rva - tgt
        for before, after in ((2, 2), (3, 3), (1, 3), (3, 1), (4, 4), (0, 4), (4, 0)):
            s0, s1 = max(0, idx - before), min(len(ins), idx + after + 1)
            sel = ins[s0:s1]; pat, mask = [], []; rpos = 0
            for j, x in enumerate(sel):
                if j == idx - s0: rpos = len(pat)
                pat += list(x[1]); mask += mask_of(x)
            if sum(mask) < 12: continue
            hits = find_all(b.d, pat, mask, trawb, trawb + trsb)
            if len(hits) != 1: continue
            # decode the reference instruction in b at the same position
            hrva = b.rva_of(hits[0])
            ib = disasm(b.path, hrva + rpos, 16)
            if not ib or ib[0][0] != hrva + rpos: continue
            tb = rel_target(ib[0])
            if tb is None: continue
            ans = tb + delta
            votes[ans] += 1; examples.setdefault(ans, (site, hrva + rpos))
            break
        if tried >= 40 and votes and votes.most_common(1)[0][1] >= 5: break
    return votes, tried, examples


def port_code(a, b, name, rva):
    ins = disasm(a.path, rva, 128)
    _, tvb, _, trawb, trsb = b.text
    pat, mask = [], []
    for x in ins:
        pat += list(x[1]); mask += mask_of(x)
        if len(pat) >= 16 and sum(mask) >= 12:
            hits = find_all(b.d, pat, mask, trawb, trawb + trsb)
            if len(hits) == 1: return b.rva_of(hits[0]), len(pat)
            if not hits: return None, len(pat)
    return None, len(pat)


if __name__ == '__main__':
    a, b = PE(sys.argv[1]), PE(sys.argv[2])
    only = set(sys.argv[3:])
    res = {}
    for name, rva in DATA.items():
        if only and name not in only: continue
        votes, tried, ex = port_data(a, b, name, rva)
        top = votes.most_common(3)
        res[name] = {'kind': 'data', 'rva1005': '%08X' % rva, 'rva1004': ('%08X' % top[0][0]) if top else None,
                     'votes': {('%08X' % k): v for k, v in top}, 'refs_tried': tried}
        print('%-22s %08X -> %s   votes %s  (refs tried %d)' % (name, rva, res[name]['rva1004'], res[name]['votes'], tried), flush=True)
    for name, rva in CODE.items():
        if only and name not in only: continue
        r, n = port_code(a, b, name, rva)
        res[name] = {'kind': 'code', 'rva1005': '%08X' % rva, 'rva1004': ('%08X' % r) if r is not None else None, 'pattern_len': n}
        print('%-22s %08X -> %s   (code pattern %d bytes)' % (name, rva, res[name]['rva1004'], n), flush=True)
    if not only:
        json.dump(res, open(os.path.join(HERE, 'port1004.json'), 'w'), indent=1)
        print('wrote tools/port1004.json')
