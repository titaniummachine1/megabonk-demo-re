// probe7.cpp - read-only: player layer, enemy layer(s), player collision mask, nearby collider layer histogram.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <vector>
#include <algorithm>
#include "megabonk_offsets.h"

static FILE* g_log = nullptr;
static void L(const char* fmt, ...) { if (!g_log) return; va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); fprintf(g_log, "\n"); fflush(g_log); va_end(ap); }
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
template <typename T> static inline T rd(uintptr_t a) { T v{}; if (readable(a, sizeof(T))) memcpy(&v, (void*)a, sizeof(T)); return v; }
static bool read_cstr(uintptr_t p, char* out, size_t maxlen) {
    if (!out || maxlen == 0) return false;
    out[0] = 0; if (!p) return false;
    for (size_t i = 0; i + 1 < maxlen; i++) { if (!readable(p + i, 1)) break; char c = *(char*)(p + i); out[i] = c; if (!c) return true; }
    out[maxlen - 1] = 0; return out[0] != 0;
}
static bool klass_name(uintptr_t klass, char* out, size_t maxlen) {
    if (!out || maxlen == 0) return false; out[0] = 0;
    if (!klass || !readable(klass + Off::KLASS_NAME_PTR, 8)) return false;
    return read_cstr(rd<uintptr_t>(klass + Off::KLASS_NAME_PTR), out, maxlen) && out[0];
}
static const char* kname(uintptr_t k) {
    static char bufs[8][64]; static int idx = 0; char* b = bufs[idx++ & 7];
    if (!klass_name(k, b, 64)) strcpy(b, "?"); return b;
}
typedef void* (*DomainGetFn)();
typedef void* (*ThreadAttachFn)(void*);
typedef void* (*AssemblyOpenFn)(void*, const char*);
typedef void* (*AssemblyGetImageFn)(void*);
typedef void* (*ClassFromNameFn)(void*, const char*, const char*);

static uintptr_t get_go(uintptr_t comp) { typedef void* (__fastcall* F)(void*); return (uintptr_t)((F)(g_ga + 0x1757400))((void*)comp); }
static int get_layer(uintptr_t go) { typedef int (__fastcall* F)(void*); return (int)((F)(g_ga + 0x18175C160))((void*)go); }

static void dump_dict(uintptr_t dict, const char* tag) {
    if (!dict) { L("%s dict=0", tag); return; }
    char kn[64]; klass_name(rd<uintptr_t>(dict), kn, sizeof(kn));
    int count = rd<int>(dict + 0x20);
    uintptr_t entries = rd<uintptr_t>(dict + 0x18);
    L("%s dict=%llx klass=%s count=%d entries=%llx", tag, (unsigned long long)dict, kn, count, (unsigned long long)entries);
    if (!entries || count <= 0 || count > 100000) return;
    uintptr_t data = entries + 0x20;
    int printed = 0;
    for (int i = 0; i < count && printed < 6; i++) {
        uintptr_t val = rd<uintptr_t>(data + (size_t)i * 0x18 + 0x10);
        if (!val) continue;
        uintptr_t k = rd<uintptr_t>(val);
        char nm[64]; klass_name(k, nm, sizeof(nm));
        if (strcmp(nm, "Enemy") == 0) {
            uintptr_t go = get_go(val);
            int layer = go ? get_layer(go) : -1;
            L("   entry[%d] enemy=%llx go=%llx layer=%d", i, (unsigned long long)val, (unsigned long long)go, layer);
            printed++;
        }
    }
}

static DWORD WINAPI thr(LPVOID) {
    g_log = fopen("C:\\gitProjects\\Megabonk CHeats\\native\\probe7.log", "w");
    g_ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
    auto domainGet = (DomainGetFn)GetProcAddress((HMODULE)g_ga, "il2cpp_domain_get");
    auto threadAttach = (ThreadAttachFn)GetProcAddress((HMODULE)g_ga, "il2cpp_thread_attach");
    auto asmOpen = (AssemblyOpenFn)GetProcAddress((HMODULE)g_ga, "il2cpp_domain_assembly_open");
    auto asmImage = (AssemblyGetImageFn)GetProcAddress((HMODULE)g_ga, "il2cpp_assembly_get_image");
    auto fromName = (ClassFromNameFn)GetProcAddress((HMODULE)g_ga, "il2cpp_class_from_name");
    void* dom = domainGet ? domainGet() : nullptr;
    if (threadAttach && dom) threadAttach(dom);
    void* img = nullptr;
    if (dom && asmOpen && asmImage) { void* as = asmOpen(dom, "Assembly-CSharp.dll"); if (as) img = asmImage(as); }
    L("ga=%llx dom=%p img=%p", (unsigned long long)g_ga, dom, img);
    if (!img || !fromName) { fclose(g_log); return 0; }

    // Player layer
    uintptr_t pm = (uintptr_t)fromName(img, "", "PlayerMovement");
    uintptr_t pm_static = rd<uintptr_t>(pm + Off::KLASS_STATIC_FIELDS);
    uintptr_t pm_inst = rd<uintptr_t>(pm_static + Off::PM_STATIC_INSTANCE);
    uintptr_t pm_go = pm_inst ? get_go(pm_inst) : 0;
    int player_layer = pm_go ? get_layer(pm_go) : -1;
    int col_mask = pm_inst ? rd<int>(pm_inst + 0x40) : 0;
    L("PlayerMovement klass=%llx inst=%llx go=%llx layer=%d collisionMask(+0x40)=0x%x", (unsigned long long)pm, (unsigned long long)pm_inst, (unsigned long long)pm_go, player_layer, col_mask);

    // EnemyManager
    uintptr_t em = (uintptr_t)fromName(img, "Assets.Scripts.Managers", "EnemyManager");
    uintptr_t em_static = rd<uintptr_t>(em + Off::KLASS_STATIC_FIELDS);
    uintptr_t em_inst = rd<uintptr_t>(em_static + 0x8);
    L("EnemyManager klass=%llx static=%llx inst=%llx num=%d max=%d", (unsigned long long)em, (unsigned long long)em_static, (unsigned long long)em_inst,
      em_inst ? rd<int>(em_inst + 0x48) : -1, rd<int>(em_static + 4));
    if (em_inst) {
        for (int off = 0x18; off <= 0x40; off += 8) {
            uintptr_t p = rd<uintptr_t>(em_inst + off);
            if (!p) continue;
            char nm[64]; klass_name(rd<uintptr_t>(p), nm, sizeof(nm));
            if (strstr(nm, "Dictionary")) { char tag[32]; snprintf(tag, sizeof(tag), "em+0x%x", off); dump_dict(p, tag); }
        }
    }
    // Nearby collider layer histogram using OverlapSphere(radius 12, all layers)
    uintptr_t dpklass = (uintptr_t)fromName(img, "", "DetectPickups");
    (void)dpklass;
    fclose(g_log);
    return 0;
}
BOOL APIENTRY DllMain(HMODULE h, DWORD r, LPVOID) {
    if (r == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(h); HANDLE t = CreateThread(nullptr, 0, thr, nullptr, 0, nullptr); if (t) CloseHandle(t); }
    return TRUE;
}
