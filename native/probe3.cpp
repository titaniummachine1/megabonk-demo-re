// probe3.cpp - read-only live diagnostics for pot auto-break / chest filter / OverlapSphere ABI.
// Hooks DetectInteractables::Update via MinHook briefly, logs to probe3.log, never mutates game state.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <vector>
#include <algorithm>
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
                for (size_t i = 0; i + 8 <= n; i += 8) {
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
static uintptr_t find_class_by_name(uintptr_t di_klass, const char* class_name, const char* expected_ns) {
    if (!di_klass) return 0;
    uintptr_t namep = rd<uintptr_t>(di_klass + Off::KLASS_NAME_PTR);
    if (!namep) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((LPCVOID)namep, &mbi, sizeof(mbi))) return 0;
    uintptr_t sbase = (uintptr_t)mbi.BaseAddress;
    size_t ssize = mbi.RegionSize;
    if (!ssize || ssize > 0x4000000 || !readable(sbase, ssize)) return 0;
    std::vector<char> sbuf(ssize);
    memcpy(sbuf.data(), (void*)sbase, ssize);
    size_t cnl = strlen(class_name) + 1;
    uintptr_t nameaddr = 0;
    for (size_t i = 0; i + cnl <= ssize; i++) {
        if (memcmp(&sbuf[i], class_name, cnl) == 0) { nameaddr = sbase + i; break; }
    }
    if (!nameaddr) return 0;
    uintptr_t ptr_addr = scan_for_qword((uint64_t)nameaddr, [&](uintptr_t cand) -> bool {
        uintptr_t k = cand - 0x10;
        if (rd<uintptr_t>(k + Off::KLASS_NAME_PTR) != nameaddr) return false;
        uintptr_t nsp = rd<uintptr_t>(k + Off::KLASS_NAMESPACE_PTR);
        if (expected_ns) {
            char ns[160];
            if (!read_cstr(nsp, ns, sizeof(ns))) return false;
            if (strcmp(ns, expected_ns) != 0) return false;
        }
        return true;
    });
    if (!ptr_addr) return 0;
    return ptr_addr - 0x10;
}

static uintptr_t g_pot_klass = 0;
static uintptr_t g_chest_klass = 0;
static int g_calls = 0;
static char g_last_cur[80] = "";
static bool g_did_test = false;
static void* g_di_target = nullptr;
static void (__fastcall* oDIUpdate)(void*, void*) = nullptr;

static const char* relstr(uintptr_t v) {
    static char buf[64];
    if (v >= g_ga && v < g_ga + 0x4000000) snprintf(buf, sizeof(buf), "ga+0x%llx", (unsigned long long)(v - g_ga));
    else snprintf(buf, sizeof(buf), "0x%llx", (unsigned long long)v);
    return buf;
}

static void run_overlap_test(void* self) {
    // player pos from DetectInteractables transform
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
    L("transform=%p", tr);
    if (!tr) return;
    float pos[3] = { 0, 0, 0 };
    getPos(pos, tr, nullptr);
    L("player pos = %.2f %.2f %.2f", pos[0], pos[1], pos[2]);

    uintptr_t mi_slot = g_ga + 0x2143510;
    uintptr_t mi = rd<uintptr_t>(mi_slot);
    L("GetComponent<BaseInteractable> slot @%llx raw=%llx (%s)", (unsigned long long)mi_slot, (unsigned long long)mi, relstr(mi));
    if (mi < 0x10000) {
        typedef void (__fastcall* ResolveFn)(void*);
        ((ResolveFn)(g_ga + 0x1BAA40))((void*)mi_slot);
        mi = rd<uintptr_t>(mi_slot);
        L("  after resolve: raw=%llx (%s)", (unsigned long long)mi, relstr(mi));
    }
    if (!mi || mi < 0x10000) { L("no GetComponent MI, skip overlap test"); return; }

    float radius = 15.0f;
    void* arr = overlap(pos, radius, 0x1200, 0);
    L("OverlapSphere(r=%.1f, mask=0x1200, q=0) -> array %p", radius, arr);
    if (!arr) return;
    int len = rd<int>((uintptr_t)arr + 0x18);
    L("  array length=%d klass=%p", len, (void*)rd<uintptr_t>((uintptr_t)arr));
    int shown = 0;
    for (int i = 0; i < len && shown < 40; i++) {
        uintptr_t col = rd<uintptr_t>((uintptr_t)arr + 0x20 + i * 8);
        if (!col) continue;
        char cnm[64] = "?"; klass_name(rd<uintptr_t>(col), cnm, sizeof(cnm));
        uintptr_t go = (uintptr_t)getGO((void*)col);
        if (!go) { L("  [%d] col=%llx (%s) no gameObject", i, (unsigned long long)col, cnm); continue; }
        uintptr_t comp = (uintptr_t)getComp((void*)go, (void*)mi);
        char knm[64] = "?"; if (comp) klass_name(rd<uintptr_t>(comp), knm, sizeof(knm));
        L("  [%d] col=%llx (%s) go=%llx comp=%llx class='%s' isPot=%d", i,
          (unsigned long long)col, cnm, (unsigned long long)go, (unsigned long long)comp, knm,
          (comp && rd<uintptr_t>(comp) == g_pot_klass) ? 1 : 0);
        shown++;
    }
}

static void __fastcall hkDIUpdate(void* self, void* method) {
    if (oDIUpdate) oDIUpdate(self, method);
    g_calls++;
    uintptr_t cur = rd<uintptr_t>((uintptr_t)self + Off::DI_CURRENT_INTERACTABLE);
    char nm[80] = "null";
    if (cur) {
        uintptr_t k = rd<uintptr_t>(cur);
        if (!klass_name(k, nm, sizeof(nm))) strcpy(nm, "?");
    }
    if (strcmp(nm, g_last_cur) != 0 && g_calls <= 200) {
        L("call %d: currentInteractable=%llx class='%s' cached=%llx", g_calls, (unsigned long long)cur, nm,
          (unsigned long long)(cur ? rd<uintptr_t>(cur + 0x10) : 0));
        strncpy(g_last_cur, nm, sizeof(g_last_cur) - 1);
    }
    if (!g_did_test && g_calls >= 5) {
        g_did_test = true;
        L("--- overlap test at call %d ---", g_calls);
        run_overlap_test(self);
        L("--- overlap test done ---");
    }
    if (g_calls == 120) {
        MH_DisableHook(g_di_target);
        L("hook disabled after %d calls", g_calls);
    }
}

static DWORD WINAPI thr(LPVOID) {
    g_log = fopen("C:\\gitProjects\\Megabonk CHeats\\native\\probe3.log", "w");
    g_ga = (uintptr_t)GetModuleHandleW(L"GameAssembly.dll");
    L("ga=%llx", (unsigned long long)g_ga);
    uintptr_t di_k = rd<uintptr_t>(g_ga + Off::SLOT_DETECT_INTERACTABLES);
    char nm[64] = "?";
    klass_name(di_k, nm, sizeof(nm));
    L("DI klass=%llx name='%s'", (unsigned long long)di_k, nm);

    g_pot_klass = find_class_by_name(di_k, "InteractablePot", "Assets.Scripts.Inventory__Items__Pickups.Interactables");
    L("InteractablePot K=%llx", (unsigned long long)g_pot_klass);
    if (g_pot_klass) {
        L("  slots: +178=%s +180=%s +1a8=%s +1b0=%s", relstr(rd<uintptr_t>(g_pot_klass + 0x178)),
          relstr(rd<uintptr_t>(g_pot_klass + 0x180)), relstr(rd<uintptr_t>(g_pot_klass + 0x1A8)),
          relstr(rd<uintptr_t>(g_pot_klass + 0x1B0)));
    }
    g_chest_klass = find_class_by_name(di_k, Off::CHEST_CLASS_NAME, Off::CHEST_CLASS_NAMESPACE);
    L("InteractableChest K=%llx", (unsigned long long)g_chest_klass);
    if (g_chest_klass) {
        L("  slots: +178=%s +1a8=%s +1b0=%s", relstr(rd<uintptr_t>(g_chest_klass + 0x178)),
          relstr(rd<uintptr_t>(g_chest_klass + 0x1A8)), relstr(rd<uintptr_t>(g_chest_klass + 0x1B0)));
    }
    uint8_t cav[16];
    if (readable(g_ga + Off::CHEST_FILTER_CODE_CAVE_RVA, 16)) {
        memcpy(cav, (void*)(g_ga + Off::CHEST_FILTER_CODE_CAVE_RVA), 16);
        int cc = 0; for (int i = 0; i < 16; i++) if (cav[i] == 0xCC) cc++;
        L("chest cave bytes CC=%d/16 first=%02x %02x", cc, cav[0], cav[1]);
    }
    uintptr_t mislot = rd<uintptr_t>(g_ga + 0x2143510);
    L("slot 0x2143510 raw=%llx", (unsigned long long)mislot);

    if (MH_Initialize() != MH_OK) { L("MH_Initialize failed"); fclose(g_log); return 0; }
    g_di_target = (void*)(g_ga + 0x35F240);
    MH_STATUS st = MH_CreateHook(g_di_target, (void*)&hkDIUpdate, (void**)&oDIUpdate);
    L("MH_CreateHook DIUpdate -> %d", (int)st);
    if (st == MH_OK) {
        MH_EnableHook(g_di_target);
        L("hook enabled, waiting for in-run Update calls...");
    }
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
