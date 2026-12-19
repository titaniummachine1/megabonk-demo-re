"""Offline verification of megabonk_guard targets against a GameAssembly.dll / steam_api64.dll.

Usage:
  python tools/verify_guard.py <profile_key> <GameAssembly.dll> [<steam_api64.dll>]
"""
import os
import sys
import struct

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import megabonk_guard as guard  # noqa: E402


def read_pe(path):
    with open(path, "rb") as f:
        b = f.read()
    e_lfanew = struct.unpack_from("<I", b, 0x3C)[0]
    coff = e_lfanew + 4
    nsec = struct.unpack_from("<H", b, coff + 2)[0]
    optsz = struct.unpack_from("<H", b, coff + 16)[0]
    so = coff + 20 + optsz
    secs = []
    for i in range(nsec):
        o = so + i * 40
        vs, va, rs, pr = struct.unpack_from("<IIII", b, o + 8)
        secs.append((va, vs, pr, rs))

    def rd(rva, n):
        for va, vs, pr, rs in secs:
            if va <= rva < va + max(vs, rs):
                off = pr + (rva - va)
                return b[off:off + n]
        return None
    return rd


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 1
    profile, ga_path = sys.argv[1], sys.argv[2]
    spec = guard.GUARD_PROFILES[profile]
    rd = read_pe(ga_path)
    ok_all = True
    print("== profile", profile, "->", ga_path)
    for name, rva, patch, expect, cat in spec["patches"]:
        cur = rd(rva, max(len(expect), len(patch)))
        ok = cur is not None and cur[:len(expect)] == expect
        ok_all &= ok
        print(f"  [{'OK' if ok else 'FAIL'}] {cat:9s} {name:52s} rva={rva:#x} "
              f"expect={expect.hex()} got={cur[:len(expect)].hex() if cur else None}")
    if len(sys.argv) > 3:
        p = sys.argv[3]
        rva = guard._pe_export_rva(p, guard.STEAM_UPLOAD_EXPORT)
        print(f"  steam export {guard.STEAM_UPLOAD_EXPORT}: rva={rva:#x}" if rva is not None
              else "  steam export not found")
        if rva is not None:
            rd2 = read_pe(p)
            code = rd2(rva, 8)
            print(f"    first bytes={code.hex()} stock={guard._looks_like_x64_function(code)}")
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
