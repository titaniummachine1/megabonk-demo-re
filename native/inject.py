#!/usr/bin/env python3
"""Inject native/megabonk_overlay.dll into Megabonk Demo.exe (LoadLibraryW remote thread)."""
import ctypes
import ctypes.wintypes as wt
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import megabonk_trainer as T  # noqa: E402


def inject(dll_path, pid=None):
    if pid is None:
        pid = T.find_game_pid()
    if not pid:
        print("Megabonk Demo.exe is not running")
        return False
    dll_path = os.path.abspath(dll_path)
    if not os.path.exists(dll_path):
        print("DLL not found:", dll_path)
        return False
    h = T.k32.OpenProcess(T.PROCESS_ALL_ACCESS, False, pid)
    if not h:
        print("OpenProcess failed:", ctypes.get_last_error())
        return False
    try:
        k32 = T.k32
        k32.VirtualAllocEx.restype = ctypes.c_void_p
        k32.VirtualAllocEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wt.DWORD, wt.DWORD]
        k32.GetModuleHandleW.restype = wt.HMODULE
        k32.GetModuleHandleW.argtypes = [wt.LPCWSTR]
        k32.GetProcAddress.restype = ctypes.c_void_p
        k32.GetProcAddress.argtypes = [wt.HMODULE, ctypes.c_char_p]
        k32.CreateRemoteThread.restype = wt.HANDLE
        k32.CreateRemoteThread.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p,
                                           ctypes.c_void_p, wt.DWORD, ctypes.POINTER(wt.DWORD)]
        k32.WaitForSingleObject.restype = wt.DWORD
        k32.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
        k32.GetExitCodeThread.restype = wt.BOOL
        k32.GetExitCodeThread.argtypes = [wt.HANDLE, ctypes.POINTER(wt.DWORD)]

        data = (dll_path + "\0").encode("utf-16-le")
        mem = k32.VirtualAllocEx(h, None, len(data), 0x3000, 0x04)  # COMMIT|RESERVE, RW
        if not mem:
            print("VirtualAllocEx failed:", ctypes.get_last_error())
            return False
        got = ctypes.c_size_t()
        if not k32.WriteProcessMemory(h, ctypes.c_void_p(mem), data, len(data), ctypes.byref(got)):
            print("WriteProcessMemory failed:", ctypes.get_last_error())
            return False
        hmod = k32.GetModuleHandleW("kernel32.dll")
        loadlib = k32.GetProcAddress(hmod, b"LoadLibraryW")
        tid = wt.DWORD()
        th = k32.CreateRemoteThread(h, None, 0, ctypes.c_void_p(loadlib), ctypes.c_void_p(mem), 0, ctypes.byref(tid))
        if not th:
            print("CreateRemoteThread failed:", ctypes.get_last_error())
            return False
        k32.WaitForSingleObject(th, 5000)
        code = wt.DWORD()
        k32.GetExitCodeThread(th, ctypes.byref(code))
        print(f"injected {dll_path} into pid {pid}; LoadLibraryW base=0x{code.value:x} (tid {tid.value})")
        return code.value != 0
    finally:
        T.k32.CloseHandle(h)


def unload():
    """Signal the overlay DLL (named event) to restore all patches, unhook and FreeLibrary."""
    k32 = T.k32
    k32.OpenEventW.restype = wt.HANDLE
    k32.OpenEventW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
    k32.SetEvent.restype = wt.BOOL
    k32.SetEvent.argtypes = [wt.HANDLE]
    h = k32.OpenEventW(0x0002, False, "Local\\MegabonkOverlayUnload")  # EVENT_MODIFY_STATE
    if not h:
        print("overlay unload event not found (overlay DLL not loaded in a game process?)")
        return False
    k32.SetEvent(h)
    k32.CloseHandle(h)
    print("unload signal sent (F11 does the same in game)")
    return True


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--unload":
        ok = unload()
        sys.exit(0 if ok else 1)
    dll = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "megabonk_overlay.dll")
    ok = inject(dll)
    sys.exit(0 if ok else 1)
