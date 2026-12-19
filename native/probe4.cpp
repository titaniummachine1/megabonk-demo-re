// probe4.cpp - validates il2cpp_* exports class lookup, OverlapSphere+GetComponent enumeration, distances.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdarg>
#include <vector>
#include <algorithm>
#include <string>
#include "MinHook.h"
#include "megabonk_offsets.h"

static FILE* g_log = nullptr;
static void L(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); fprintf(g_log, "\n"); fflush(g_log); va_end(ap);
}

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
static bool klass_name(uintptr_t klass, char* out, size_t maxlen) {
    if (!out || maxlen == 0) return false;
    out[0] = 0;
    if (!klass || !readable(klass + Off::KLASS_NAME_PTR, 8)) return false;
    return read_cstr(rd<uintptr_t>(klass + Off::KLASS_NAME_PTR), out, maxlen) && out[0];
}
static void rel(char* buf, size_t n, uintptr_t v) {
    if (v >= g_ga && v < g_ga + 0x4000000) snprintf(buf, n, "ga+0x%llx", (unsigned long long)(v - g_ga));
    else snprintf(buf, n, "0x%llx", (unsigned long long)v);
}
static const char* kname(uintptr_t k) {
    static char bufs[8][64]; static int idx = 0;
    char* b = bufs[idx++ & 7];
    if (!klass_name(k, b, 64)) strcpy(b, "?");
    return b;
}

// il2cpp exports
typedef void* (*DomainGetFn)();
typedef void* (*ThreadAttachFn)(void*);
typedef void* (*AssemblyOpenFn)(void*, const char*);
typedef void* (*AssemblyGetImageFn)(void*);
typedef void* (*ClassFromNameFn)(void*, const char*, const char*);

static uintptr_t g_pot = 0, g_banana = 0, g_magnet = 0, g_chest = 0, g_dp = 0;
static void* g_cs_image = nullptr;

static void* find_image(void* domain) {
    // il2cpp_domain_assembly_open + fallback via image_get_class_count scan of image names
    auto asmOpen = (AssemblyOpenFn)GetProcAddress((HMODULE)g_ga, "il2cpp_domain_assembly_open");
    auto asmImage = (AssemblyGetImageFn)GetProcAddress((HMODULE)g_ga, "il2cpp_assembly_get_image");
    if (asmOpen && asmImage) {
        void* as = asmOpen(domain, "Assembly-CSharp.dll");
        L("domain_assembly_open('Assembly-CSharp.dll') = %p", as);
        if (as) return asmImage(as);
        as = asmOpen(domain, "Assembly-CSharp");
        L("domain_assembly_open('Assembly-CSharp') = %p", as);
        if (as) return asmImage(as);
    }
    return nullptr;
}

static int g_calls = 0;
static bool g_did = false;
static void* g_di_target = nullptr;
static void (__fastcall* oDIUpdate)(void*, void*) = nullptr;

static void overlap_test(void* self) {
    typedef void* (__fastcall* GetTransformFn)(void*);
    typedef void (__fastcall* GetPosFn)(void*, void*, void*);
    typedef void* (__fastcall* OverlapFn)(void*, float, int, int);
    typedef void* (__fastcall* GetGameObjectFn)(void*);
    typedef void* (__fastcall* GetCompFn)(void*, void*);
    auto getTransform = (GetTransformFn)(g_ga + 0x1757580);
    auto getPos = (GetPosFn)(g_ga + 0x176EFF0);
    auto overlap = (OverlapFn)(g_ga + 0x17BF9B0);
    auto getGO = (GetGameObjectFn)(g_ga + 0x1757400);
    auto getComp = (GetCompFn)(g_ga + 0x4D3DD0);

    void* tr = getTransform(self);
    float pos[3] = { 0, 0, 0 };
    if (tr) getPos(pos, tr, nullptr);
    L("player pos = %.2f %.2f %.2f", pos[0], pos[1], pos[2]);
    uintptr_t cur = rd<uintptr_t>((uintptr_t)self + Off::DI_CURRENT_INTERACTABLE);
    L("currentInteractable=%llx class='%s'", (unsigned long long)cur, cur ? kname(rd<uintptr_t>(cur)) : "null");
    if (cur) {
        void* ctr = getTransform((void*)cur);
        float cp[3] = { 0, 0, 0 };
        if (ctr) getPos(cp, ctr, nullptr);
        float dx = cp[0]-pos[0], dy = cp[1]-pos[1], dz = cp[2]-pos[2];
        L("  cur pos = %.2f %.2f %.2f dist=%.2f", cp[0], cp[1], cp[2], sqrtf(dx*dx+dy*dy+dz*dz));
    }
    float radius = rd<float>((uintptr_t)self + Off::DI_RANGE);
    if (radius > 500.0f) radius = 500.0f;
    L("OverlapSphere r=%.1f mask=0x%x", radius, rd<uint32_t>((uintptr_t)self + Off::DI_LAYER_MASK));
    DWORD t0 = GetTickCount();
    void* arr = overlap(pos, radius, Off::EXPECTED_DI_MASK, 0);
    L("  -> arr=%p took %lu ms", arr, GetTickCount() - t0);
    if (!arr) return;
    int len = rd<int>((uintptr_t)arr + 0x18);
    L("  length=%d", len);
    uintptr_t mi = rd<uintptr_t>(g_ga + 0x2143510);
    int n_nonzero = 0, n_pot = 0, n_banana = 0, n_magnet = 0, n_chest = 0, n_other = 0;
    for (int i = 0; i < len; i++) {
        uintptr_t col = rd<uintptr_t>((uintptr_t)arr + 0x20 + i * 8);
        if (!col) continue;
        uintptr_t go = (uintptr_t)getGO((void*)col);
        if (!go) continue;
        uintptr_t comp = (uintptr_t)getComp((void*)go, (void*)mi);
        if (!comp) continue;
        n_nonzero++;
        uintptr_t k = rd<uintptr_t>(comp);
        if (k == g_pot) n_pot++;
        else if (k == g_banana) n_banana++;
        else if (k == g_magnet) n_magnet++;
        else if (k == g_chest) n_chest++;
        else {
            n_other++;
            if (n_other <= 10) L("  other[%d] comp=%llx class='%s' col='%s'", i, (unsigned long long)comp, kname(k), kname(rd<uintptr_t>(col)));
        }
    }
    L("  comps: nonzero=%d pot=%d banana=%d magnet=%d chest=%d other=%d", n_nonzero, n_pot, n_banana, n_magnet, n_chest, n_other);
}

static void __fastcall hkDIUpdate(void* self, void* method) {
    if (oDIUpdate) oDIUpdate(self, method);
    g_calls++;
    if (!g_did && g_calls >= 3) {
        g_did = true;
        L("--- overlap test at call %d ---", g_calls);
        overlap_test(self);
        L("--- done ---");
    }
    if (g_calls == 30) { MH_DisableHook(g_di_target); L("hook disabled"); }
}

static DWORD WINAPI thr(LPVOID) {
    g_log = fopen("C:\\gitProjects\\Megabonk CHeats\\native\\probe4.log", "w");
    g_ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
    L("ga=%llx", (unsigned long long)g_ga);
    auto domainGet = (DomainGetFn)GetProcAddress((HMODULE)g_ga, "il2cpp_domain_get");
    auto threadAttach = (ThreadAttachFn)GetProcAddress((HMODULE)g_ga, "il2cpp_thread_attach");
    auto fromName = (ClassFromNameFn)GetProcAddress((HMODULE)g_ga, "il2cpp_class_from_name");
    L("domainGet=%p threadAttach=%p fromName=%p", domainGet, threadAttach, fromName);
    void* dom = domainGet ? domainGet() : nullptr;
    L("domain=%p", dom);
    if (threadAttach && dom) threadAttach(dom);
    void* img = dom ? find_image(dom) : nullptr;
    L("Assembly-CSharp image=%p", img);
    if (img && fromName) {
        DWORD t0 = GetTickCount();
        g_pot = (uintptr_t)fromName(img, "Assets.Scripts.Inventory__Items__Pickups.Interactables", "InteractablePot");
        g_banana = (uintptr_t)fromName(img, "", "InteractableBananarang");
        g_magnet = (uintptr_t)fromName(img, "", "InteractableShrineMagnet");
        g_chest = (uintptr_t)fromName(img, "Assets.Scripts.Inventory__Items__Pickups.Chests", "InteractableChest");
        g_dp = (uintptr_t)fromName(img, "", "DetectPickups");
        L("lookup took %lu ms", GetTickCount() - t0);
    }
    struct { const char* nm; uintptr_t k; } cls[] = {
        {"pot", g_pot}, {"banana", g_banana}, {"magnet", g_magnet}, {"chest", g_chest}, {"DetectPickups", g_dp}
    };
    for (auto& c : cls) {
        if (!c.k) { L("%s: NOT FOUND", c.nm); continue; }
        char b0[64], b1[64];
        rel(b0, sizeof(b0), rd<uintptr_t>(c.k + 0x178));
        rel(b1, sizeof(b1), rd<uintptr_t>(c.k + 0x1A8));
        L("%s K=%llx name='%s' +178=%s +1a8=%s", c.nm, (unsigned long long)c.k, kname(c.k), b0, b1);
    }
    if (MH_Initialize() != MH_OK) { L("MH init failed"); fclose(g_log); return 0; }
    g_di_target = (void*)(g_ga + 0x35F240);
    MH_STATUS st = MH_CreateHook(g_di_target, (void*)&hkDIUpdate, (void**)&oDIUpdate);
    L("MH_CreateHook -> %d", (int)st);
    if (st == MH_OK) { MH_EnableHook(g_di_target); L("hook enabled"); }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE h, DWORD r, LPVOID) {
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        HANDLE t = CreateThread(nullptr, 0, thr, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
