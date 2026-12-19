import json, sys, io, struct, re, os
from pathlib import Path
import pefile
from capstone import *
from capstone.x86 import X86_REG_RIP, X86_OP_REG, X86_OP_IMM, X86_OP_MEM, X86_OP_INVALID

sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8')

ROOT = os.environ.get('MEGABONK_RE_ROOT', str(Path(__file__).resolve().parents[1]))
GAME = os.environ.get('MEGABONK_GAME_DIR', r'C:\Program Files (x86)\Steam\steamapps\common\Megabonk Demo')
DLL = GAME + r'\GameAssembly.dll'

B = json.load(open(ROOT + r'\rea\il2cpp-linked.json', encoding='utf-8'))
NR = B['records'][0]['normalized_result']
types = NR['types']; methods = NR['methods']; addrs = NR['method_addresses']
rt = NR['return_types']; params = NR['parameters']; pt = NR['parameter_types']

pe = pefile.PE(DLL, fast_load=True)
IMAGE_BASE = pe.OPTIONAL_HEADER.ImageBase
data = open(DLL, 'rb').read()

sections = []
for s in pe.sections:
    sections.append((s.VirtualAddress, s.Misc_VirtualSize, s.PointerToRawData, s.SizeOfRawData, s.Name.rstrip(b'\0').decode()))

def rva_to_off(rva):
    for va, vs, raw, rsz, nm in sections:
        if va <= rva < va + max(vs, rsz):
            off = raw + (rva - va)
            if off < len(data):
                return off
    return None

def read_cstr(rva, maxlen=300):
    off = rva_to_off(rva)
    if off is None: return None
    end = data.find(b'\0', off, off + maxlen)
    if end < 0: end = off + maxlen
    chunk = data[off:end]
    if len(chunk) >= 2 and all(32 <= c < 127 or c in (9, 10, 13) for c in chunk):
        return chunk.decode('ascii', 'replace')
    return None

by_addr = {}
for mi, a in enumerate(addrs):
    if a.get('address'):
        by_addr.setdefault(int(a['address'], 16), []).append(mi)
sorted_method_addrs = sorted(by_addr)

import bisect
def containing_method(addr):
    i = bisect.bisect_right(sorted_method_addrs, addr) - 1
    if i >= 0:
        a = sorted_method_addrs[i]
        # crude bound: next method start
        nxt = sorted_method_addrs[i + 1] if i + 1 < len(sorted_method_addrs) else a + 0x2000
        if addr < nxt:
            return a, by_addr[a][0]
    return None, None

def method_sig(mi):
    m = methods[mi]
    t = types[m['declaring_type']]
    ps = []
    for pi in range(m.get('parameter_start', 0), m.get('parameter_start', 0) + m.get('parameter_count', 0)):
        ps.append(pt[pi]['name'] + ' ' + params[pi]['name'])
    return f"{t['namespace']}.{t['name']}::{m['name']}({', '.join(ps)}) -> {rt[mi]['name']}"

def find_methods(pat):
    out = []
    for mi, m in enumerate(methods):
        t = types[m['declaring_type']]
        full = f"{t['namespace']}.{t['name']}::{m['name']}"
        if pat.lower() in full.lower():
            out.append(mi)
    return out

md = Cs(CS_ARCH_X86, CS_MODE_64)
md.detail = True

def disasm_code(start, max_insn=1200, max_bytes=0x8000, end=None):
    rva = start - IMAGE_BASE
    off = rva_to_off(rva)
    if off is None:
        print('NO OFFSET', hex(start)); return
    code = data[off:off + max_bytes]
    count = 0
    for ins in md.disasm(code, start):
        if end and ins.address >= end: break
        if count >= max_insn: break
        count += 1
        mnem = ins.mnemonic
        ops = []
        annot = []
        for op in ins.operands:
            if op.type == X86_OP_REG:
                ops.append(ins.reg_name(op.reg))
            elif op.type == X86_OP_IMM:
                v = op.imm & (2**64 - 1)
                if v >= 2**63: v -= 2**64
                if mnem in ('call', 'jmp') or mnem.startswith('j'):
                    tgt = v
                    if tgt in by_addr:
                        annot.append('-> ' + ' | '.join(method_sig(x) for x in by_addr[tgt][:2]))
                    else:
                        cm, cmi = containing_method(tgt)
                        if cm is not None:
                            annot.append(f'-> {method_sig(cmi)} +0x{tgt-cm:x}')
                    sv = v - IMAGE_BASE
                    if 0 <= sv < len(data):
                        s = read_cstr(sv, 80)
                        if s and len(s) >= 3: annot.append('str:' + repr(s))
                    ops.append(hex(v))
                else:
                    ops.append(hex(v) if abs(v) > 9 else str(v))
            elif op.type == X86_OP_MEM:
                base = ins.reg_name(op.mem.base) if op.mem.base else ''
                idx = ins.reg_name(op.mem.index) if op.mem.index else ''
                disp = op.mem.disp
                if op.mem.base == X86_REG_RIP:
                    tgt = ins.address + ins.size + disp
                    srva = tgt - IMAGE_BASE
                    s = read_cstr(srva, 120)
                    if s and len(s) >= 3:
                        annot.append('str@' + hex(tgt) + ':' + repr(s))
                    else:
                        o = rva_to_off(srva)
                        if o is not None and o + 8 <= len(data):
                            val = struct.unpack_from('<Q', data, o)[0]
                            annot.append('mem@' + hex(tgt) + ' val=' + hex(val))
                        else:
                            annot.append('mem@' + hex(tgt))
                    ops.append(f'[rip{disp:+#x}]')
                else:
                    parts = []
                    if base: parts.append(base)
                    if idx: parts.append(idx + (f'*{op.mem.scale}' if op.mem.scale != 1 else ''))
                    if disp:
                        parts.append(f'{disp:+#x}')
                    ops.append('[' + ''.join(parts).replace('+-', '-') + ']')
            else:
                ops.append('?')
        print(f'{ins.address:x}: {mnem:<8} {", ".join(ops):<40} {" ; ".join(annot)}'.rstrip())
        if mnem == 'int3' and count > 2:
            idx0 = ins.address - start
            if code[idx0 + 1: idx0 + 4] == b'\xcc\xcc\xcc':
                break

def disasm_method(mi, max_insn=1200):
    a = addrs[mi]
    if not a.get('address'):
        print('NO ADDRESS', method_sig(mi)); return
    start = int(a['address'], 16)
    print('=' * 100)
    print(f'[{mi}] {hex(start)}  {method_sig(mi)}')
    disasm_code(start, max_insn)
    print()

if __name__ == '__main__':
    args = sys.argv[1:]
    maxi = 1200
    if args and args[0].startswith('--max='):
        maxi = int(args[0].split('=')[1]); args = args[1:]
    for a in args:
        if a.startswith('0x'):
            tgt = int(a, 16)
            if tgt in by_addr:
                for mi in by_addr[tgt]: disasm_method(mi, maxi)
            else:
                cm, cmi = containing_method(tgt)
                print('=' * 100)
                print(f'raw {a}  (inside [{cmi}] {hex(cm) if cm else None} {method_sig(cmi) if cmi is not None else ""})')
                disasm_code(tgt, maxi)
        elif a.startswith('@'):  # @0xADDR:0xEND
            s, e = a[1:].split(':')
            st = int(s, 16); en = int(e, 16)
            cm, cmi = containing_method(st)
            print('=' * 100)
            print(f'range {s}..{e}  (inside [{cmi}] {method_sig(cmi) if cmi is not None else ""})')
            disasm_code(st, maxi, max_bytes=(en - st) + 16, end=en)
        else:
            for mi in find_methods(a):
                disasm_method(mi, maxi)
