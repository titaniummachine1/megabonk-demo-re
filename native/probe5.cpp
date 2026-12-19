#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
static FILE* g_log = nullptr;
static void L(const char* fmt, ...) { if (!g_log) return; va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); fprintf(g_log, "\n"); fflush(g_log); va_end(ap); }
typedef void* (*ResolveFn)(const char*);
typedef float (*GetFloatFn)();
static DWORD WINAPI thr_x(LPVOID) {
    g_log = fopen("C:\\gitProjects\\Megabonk CHeats\\native\\probe5.log", "w");
    HMODULE ga = GetModuleHandleW(L"GameAssembly.dll");
    auto resolve = (ResolveFn)GetProcAddress(ga, "il2cpp_resolve_icall");
    L("resolve=%p", resolve);
    const char* names[] = {
        "UnityEngine.Time::get_timeScale",
        "UnityEngine.Time::get_timeScale()",
        "UnityEngine.Time::get_timeScale(System.Single)",
        "UnityEngine.Time::set_timeScale",
        "UnityEngine.Time::set_timeScale(System.Single)",
    };
    for (auto n : names) {
        void* p = resolve ? resolve(n) : nullptr;
        L("%s -> %p", n, p);
        if (p) {
            float v = ((GetFloatFn)p)();
            L("   call -> %.4f", v);
        }
    }
    fclose(g_log);
    return 0;
}
BOOL APIENTRY DllMain(HMODULE h, DWORD r, LPVOID) {
    if (r == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(h); HANDLE t = CreateThread(nullptr, 0, thr_x, nullptr, 0, nullptr); if (t) CloseHandle(t); }
    return TRUE;
}
