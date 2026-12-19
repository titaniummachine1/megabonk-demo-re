"""Game build profiles: which executable / GameAssembly.dll / offsets the trainer is for.

The trainer must never guess offsets across versions: patching the wrong RVA either does nothing
or corrupts the game.  Every profile is identified by
  * process exe name,
  * SHA-256 of GameAssembly.dll (loaded from the exe directory),
and the trainer refuses to attach unless the hash matches a known-good profile (fail-closed).
"""
import hashlib
import os

# Known GameAssembly.dll hashes (computed from the file on disk)
PROFILES = {
    "demo_0_6_1b": {
        "exe": "Megabonk Demo.exe",
        "app_id": 3520070,
        "label": "Megabonk Demo v0.6.1b (Steam demo)",
        "gameassembly_sha256": "64c4dbfe8b24da3efb87b6af2e0312f51e45a4a5c510f100c99b6dd5ebc36e1d",
    },
    "full_1_0_69": {
        "exe": "Megabonk.exe",
        "app_id": 3405340,
        "label": "Megabonk v1.0.69 (build 21750826, Steam full game)",
        "gameassembly_sha256": "4350a7ae25ba7aec35677c213fdceabbb638676bb00ab59131d7d9c37b6e3d9e",
    },
}


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def exe_dir(pid):
    """Return the directory containing the executable of process `pid` (or None)."""
    import ctypes
    import ctypes.wintypes as wt
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenProcess.restype = wt.HANDLE
    k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
    k32.QueryFullProcessImageNameW.restype = wt.BOOL
    k32.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ctypes.POINTER(wt.DWORD)]
    k32.CloseHandle.argtypes = [wt.HANDLE]
    h = k32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return None
    try:
        buf = ctypes.create_unicode_buffer(1024)
        n = wt.DWORD(1024)
        if not k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(n)):
            return None
        return os.path.dirname(buf.value)
    finally:
        k32.CloseHandle(h)


SUPPORTED_OFFSETS = ("demo_0_6_1b",)  # profiles with verified offsets in megabonk_offsets.py


def identify(pid, require_supported=True):
    """Return (profile_key, profile_dict, ga_path) or raise RuntimeError with a readable reason.

    require_supported=True -> refuse builds that have no verified offsets (fail-closed)."""
    d = exe_dir(pid)
    if not d:
        raise RuntimeError("cannot query process image path")
    ga = os.path.join(d, "GameAssembly.dll")
    if not os.path.isfile(ga):
        raise RuntimeError(f"GameAssembly.dll not found next to the game executable: {ga}")
    digest = sha256_file(ga)
    for key, p in PROFILES.items():
        if p["gameassembly_sha256"] == digest:
            if require_supported and key not in SUPPORTED_OFFSETS:
                raise RuntimeError(
                    "this is %s (profile %s), which the trainer does NOT have verified offsets for yet.\n"
                    "  Supported builds: %s\n"
                    "  Refusing to attach: old offsets on another build would corrupt the process."
                    % (p["label"], key, ", ".join(SUPPORTED_OFFSETS)))
            return key, p, ga
    known = ", ".join(f"{k} ({p['gameassembly_sha256'][:12]}...)" for k, p in PROFILES.items())
    raise RuntimeError(
        "unknown Megabonk build: GameAssembly.dll sha256=%s\n"
        "  The trainer only supports builds with verified offsets: %s\n"
        "  Refusing to attach (a game update changed the code layout; patching by old offsets "
        "would corrupt the process)." % (digest, known))


def identify_exe(path):
    """Identify from a GameAssembly.dll path (offline). Returns key or None."""
    digest = sha256_file(path)
    for key, p in PROFILES.items():
        if p["gameassembly_sha256"] == digest:
            return key
    return None
