import ctypes, ctypes.wintypes as wt, struct, sys, io, subprocess

sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8')

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
psapi = ctypes.WinDLL('psapi', use_last_error=True)

PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_VM_READ = 0x0010
PROCESS_VM_WRITE = 0x0020
PROCESS_VM_OPERATION = 0x0008
PROCESS_ALL_ACCESS = 0x1F0FFF
LIST_MODULES_ALL = 0x03

k32.OpenProcess.restype = wt.HANDLE
k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
k32.ReadProcessMemory.restype = wt.BOOL
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.WriteProcessMemory.restype = wt.BOOL
k32.WriteProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k32.VirtualProtectEx.restype = wt.BOOL
k32.VirtualProtectEx.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wt.DWORD, ctypes.POINTER(wt.DWORD)]
psapi.EnumProcessModulesEx.restype = wt.BOOL
psapi.EnumProcessModulesEx.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.DWORD, ctypes.POINTER(wt.DWORD), wt.DWORD]
psapi.GetModuleBaseNameW.restype = wt.DWORD
psapi.GetModuleBaseNameW.argtypes = [wt.HANDLE, wt.HMODULE, wt.LPWSTR, wt.DWORD]

class MODULEINFO(ctypes.Structure):
    _fields_ = [('lpBaseOfDll', ctypes.c_void_p), ('SizeOfImage', wt.DWORD), ('EntryPoint', ctypes.c_void_p)]

psapi.GetModuleInformation.restype = wt.BOOL
psapi.GetModuleInformation.argtypes = [wt.HANDLE, wt.HMODULE, ctypes.POINTER(MODULEINFO), wt.DWORD]

def find_pid(name='Megabonk Demo.exe'):
    out = subprocess.check_output(['tasklist', '/FI', f'IMAGENAME eq {name}', '/FO', 'CSV', '/NH'], text=True, errors='ignore')
    for line in out.splitlines():
        if name.lower() in line.lower():
            parts = [p.strip('"') for p in line.split('","')]
            return int(parts[1])
    return None

def open_proc(pid):
    h = k32.OpenProcess(PROCESS_ALL_ACCESS, False, pid)
    if not h: raise OSError(ctypes.get_last_error())
    return h

def modules(h):
    arr = (wt.HMODULE * 1024)()
    needed = wt.DWORD()
    if not psapi.EnumProcessModulesEx(h, arr, ctypes.sizeof(arr), ctypes.byref(needed), LIST_MODULES_ALL):
        raise OSError(ctypes.get_last_error())
    n = needed.value // ctypes.sizeof(wt.HMODULE)
    res = {}
    for i in range(n):
        buf = ctypes.create_unicode_buffer(260)
        psapi.GetModuleBaseNameW(h, arr[i], buf, 260)
        mi = MODULEINFO()
        psapi.GetModuleInformation(h, arr[i], ctypes.byref(mi), ctypes.sizeof(mi))
        res[buf.value.lower()] = (mi.lpBaseOfDll, mi.SizeOfImage)
    return res

def rd(h, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t()
    if not k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got)):
        return None
    return buf.raw[:got.value]

def wr(h, addr, data):
    old = wt.DWORD()
    if not k32.VirtualProtectEx(h, ctypes.c_void_p(addr), len(data), 0x40, ctypes.byref(old)):
        return False
    got = ctypes.c_size_t()
    ok = k32.WriteProcessMemory(h, ctypes.c_void_p(addr), data, len(data), ctypes.byref(got))
    k32.VirtualProtectEx(h, ctypes.c_void_p(addr), len(data), old.value, ctypes.byref(old))
    return bool(ok) and got.value == len(data)

def u64(h, addr):
    b = rd(h, addr, 8)
    return struct.unpack('<Q', b)[0] if b and len(b) == 8 else None

def u32(h, addr):
    b = rd(h, addr, 4)
    return struct.unpack('<I', b)[0] if b and len(b) == 4 else None

def i32(h, addr):
    b = rd(h, addr, 4)
    return struct.unpack('<i', b)[0] if b and len(b) == 4 else None

def f32(h, addr):
    b = rd(h, addr, 4)
    return struct.unpack('<f', b)[0] if b and len(b) == 4 else None

def cstr(h, addr, maxlen=120):
    if not addr: return None
    b = rd(h, addr, maxlen)
    if not b: return None
    z = b.find(b'\0')
    if z >= 0: b = b[:z]
    try: return b.decode('utf-8')
    except: return None

def class_info(h, klass):
    if not klass or klass < 0x10000: return None
    return {'name': cstr(h, klass + 0x10), 'ns': cstr(h, klass + 0x18), 'static': u64(h, klass + 0xB8), 'cctor': u32(h, klass + 0xE4)}

if __name__ == '__main__':
    pid = find_pid()
    print('pid', pid)
    h = open_proc(pid)
    mods = modules(h)
    ga_base, ga_size = mods['gameassembly.dll']
    print('gameassembly base', hex(ga_base), 'size', hex(ga_size))
    for rva in [0x2147f78, 0x2147fe8, 0x2147e98, 0x2175db8, 0x2150610, 0x21634a0, 0x21448d8, 0x2147e98]:
        val = u64(h, ga_base + rva)
        info = class_info(h, val)
        print(hex(ga_base + rva), 'slot=', hex(val) if val else None, info)
