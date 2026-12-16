// proxy_wind.inc - loading: winmm.dll proxy + in-memory wind-distance patch.
//
// The game imports WINMM.dll, so Windows loads this DLL (shipped as winmm.dll next to ff7rebirth_.exe) before the
// game's entry point runs. Every winmm export is a one-instruction stub (winmm_proxy.asm) that jumps through
// g_winmmFn into the real System32\winmm.dll. The game exe on disk is never modified.
#include "winmm_proxy.inc"
// windpatch_data.inc (one cave per game build) is included by FoliageBend.cpp, before the build table

extern "C" void* g_winmmFn[WINMM_EXPORTS] = {};
static uint32_t WinmmUnresolved() { return 0; }   // for an export this Windows version lacks (never called by the game)

static void InitWinmmProxy() {
    wchar_t path[MAX_PATH]; UINT n = GetSystemDirectoryW(path, MAX_PATH);
    HMODULE real = nullptr;
    if (n && n < MAX_PATH - 16) { wcscat_s(path, L"\\winmm.dll"); real = LoadLibraryW(path); }
    for (int i = 0; i < WINMM_EXPORTS; ++i) {
        FARPROC p = real ? GetProcAddress(real, WINMM_TABLE[i].name ? WINMM_TABLE[i].name : MAKEINTRESOURCEA(WINMM_TABLE[i].ordinal)) : nullptr;
        g_winmmFn[i] = p ? reinterpret_cast<void*>(p) : reinterpret_cast<void*>(&WinmmUnresolved);
    }
}

// ---------------------------------------------------------------- game wind distance
// The cave (built by patch_wind.py, see tools/gen_windpatch.py) runs where plant records are uploaded to the GPU and
// clamps each record's AnimationDecayRatio to 1 / (meters * 100), so the game's own wind animation keeps playing out
// to at least `meters` from the camera. 0 = never fades.
static uint8_t* g_windCave = nullptr;
static float g_windReachApplied = -1.f;
static int g_gameSwayApplied = -1;
// The cave compares each record's AnimationDecayRatio with the limit (cmp eax, imm32 at +132; jle +0x10 at +137) and
// writes the limit when it is larger (mov [rdx+8Ch], imm32 at +139). game_sway=0 turns the jle into two nops and the
// limit into 1e6: every record then fades its sway out within 0.001 mm of the camera, i.e. the baked sway is gone.
static constexpr uint32_t WP_JLE_OFF = 137;

static bool WriteCode(uint8_t* dst, const void* src, size_t n) {
    DWORD old;
    if (!VirtualProtect(dst, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(dst, src, n);
    VirtualProtect(dst, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), dst, n);
    return true;
}

static uint32_t WindLimitBits(float meters) {
    float lim = meters <= 0.f ? 0.f : 1.f / (meters * 100.f);
    uint32_t b; memcpy(&b, &lim, 4); return b;
}

static void LogWindReach(float m) {
    if (m <= 0.f) Log("game wind reach: never fades");
    else Log("game wind reach: %.0f m", m);
}

// Live change from the ini (affects plants as their data is uploaded; an area reload applies it everywhere).
static void SetWindReach(float meters, bool sway = true) {
    if (meters < 0.f) meters = 0.f;
    if (!g_windCave || (meters == g_windReachApplied && (sway ? 1 : 0) == g_gameSwayApplied)) return;
    if (g_windCave[WP_JLE_OFF] != 0x7E && g_windCave[WP_JLE_OFF] != 0x90) { Log("game_sway: unexpected code in the wind patch, setting ignored"); sway = true; }
    uint32_t b = sway ? WindLimitBits(meters) : 0x49742400u;   // 1e6f
    for (uint32_t o : WP_LIMIT_OFF) WriteCode(g_windCave + o, &b, 4);
    const uint8_t jle[2] = { 0x7E, 0x10 }, nops[2] = { 0x90, 0x90 };
    WriteCode(g_windCave + WP_JLE_OFF, sway ? jle : nops, 2);
    g_windReachApplied = meters; g_gameSwayApplied = sway ? 1 : 0;
    if (sway) LogWindReach(meters); else Log("game's own plant sway: off (procedural wind only)");
}

// Called from DllMain, before the game's entry point. `base` is the game exe image.
static void ApplyWindPatch(uintptr_t base, float meters) {
    if (meters < 0.f) meters = 0.f;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const WindPatch& wp = *g_build->wind;
    uint8_t* hook = reinterpret_cast<uint8_t*>(base + wp.hookRva);
    uint8_t* cave = reinterpret_cast<uint8_t*>(base + wp.caveRva);
    uint8_t jmp[sizeof(wp.hookOrig)];
    jmp[0] = 0xE9;
    int32_t rel = static_cast<int32_t>(reinterpret_cast<intptr_t>(cave) - (reinterpret_cast<intptr_t>(hook) + 5));
    memcpy(jmp + 1, &rel, 4); memset(jmp + 5, 0x90, sizeof(jmp) - 5);

    // An earlier test build used an installer that patched the exe on disk: its entry point runs a stub that loads
    // FinalFoliage.dll. Switch that stub off for this session so the mod can't run twice (it becomes a plain jump to
    // the real entry point).
    if (g_build->v10stub && nt->OptionalHeader.AddressOfEntryPoint == WP_V10_STUB_RVA) {
        uint8_t* stub = reinterpret_cast<uint8_t*>(base + WP_V10_STUB_RVA);
        uint8_t j[5] = { 0xE9 };
        int32_t r = static_cast<int32_t>(static_cast<intptr_t>(base + WP_ENTRY_RVA) - (reinterpret_cast<intptr_t>(stub) + 5));
        memcpy(j + 1, &r, 4);
        if (WriteCode(stub, j, sizeof(j)))
            Log("note: ff7rebirth_.exe still has the patch from an earlier Final Foliage installer. It is switched off for this "
                "session; to restore the original exe, use Steam > Properties > Installed Files > Verify integrity.");
    }

    if (memcmp(hook, wp.hookOrig, sizeof(wp.hookOrig)) == 0) {          // unmodified exe: the cave must be empty padding
        for (size_t i = 0; i < sizeof(wp.cave); ++i)
            if (cave[i]) { Log("wind distance: code cave in use by something else - not changed"); return; }
    } else if (memcmp(hook, jmp, sizeof(jmp)) != 0) {                      // neither original nor the old installer's patch
        Log("wind distance: unexpected code at the hook (another mod?) - not changed");
        return;
    }
    uint8_t buf[sizeof(wp.cave)];
    memcpy(buf, wp.cave, sizeof(buf));
    uint32_t b = WindLimitBits(meters);
    for (uint32_t o : WP_LIMIT_OFF) memcpy(buf + o, &b, 4);
    if (!WriteCode(cave, buf, sizeof(buf)) || !WriteCode(hook, jmp, sizeof(jmp))) { Log("wind distance: VirtualProtect failed - not changed"); return; }
    g_windCave = cave; g_windReachApplied = meters;
    LogWindReach(meters);
}
