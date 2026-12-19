#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <vector>
#include <string>
#include "megabonk_offsets.h"

static FILE* g_log = nullptr;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); fprintf(g_log, "\n"); fflush(g_log); va_end(ap);
}

// ---- exact helpers from overlay.cpp ----
static uintptr_t g_ga = 0;
static bool readable(uintptr_t addr, size_t n = 1) {
    if (!addr) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD p = mbi.Protect & 0xFF;
    if (p == PAGE_NOACCESS || p == PAGE_GUARD || (mbi.Protect & PAGE_GUARD)) return false;
    uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    return addr + n <= end && addr + n > addr;
}
template <typename T>
static inline T rd(uintptr_t a) { T v{}; if (readable(a, sizeof(T))) memcpy(&v, (void*)a, sizeof(T)); return v; }
static bool read_cstr(uintptr_t p, char* out, size_t maxlen) {
    if (!out || maxlen == 0) return false;
    out[0] = 0;
    if (!p) return false;
    for (size_t i = 0; i + 1 < maxlen; i++) {
        if (!readable(p + i, 1)) break;
        char c = *(char*)(p + i);
        out[i] = c;
        if (!c) return true;
    }
    out[maxlen - 1] = 0;
    return out[0] != 0;
}
template <typename F>
static uintptr_t scan_for_qword(uint64_t needle, F valid, size_t max_region = 0x20000000) {
    uintptr_t addr = 0;
    MEMORY_BASIC_INFORMATION mbi;
    const size_t CHUNK = 8 * 1024 * 1024;
    std::vector<uint8_t> buf;
    while (addr < 0x7FFFFFFFFFFFULL) {
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        uintptr_t base = (uintptr_t)mbi.BaseAddress;
        size_t size = mbi.RegionSize;
        DWORD p = mbi.Protect & 0xFF;
        bool rw = (p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY);
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && rw && size > 0 && size <= max_region) {
            size_t off = 0;
            while (off < size) {
                size_t n = std::min(CHUNK, size - off);
                if (!readable(base + off, n)) break;
                buf.resize(n + 8);
                memcpy(buf.data(), (void*)(base + off), n);
                size_t lim = n;
                for (size_t i = 0; i + 8 <= lim; i += 8) {
                    if (memcmp(buf.data() + i, &needle, 8) == 0) {
                        uintptr_t cand = base + off + i;
                        if (valid(cand)) return cand;
                    }
                }
                if (n < CHUNK) break;
                off += n;
            }
        }
        addr = base + size;
        if (size == 0) break;
    }
    return 0;
}
// ---- end helpers ----

static uintptr_t find_chest(uintptr_t di_klass) {
    if (!di_klass) { L("no di_klass"); return 0; }
    uintptr_t namep = rd<uintptr_t>(di_klass + Off::KLASS_NAME_PTR);
    L("namep=%llx", (unsigned long long)namep);
    if (!namep) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((LPCVOID)namep, &mbi, sizeof(mbi))) return 0;
    uintptr_t sbase = (uintptr_t)mbi.BaseAddress;
    size_t ssize = mbi.RegionSize;
    L("sbase=%llx ssize=%zx readable=%d", (unsigned long long)sbase, ssize, readable(sbase, ssize) ? 1 : 0);
    if (!ssize || ssize > 0x4000000 || !readable(sbase, ssize)) return 0;
    std::vector<char> sbuf(ssize);
    memcpy(sbuf.data(), (void*)sbase, ssize);
    const char* cn = Off::CHEST_CLASS_NAME;
    size_t cnl = strlen(cn) + 1;
    uintptr_t nameaddr = 0;
    for (size_t i = 0; i + cnl <= ssize; i++) {
        if (memcmp(&sbuf[i], cn, cnl) == 0) { nameaddr = sbase + i; break; }
    }
    L("nameaddr=%llx", (unsigned long long)nameaddr);
    if (!nameaddr) return 0;
    uintptr_t expected_vt = g_ga + Off::BASEINTERACTABLE_CANINTERACT_RVA;
    L("expected_vt=%llx", (unsigned long long)expected_vt);
    int hits = 0;
    uintptr_t K = scan_for_qword((uint64_t)nameaddr, [&](uintptr_t cand) -> bool {
        hits++;
        uintptr_t k = cand - 0x10;
        char ns[160];
        uintptr_t nsp = rd<uintptr_t>(k + Off::KLASS_NAMESPACE_PTR);
        bool okc = read_cstr(nsp, ns, sizeof(ns));
        uintptr_t vt = rd<uintptr_t>(k + Off::CHEST_VTABLE_CANINTERACT_PTR);
        if (hits < 12) L("  hit cand=%llx k=%llx nsp=%llx okc=%d ns='%s' vt=%llx match=%d",
            (unsigned long long)cand, (unsigned long long)k, (unsigned long long)nsp, okc ? 1 : 0,
            (okc && strlen(ns) < 100) ? ns : "<?>", (unsigned long long)vt, vt == expected_vt ? 1 : 0);
        if (!okc) return false;
        if (strcmp(ns, Off::CHEST_CLASS_NAMESPACE) != 0) return false;
        return vt == expected_vt;
    });
    L("total hits=%d K=%llx", hits, (unsigned long long)K);
    return K;
}

static DWORD WINAPI thr(LPVOID) {
    g_log = fopen("C:\\gitProjects\\Megabonk CHeats\\native\\probe2.log", "w");
    g_ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
    L("ga=%llx", (unsigned long long)g_ga);
    uintptr_t k = rd<uintptr_t>(g_ga + Off::SLOT_DETECT_INTERACTABLES);
    char nm[64]; read_cstr(rd<uintptr_t>(k + Off::KLASS_NAME_PTR), nm, sizeof(nm));
    L("slot klass=%llx name='%s'", (unsigned long long)k, nm);
    uintptr_t K = find_chest(k);
    L("RESULT K=%llx", (unsigned long long)K);
    fclose(g_log);
    return 0;
}
BOOL APIENTRY DllMain(HMODULE h, DWORD r, LPVOID) {
    if (r == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(h); HANDLE t = CreateThread(nullptr, 0, thr, nullptr, 0, nullptr); if (t) CloseHandle(t); }
    return TRUE;
}
