#!/usr/bin/env python3
"""Safe in-place overlay swap: unload old DLL, keep god mode on during the gap, inject new DLL."""
import ctypes
import ctypes.wintypes as wt
import os
import shutil
import sys
import time

ROOT = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ROOT)
sys.path.insert(0, os.path.dirname(ROOT))
import inject  # noqa: E402
import megabonk_trainer as T  # noqa: E402

DAMAGE_RVA = 0x428220
DEFAULT_LOG = os.path.join(ROOT, "overlay_full_log.txt")
LOG = DEFAULT_LOG


def resolve_log_path(pid):
    """Overlay logs next to the game exe; fallback LOCALAPPDATA\\MegabonkOverlay if exe dir not writable."""
    exe_dir = None
    try:
        import megabonk_profiles
        exe_dir = megabonk_profiles.exe_dir(pid)
    except Exception:
        pass
    if exe_dir:
        p = os.path.join(exe_dir, "overlay_full_log.txt")
        if os.path.exists(p):
            return p
    la = os.environ.get("LOCALAPPDATA")
    if la:
        p = os.path.join(la, "MegabonkOverlay", "overlay_full_log.txt")
        if os.path.exists(p):
            return p
    return os.path.join(exe_dir, "overlay_full_log.txt") if exe_dir else DEFAULT_LOG


def log_size():
    try:
        return os.path.getsize(LOG)
    except OSError:
        return 0


def log_tail_from(pos):
    try:
        with open(LOG, "rb") as f:
            f.seek(pos)
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def main():
    pid = int(sys.argv[1]) if len(sys.argv) > 1 else T.find_game_pid()
    new_dll = os.path.join(ROOT, "megabonk_overlay_full_v2.dll")
    dst_dll = os.path.join(ROOT, "megabonk_overlay_full.dll")
    if not os.path.exists(new_dll):
        print("missing", new_dll)
        return 1
    game = T.Game(pid)
    global LOG
    LOG = resolve_log_path(pid)
    print("log:", LOG)
    ga = game.ga_base
    print(f"pid={pid} GameAssembly={ga:#x} old_overlay_base={game._module_base('megabonk_overlay_full.dll')}")

    pos = log_size()
    inject.unload()
    patched_gap = False
    t0 = time.time()
    while time.time() - t0 < 12.0:
        txt = log_tail_from(pos)
        if "shutdown: cheats restored" in txt:
            if not patched_gap:
                ok = game.write_exec(ga + DAMAGE_RVA, b"\xC3")
                patched_gap = True
                print(f"gap guard: Damage -> C3 ok={ok} at {time.time() - t0:.3f}s")
            if "overlay unloaded" in txt:
                break
        time.sleep(0.004)
    else:
        print("timeout waiting for unload")
        return 1
    if not patched_gap:
        game.write_exec(ga + DAMAGE_RVA, b"\xC3")
    print("Damage byte now:", game.read(ga + DAMAGE_RVA, 4).hex())

    t0 = time.time()
    while time.time() - t0 < 8.0:
        if not game._module_base("megabonk_overlay_full.dll"):
            break
        time.sleep(0.05)
    shutil.copyfile(new_dll, dst_dll)
    print("copied new build ->", dst_dll, os.path.getsize(dst_dll), "bytes")
    ok = inject.inject(dst_dll, pid=pid)
    print("inject ok:", ok, f"(swap took {time.time() - t0:.2f}s after unload)")
    game.close()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
