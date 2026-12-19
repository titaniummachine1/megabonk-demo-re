#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <vector>

static FILE* g_log = nullptr;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    fprintf(g_log, "\n");
    fflush(g_log);
    va_end(ap);
}

static bool readable(uintptr_t addr, size_t n) {
    if (!addr) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD p = mbi.Protect & 0xFF;
    if (p == PAGE_NOACCESS || p == PAGE_GUARD || (mbi.Protect & PAGE_GUARD)) return false;
    uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    return addr + n <= end && addr + n > addr;
}
static bool read_cstr(uintptr_t p, char* out, size_t maxlen) {
    out[0] = 0;
    if (!p) return false;
    for (size_t i = 0; i + 1 < maxlen; i++) {
        if (!readable(p + i, 1)) return false;
        char c = *(char*)(p + i); out[i] = c;
        if (!c) return true;
    }
    out[maxlen - 1] = 0; return true;
}

static DWORD WINAPI thr(LPVOID) {
    g_log = fopen("C:\\gitProjects\\Megabonk CHeats\\native\\probe.log", "w");
    uintptr_t ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
    L("ga=%llx", (unsigned long long)ga);
    uintptr_t k = *(uintptr_t*)(ga + 0x216DDC0);
    L("di klass=%llx", (unsigned long long)k);
    uintptr_t namep = *(uintptr_t*)(k + 0x10);
    L("namep=%llx", (unsigned long long)namep);
    MEMORY_BASIC_INFORMATION mbi;
    VirtualQuery((LPCVOID)namep, &mbi, sizeof(mbi));
    L("name region base=%llx size=%zx type=%x prot=%x state=%x",
      (unsigned long long)mbi.BaseAddress, mbi.RegionSize, mbi.Type, mbi.Protect, mbi.State);
    uintptr_t sbase = (uintptr_t)mbi.BaseAddress; size_t ssize = mbi.RegionSize;
    std::vector<char> sbuf(ssize);
    memcpy(sbuf.data(), (void*)sbase, ssize);
    const char* cn = "InteractableChest"; size_t cnl = strlen(cn) + 1;
    uintptr_t nameaddr = 0;
    for (size_t i = 0; i + cnl <= ssize; i++) {
        if (memcmp(&sbuf[i], cn, cnl) == 0) { nameaddr = sbase + i; break; }
    }
    L("nameaddr=%llx", (unsigned long long)nameaddr);
    uint64_t needle = (uint64_t)nameaddr;
    uintptr_t expected_vt = ga + 0x281A50;
    uintptr_t addr = 0; int scanned = 0;
    while (addr < 0x7FFFFFFFFFFFULL) {
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) { L("VQ fail at %llx", (unsigned long long)addr); break; }
        uintptr_t base = (uintptr_t)mbi.BaseAddress; size_t size = mbi.RegionSize;
        DWORD p = mbi.Protect & 0xFF;
        bool rw = (p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY);
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && rw && size > 0 && size <= 0x20000000) {
            scanned++;
            size_t CHUNK = 8 * 1024 * 1024; std::vector<uint8_t> buf;
            size_t off = 0;
            while (off < size) {
                size_t n = size - off < CHUNK ? size - off : CHUNK;
                if (!readable(base + off, n)) { L("not readable base=%llx off=%zx n=%zx", (unsigned long long)base, off, n); break; }
                buf.resize(n + 8);
                memcpy(buf.data(), (void*)(base + off), n);
                for (size_t i = 0; i + 8 <= n; i += 8) {
                    if (memcmp(buf.data() + i, &needle, 8) == 0) {
                        uintptr_t cand = base + off + i;
                        uintptr_t kk = cand - 0x10;
                        char ns[160] = { 0 };
                        uintptr_t nsp = *(uintptr_t*)(kk + 0x18);
                        bool okc = read_cstr(nsp, ns, sizeof(ns));
                        uintptr_t vt = *(uintptr_t*)(kk + 0x1a8);
                        L("HIT cand=%llx kk=%llx nsread=%d ns='%s' vt=%llx expected=%llx",
                          (unsigned long long)cand, (unsigned long long)kk, okc ? 1 : 0, ns,
                          (unsigned long long)vt, (unsigned long long)expected_vt);
                    }
                }
                if (n < CHUNK) break;
                off += n;
            }
        }
        addr = base + size;
        if (size == 0) break;
    }
    L("done scanned_regions=%d", scanned);
    fclose(g_log);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE h, DWORD r, LPVOID) {
    if (r == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(h); HANDLE t = CreateThread(nullptr, 0, thr, nullptr, 0, nullptr); if (t) CloseHandle(t); }
    return TRUE;
}
