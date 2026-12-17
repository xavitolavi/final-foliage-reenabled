// ---------------------------------------------------------------- per-material foliage classes (milestone 4)
// Each MassiveEnvironment render data (a "block") lists one coverage (alpha-mask) texture per material. Materials are
// classified by that texture's name using FinalFoliage.ini (flowers / grass patches / leafy patches / bushes / ...).
// Blocks near the camera get a slot in a 96-dword table (4 bits per material) that FillView copies into View regs
// 221..244, with per-class gains in View regs 103..106. The groups uniform buffers (RenderDataPositions[i].w, unused
// padding) receive slot+1 for each block, matched by bounds centre. Patched mesh shaders read slot + material id
// (meshlet word.y >> 20) and scale the bend by the class gain; class 0 (rigid) never bends.
// Only unused float4x4 View matrices are safe (FogContext arrays at 221+ are indexed dynamically -> broke sun light).
static constexpr int VIEW_REG_GAINS = 123, VIEW_REG_TABLE_A = 103, VIEW_REG_TABLE_B = 146, TABLE_A_DWORDS = 48, TABLE_DWORDS = 80, MAX_CLASSES = 16;
static constexpr int MAX_RD = 2048, MAX_MATS = 128, MAX_SNAP = 256;
static constexpr float SLOT_RANGE = 9000.f, SLOT_RANGE_OUT = 10500.f;   // cm from camera to block bounds
static constexpr ULONGLONG SLOT_QUARANTINE_MS = 3000;

// ---- configuration (FinalFoliage.ini, reloaded when it changes)
struct ClassCfg {
    char name[48]; float gain; bool part; char match[1024];
    // touch effects
    int sound; float soundVol, radius; char vfx[200]; float vfxScale, vfxHeight, vfxChance;
    bool hasColor; float colMin[4], colMax[4];      // optional leaf colour range for the effect
    float leafSize, leafRate, leafLife, leafSpread; // optional effect user parameters (negative = untouched)
};
// defaults for the touch effects of the stock classes (used when the ini has no such keys)
static const struct { int sound; float vol, radius; const char* vfx; float scale, height, chance; } CLASS_FX_DEFAULT[6] = {
    { 0, 0.f, 0.f, "", 1.f, 0.f, 0.f },
    { 1, 0.385f, 35.f, "/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01", 0.9f, 15.f, 0.7f },     // flowers
    { 2, 0.08f, 90.f, "/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01", 0.4f, 10.f, 0.6f }, // grass patches
    { 2, 0.15f, 70.f, "/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01", 0.48f, 10.f, 0.6f },      // leafy patches
    { 3, 1.f, 120.f, "/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01", 1.15f, 40.f, 0.8f },      // bushes
    { 1, 0.5f, 60.f, "/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01", 0.4f, 10.f, 0.5f }, // other
};
static int g_fxSounds = 1, g_fxVfx = 1;
static char g_dryMatch[256] = "Dry,Dead,Dusty,Buffel";
static char g_dryVfx[200] = "/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Sand_01"; static float g_fxVolume = 0.7f, g_fxMaxVfxPerSec = 6.f, g_fxRange = 2500.f, g_fxMinSpeed = 40.f;
static ClassCfg g_cls[MAX_CLASSES]; static int g_nCls = 0;          // index = class id (0 = rigid)
static char g_exclude[512] = "";
static char g_still[512] = "";          // [global] still: keep the class (sounds, leaf bursts) but never bend or sway in the wind
static float g_recoveryMs = 1000.f, g_charStrength = 0.85f, g_trailStrength = 1.f;
static float g_windStrength = 0.15f, g_windSpeed = 1.f, g_windDirDeg = 45.f, g_windFadeStart = 6500.f, g_windFadeEnd = 8000.f;
static FILETIME g_iniTime = {};
static std::atomic<int> g_cfgGen{0};

static const char* DEFAULT_INI =
"; Final Foliage Reenabled - settings. Save this file while the game runs to apply changes.\n"
"; Every foliage material is classified by the name of its coverage (alpha mask) texture, e.g. T_Flower_01A_A.\n"
"; The first class whose 'match' list contains part of that name wins (case-insensitive). Names that contain an\n"
"; 'exclude' entry, opaque materials (rocks, trunks) and unmatched names stay rigid.\n"
"; Names that contain a 'still' entry keep their class's sounds and leaf bursts but never bend or move in the mod's\n"
"; wind (e.g. flat flower beds). FinalFoliage_classes.txt lists every texture; FinalFoliage.log names each plant\n"
"; texture the first time a character brushes it, so walking through a plant tells you its name.\n"
"; gain scales how far that class bends (1.0 = full, 0 = off). Save the file while the game runs to apply it.\n"
"; mode=lean tilts each plant as a whole around its centre (good for single flowers and bushes); mode=shear leans the\n"
"; plant the same way but bends it from the ground by height, so wide patches don't rock like a plate.\n"
"; recovery_ms: how long plants take to spring back after a character passes (0 = instantly).\n"
"; character_strength: how hard characters push plants when they walk into them (0..1).\n"
"; trail_strength: how bent plants stay right behind a character while they recover (0..1).\n"
"; debug_log=1 writes periodic statistics to FinalFoliage.log (for troubleshooting).\n"
"\n"
"[global]\n"
"exclude=Wall,Pot,Vase,Deco_,Decal,Bouquet,Wreath\n"
"still=T_Flower_Kalm_\n"
"recovery_ms=1000\n"
"character_strength=0.85\n"
"trail_strength=1.0\n"
"debug_log=0\n"
"\n"
"; Touch effects: a rustle sound and a small particle burst when a character walks into a plant.\n"
"; sounds / vfx: 1 = on, 0 = off. volume 0..1. range_m: no effects further than this from the camera.\n"
"; max_vfx_per_second limits particle bursts when running through dense patches. min_speed: cm/s a character must move.\n"
"; Per class: sound = small | medium | large | none, sound_volume 0..1, touch_radius_cm = how close counts as a touch,\n"
"; vfx = game effect path (or none), vfx_scale, vfx_height_cm = spawn height above the plant base, vfx_chance 0..1.\n"
"[effects]\n"
"sounds=1\n"
"vfx=1\n"
"volume=0.7\n"
"range_m=25\n"
"max_vfx_per_second=6\n"
"min_speed=40\n"
"; Dry grass and dead plants (texture name contains a dry_match word) use dry_vfx instead of their class's vfx.\n"
"dry_match=Dry,Dead,Dusty,Buffel\n"
"dry_vfx=/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Sand_01\n"
"\n"
"; game_wind_reach_m: how far from the camera the game's own plant wind keeps playing (the unmodded game stops it at\n"
";   2.5 m; 0 = never stops). A change applies to plants as they load; reload the area to apply it everywhere.\n"
"; game_sway: 1 = plants keep the game's own sway animation (with the wind below on top), 0 = switch it off so every\n"
";   plant moves only with the wind below and all of them look alike. Reload the area to apply it everywhere.\n"
"; Procedural wind for every plant (scaled by each class's gain):\n"
"; strength 0..1 (0 = off), speed = how fast it gusts, direction in degrees, faded out between fade_start_m and fade_end_m.\n"
"[wind]\n"
"game_wind_reach_m=80\n"
"game_sway=1\n"
"strength=0.15\n"
"speed=1.0\n"
"direction=45\n"
"fade_start_m=65\n"
"fade_end_m=80\n"
"\n"
"[class1]\n"
"name=flowers\n"
"gain=0.93\n"
"mode=lean\n"
"match=T_Flower_,Dandelion,ButterCup,Viola,WildFlower,Harujion,Allamanda,Hydrangea,Gentiana,BerryFlower,Jasmine,Lysimachia,Calystegia,Akatsumekusa\n"
"sound=small\n"
"sound_volume=0.385\n"
"touch_radius_cm=35\n"
"vfx=/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01\n"
"vfx_scale=0.9\n"
"vfx_height_cm=15\n"
"vfx_chance=0.7\n"
"\n"
"[class2]\n"
"name=grass patches\n"
"gain=0.7\n"
"mode=shear\n"
"match=GroundCover_Grass,T_Grass_,Reed,Wheat,Susuki,DryGrass,BuffelGrass,DryPlant,DryDead,DustyDead\n"
"sound=medium\n"
"sound_volume=0.08\n"
"touch_radius_cm=90\n"
"vfx=/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01\n"
"vfx_scale=0.4\n"
"vfx_height_cm=10\n"
"vfx_chance=0.6\n"
"\n"
"[class3]\n"
"name=leafy ground-cover patches\n"
"gain=2\n"
"mode=shear\n"
"match=BlackBerry,VariousGreenLeaf,TropicalWideLeaf,Fern,BladeLeaf,Dichondra,Clover,Hosta,Ginger,MugWort,Heliotropium,AcaciaYoung\n"
"sound=medium\n"
"sound_volume=0.15\n"
"touch_radius_cm=70\n"
"vfx=/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01\n"
"vfx_scale=0.48\n"
"vfx_height_cm=10\n"
"vfx_chance=0.6\n"
"\n"
"[class4]\n"
"name=bushes\n"
"gain=0.75\n"
"mode=lean\n"
"match=T_Shrub_,T_Bush_\n"
"sound=large\n"
"sound_volume=1\n"
"touch_radius_cm=120\n"
"vfx=/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01\n"
"vfx_scale=1.15\n"
"vfx_height_cm=40\n"
"vfx_chance=0.8\n"
"\n"
"[class5]\n"
"name=other ground cover\n"
"gain=0.8\n"
"mode=shear\n"
"match=T_GroundCover_\n"
"sound=small\n"
"sound_volume=0.5\n"
"touch_radius_cm=60\n"
"vfx=/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Grass_01\n"
"vfx_scale=0.4\n"
"vfx_height_cm=10\n"
"vfx_chance=0.5\n";

static void IniPath(wchar_t* out, const wchar_t* file) {
    GetModuleFileNameW(g_module, out, MAX_PATH);
    wchar_t* slash = wcsrchr(out, L'\\'); if (slash) wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - out), file);
}

static void Trim(char* s) {
    char* b = s; while (*b == ' ' || *b == '\t') ++b;
    memmove(s, b, strlen(b) + 1);
    size_t n = strlen(s); while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
}

// returns true when the configuration was (re)loaded
static bool LoadConfig() {
    wchar_t path[MAX_PATH]; IniPath(path, L"FinalFoliage.ini");
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fa)) {
        FILE* f = _wfopen(path, L"w"); if (f) { fputs(DEFAULT_INI, f); fclose(f); }
        if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fa)) return false;
    }
    if (CompareFileTime(&fa.ftLastWriteTime, &g_iniTime) == 0 && g_nCls) return false;
    FILE* f = _wfopen(path, L"r"); if (!f) return false;
    g_iniTime = fa.ftLastWriteTime;
    ClassCfg cls[MAX_CLASSES] = {}; int ncls = 1; char excl[512] = "", still[512] = ""; bool haveStill = false; float rec = 1000.f, chs = 0.85f, trs = 1.f;
    strcpy(cls[0].name, "rigid");
    float wst = 0.15f, wsp = 1.f, wdir = 45.f, wf0 = 65.f, wf1 = 80.f, wreach = 80.f; int gsway = 1;
    for (int k = 0; k < MAX_CLASSES; ++k) {   // touch-effect defaults per stock class
        cls[k].hasColor = false; for (int j = 0; j < 4; ++j) cls[k].colMin[j] = cls[k].colMax[j] = 1.f;
        cls[k].leafSize = cls[k].leafRate = cls[k].leafLife = cls[k].leafSpread = -1.f;
        const auto& d = CLASS_FX_DEFAULT[k < 6 ? k : 0];
        cls[k].sound = d.sound; cls[k].soundVol = d.vol; cls[k].radius = d.radius > 0.f ? d.radius : 60.f;
        strncpy(cls[k].vfx, d.vfx, sizeof(cls[k].vfx) - 1); cls[k].vfxScale = d.scale; cls[k].vfxHeight = d.height; cls[k].vfxChance = d.chance;
    }
    int esnd = 1, evfx = 1; char dryM[256] = "Dry,Dead,Dusty,Buffel", dryV[200] = "/Game/Effect/Character/Property/VE0009_Chocobo/Particle/FX_VE0009_FootStep_Sand_01"; float evol = 0.7f, erange = 25.f, emax = 6.f, emin = 40.f;
    char line[1200]; int sec = -1;   // -1 none, 0 global, n class n, 100 wind, 101 effects
    while (fgets(line, sizeof(line), f)) {
        Trim(line);
        if (!line[0] || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            if (_strnicmp(line, "[global]", 8) == 0) sec = 0;
            else if (_strnicmp(line, "[wind]", 6) == 0) sec = 100;
            else if (_strnicmp(line, "[effects]", 9) == 0) sec = 101;
            else if (_strnicmp(line, "[class", 6) == 0) { int k = atoi(line + 6); sec = (k >= 1 && k < MAX_CLASSES) ? k : -1; if (sec > 0) { cls[sec].gain = 1.f; if (sec >= ncls) ncls = sec + 1; } }
            else sec = -1;
            continue;
        }
        char* eq = strchr(line, '='); if (!eq) continue;
        *eq = 0; char* key = line; char* val = eq + 1; Trim(key); Trim(val);
        if (sec == 0) {
            if (!_stricmp(key, "exclude")) strncpy(excl, val, sizeof(excl) - 1);
            else if (!_stricmp(key, "still")) { strncpy(still, val, sizeof(still) - 1); haveStill = true; }
            else if (!_stricmp(key, "recovery_ms")) rec = (float)atof(val);
            else if (!_stricmp(key, "character_strength")) chs = (float)atof(val);
            else if (!_stricmp(key, "trail_strength")) trs = (float)atof(val);
            else if (!_stricmp(key, "debug_log")) g_debugLog = atoi(val);
        } else if (sec == 100) {
            if (!_stricmp(key, "strength")) wst = (float)atof(val);
            else if (!_stricmp(key, "speed")) wsp = (float)atof(val);
            else if (!_stricmp(key, "direction")) wdir = (float)atof(val);
            else if (!_stricmp(key, "fade_start_m")) wf0 = (float)atof(val);
            else if (!_stricmp(key, "fade_end_m")) wf1 = (float)atof(val);
            else if (!_stricmp(key, "game_wind_reach_m")) wreach = (float)atof(val);
            else if (!_stricmp(key, "game_sway")) gsway = atoi(val);
        } else if (sec == 101) {
            if (!_stricmp(key, "sounds")) esnd = atoi(val);
            else if (!_stricmp(key, "vfx")) evfx = atoi(val);
            else if (!_stricmp(key, "volume")) evol = (float)atof(val);
            else if (!_stricmp(key, "range_m")) erange = (float)atof(val);
            else if (!_stricmp(key, "max_vfx_per_second")) emax = (float)atof(val);
            else if (!_stricmp(key, "min_speed")) emin = (float)atof(val);
            else if (!_stricmp(key, "dry_match")) { strncpy(dryM, val, sizeof(dryM) - 1); dryM[sizeof(dryM) - 1] = 0; }
            else if (!_stricmp(key, "dry_vfx")) { if (!_stricmp(val, "none")) dryV[0] = 0; else { strncpy(dryV, val, sizeof(dryV) - 1); dryV[sizeof(dryV) - 1] = 0; } }
        } else if (sec > 0 && sec < MAX_CLASSES) {
            if (!_stricmp(key, "name")) strncpy(cls[sec].name, val, sizeof(cls[sec].name) - 1);
            else if (!_stricmp(key, "gain")) cls[sec].gain = (float)atof(val);
            else if (!_stricmp(key, "mode")) cls[sec].part = !_stricmp(val, "shear") || !_stricmp(val, "part");
            else if (!_stricmp(key, "match")) strncpy(cls[sec].match, val, sizeof(cls[sec].match) - 1);
            else if (!_stricmp(key, "sound")) cls[sec].sound = !_stricmp(val, "small") ? 1 : !_stricmp(val, "medium") ? 2 : !_stricmp(val, "large") ? 3 : 0;
            else if (!_stricmp(key, "sound_volume")) cls[sec].soundVol = (float)atof(val);
            else if (!_stricmp(key, "touch_radius_cm")) cls[sec].radius = (float)atof(val);
            else if (!_stricmp(key, "vfx")) { if (!_stricmp(val, "none")) cls[sec].vfx[0] = 0; else strncpy(cls[sec].vfx, val, sizeof(cls[sec].vfx) - 1); }
            else if (!_stricmp(key, "vfx_scale")) cls[sec].vfxScale = (float)atof(val);
            else if (!_stricmp(key, "vfx_height_cm")) cls[sec].vfxHeight = (float)atof(val);
            else if (!_stricmp(key, "vfx_chance")) cls[sec].vfxChance = (float)atof(val);
            else if (!_stricmp(key, "vfx_leaf_size")) cls[sec].leafSize = (float)atof(val);
            else if (!_stricmp(key, "vfx_leaf_count")) cls[sec].leafRate = (float)atof(val);
            else if (!_stricmp(key, "vfx_leaf_life")) cls[sec].leafLife = (float)atof(val);
            else if (!_stricmp(key, "vfx_spread")) cls[sec].leafSpread = (float)atof(val);
            else if (!_stricmp(key, "vfx_color_min") || !_stricmp(key, "vfx_color_max")) {
                float c[3] = { 1, 1, 1 }; int got = sscanf(val, "%f , %f , %f", &c[0], &c[1], &c[2]);
                if (got == 3) { float* d = !_stricmp(key, "vfx_color_min") ? cls[sec].colMin : cls[sec].colMax; d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; d[3] = 1.f; cls[sec].hasColor = true; }
            }
        }
    }
    fclose(f);
    if (!haveStill) {   // an ini from before 1.2.1: add the key with its default (Kalm's flat flower beds)
        strcpy(still, "T_Flower_Kalm_");
        WritePrivateProfileStringW(L"global", L"still", L"T_Flower_Kalm_", path);
        if (GetFileAttributesExW(path, GetFileExInfoStandard, &fa)) g_iniTime = fa.ftLastWriteTime;   // no reload for our own write
    }
    memcpy(g_cls, cls, sizeof(cls)); g_nCls = ncls; strcpy(g_exclude, excl); strcpy(g_still, still);
    g_recoveryMs = rec < 0.f ? 0.f : (rec > 5000.f ? 5000.f : rec);
    g_charStrength = chs < 0.f ? 0.f : (chs > 1.f ? 1.f : chs);
    g_windStrength = wst < 0.f ? 0.f : (wst > 1.f ? 1.f : wst);
    g_windSpeed = wsp < 0.f ? 0.f : (wsp > 10.f ? 10.f : wsp);
    g_windDirDeg = wdir;
    g_windFadeStart = (wf0 < 0.f ? 0.f : wf0) * 100.f;
    g_windFadeEnd = (wf1 * 100.f > g_windFadeStart + 100.f) ? wf1 * 100.f : g_windFadeStart + 100.f;
    g_trailStrength = trs < 0.f ? 0.f : (trs > 1.f ? 1.f : trs);
    strcpy(g_dryMatch, dryM); strcpy(g_dryVfx, dryV);
    g_fxSounds = esnd; g_fxVfx = evfx; g_fxVolume = evol < 0.f ? 0.f : (evol > 1.f ? 1.f : evol);
    g_fxRange = (erange < 1.f ? 1.f : erange) * 100.f; g_fxMaxVfxPerSec = emax < 0.f ? 0.f : emax; g_fxMinSpeed = emin < 0.f ? 0.f : emin;
    g_cfgGen.fetch_add(1);
    SetWindReach(wreach, gsway != 0);
    Log("config loaded: %d classes, recovery %.0f ms, character strength %.2f, trail strength %.2f; wind %.2f speed %.2f dir %.0f fade %.0f-%.0f m",
        ncls - 1, g_recoveryMs, g_charStrength, g_trailStrength, g_windStrength, g_windSpeed, g_windDirDeg, g_windFadeStart / 100.f, g_windFadeEnd / 100.f);
    Log("touch effects: sounds %d vfx %d volume %.2f range %.0f m, max %.0f bursts/s, min speed %.0f cm/s", g_fxSounds, g_fxVfx, g_fxVolume, g_fxRange / 100.f, g_fxMaxVfxPerSec, g_fxMinSpeed);
    static const char* SN[4] = { "none", "small", "medium", "large" };
    for (int k = 1; k < ncls; ++k) if (cls[k].match[0]) {
        const char* vn = cls[k].vfx[0] ? strrchr(cls[k].vfx, '/') : nullptr;
        Log("  class %d '%s' gain %.2f mode %s | sound %s x%.2f radius %.0f cm | vfx %s x%.2f at %.0f cm, chance %.2f", k, cls[k].name, cls[k].gain,
            cls[k].part ? "shear" : "lean", SN[cls[k].sound & 3], cls[k].soundVol, cls[k].radius, vn ? vn + 1 : "none", cls[k].vfxScale, cls[k].vfxHeight, cls[k].vfxChance);
    }
    return true;
}

static bool ListHas(const char* list, const char* name) {   // comma-separated substrings, case-insensitive
    char lname[256]; size_t n = strlen(name); if (n >= sizeof(lname)) n = sizeof(lname) - 1;
    for (size_t i = 0; i < n; ++i) lname[i] = (char)tolower((unsigned char)name[i]); lname[n] = 0;
    const char* p = list;
    while (*p) {
        const char* e = strchr(p, ','); size_t len = e ? (size_t)(e - p) : strlen(p);
        char tok[128]; size_t k = 0;
        for (size_t i = 0; i < len && k < sizeof(tok) - 1; ++i) if (p[i] != ' ') tok[k++] = (char)tolower((unsigned char)p[i]);
        tok[k] = 0;
        if (k && strstr(lname, tok)) return true;
        if (!e) break; p = e + 1;
    }
    return false;
}

static int ClassifyName(const char* name) {
    if (!name[0] || strstr(name, "FFFFFFFF") || strstr(name, "000000FF")) return 0;
    if (g_exclude[0] && ListHas(g_exclude, name)) return 0;
    for (int k = 1; k < g_nCls; ++k) if (g_cls[k].match[0] && ListHas(g_cls[k].match, name)) return k;
    return 0;
}

// ---- render-data cache and slot allocation (scanner thread)
struct RdInfo {
    uintptr_t rd; float c[3]; int nMat; uint8_t cls[MAX_MATS]; uint8_t dry[MAX_MATS]; uint8_t still[MAX_MATS]; bool plant;
    int slot, len;            // table dword range, slot = -1 when none
    ULONGLONG seen; int gen;
    bool cpTried;             // checked for the CPU plant copy (layout search)
};
static RdInfo g_rds[MAX_RD]; static int g_nRds = 0;
static ULONGLONG g_dwFreedAt[TABLE_DWORDS];      // 0 = never used; quarantine after free
static bool g_dwUsed[TABLE_DWORDS];
static uint32_t g_table[TABLE_DWORDS];

struct FoliageSnap { uint32_t table[TABLE_DWORDS]; float gains[MAX_CLASSES]; int n; float c[MAX_SNAP][3]; uint32_t slot1[MAX_SNAP]; };
static FoliageSnap g_fsnap[2]; static std::atomic<int> g_fsnapFront{0};
static std::atomic<int> g_fsnapReady{0};
static float g_camPos[3]; static SRWLOCK g_camLock = SRWLOCK_INIT;
static uintptr_t g_meCompClass = 0;
static std::atomic<uint32_t> g_groupsTagged{0}, g_groupsEntries{0};
static float g_gsamp[2][3][3]; static int g_gsampN[2];   // a few groups-buffer positions, for the log when nothing gets tagged

// ---- MassiveEnvironment object layout (Square Enix classes, not reflected)
// Offsets measured on game 1.0.0.5. The first loaded component checks them (any build); a value that doesn't look right
// is searched for nearby, and the result is logged, so another game build adapts if its classes moved.
static int OFF_ME_RDS = 0x288;       // component: TArray<render data*>
static int OFF_RD_COV = 0x38;        // render data: TArray<UTexture*> coverage textures (one per material)
static int OFF_RD_BOUNDS = 0x60;     // render data: float min[3], max[3]
static int OFF_RD_CP = 0x6D0, OFF_RD_CPCOUNT = 0x88, OFF_RD_HASH = 0x80;   // CPU copy of the plants (32-byte entries)
static int g_rdLayout = 0;           // 0 = not checked yet, 1 = usable, -1 = not found (foliage classes off)
static bool g_cpLayoutOk = true;     // touch effects need the CPU plant copy
static bool PlausibleCP(const uint8_t* e, const float ext[3]);

static bool BoundsAt(uintptr_t rd, int off, float b[6]) {
    if (!RdBytes(rd + off, b, 24)) return false;
    for (int i = 0; i < 6; ++i) if (!std::isfinite(b[i]) || fabsf(b[i]) > 1e8f) return false;
    float ext = 0;
    for (int i = 0; i < 3; ++i) { if (b[i] > b[i + 3] || b[i + 3] - b[i] > 1e6f) return false; ext += b[i + 3] - b[i]; }
    return ext > 1.f;
}
// coverage textures: a TArray with one entry per material; entries may be empty (materials without coverage).
// Returns how many of the first 16 entries are coverage-like textures (name ends in "_A"), -1 if it isn't such a list.
static int CovAt(uintptr_t rd, int off) {
    uintptr_t arr = 0; int32_t n = 0, mx = 0;
    if (!Rd(rd + off, arr) || !Rd(rd + off + 8, n) || !Rd(rd + off + 12, mx) || n < 0 || n > mx || mx > 4096) return -1;
    if (n == 0) return 0;                  // empty list (plant group without coverage textures)
    if (!arr || (arr & 7)) return -1;
    char nm[160], cn[96]; uintptr_t tex = 0; int alpha = 0;
    for (int m = 0; m < n && m < 16; ++m) {
        if (!Rd(arr + 8 * m, tex)) return -1;
        if (!tex) continue;
        if (!ObjName(tex, nm, sizeof(nm))) return -1;
        ClassName(tex, cn, sizeof(cn)); if (!strstr(cn, "Texture")) return -1;
        size_t l = strlen(nm); if (l > 2 && !strcmp(nm + l - 2, "_A")) ++alpha;
    }
    return alpha;
}
// CPU plant copy: pointer at cpOff to 32-byte entries (material, position relative to the block centre, rotation).
// The first 16 entries must look like plants.
static bool CpAt(uintptr_t rd, int cpOff, const float b[6]) {
    uintptr_t cp = 0;
    if (!Rd(rd + cpOff, cp) || !cp || (cp & 3)) return false;
    float ext[3] = { (b[3] - b[0]) * 0.5f, (b[4] - b[1]) * 0.5f, (b[5] - b[2]) * 0.5f };
    int ok = 0; uint8_t e[32];
    for (int i = 0; i < 16; ++i) if (RdBytes(cp + 32ull * i, e, 32) && PlausibleCP(e, ext)) ++ok;
    return ok >= 12;
}
// the plant count at cntOff for that copy: every entry up to the count must look like a plant (97%); returns the
// count, 0 if the field can't be it
static int CpCountAt(uintptr_t rd, int cpOff, int cntOff, const float b[6]) {
    uintptr_t cp = 0; int32_t n = 0;
    if (!Rd(rd + cpOff, cp) || !Rd(rd + cntOff, n) || !cp || n <= 0 || n > 200000) return 0;
    float ext[3] = { (b[3] - b[0]) * 0.5f, (b[4] - b[1]) * 0.5f, (b[5] - b[2]) * 0.5f };
    std::vector<uint8_t> buf((size_t)n * 32);
    if (!RdBytes(cp, buf.data(), buf.size())) return 0;
    int ok = 0; for (int i = 0; i < n; ++i) ok += PlausibleCP(buf.data() + 32ull * i, ext);
    return ok * 100 >= n * 97 ? n : 0;
}
// plant data list of a component: TArray of render-data pointers whose bounds (at boundsOff) all look right
static bool RdsAt(uintptr_t comp, int off, int boundsOff, uintptr_t* rds, int& nOut) {
    uintptr_t arr = 0; int32_t n = 0, mx = 0;
    if (!Rd(comp + off, arr) || !Rd(comp + off + 8, n) || !Rd(comp + off + 12, mx) || !arr || (arr & 7) || n <= 0 || n > mx || mx > 4096) return false;
    nOut = 0; float b[6];
    for (int k = 0; k < n && nOut < 4; ++k) {
        uintptr_t rd = 0; if (!Rd(arr + 8 * k, rd) || !rd || (rd & 7)) return false;
        if (!BoundsAt(rd, boundsOff, b)) return false;
        rds[nOut++] = rd;
    }
    return nOut > 0;
}
// CPU plant copy: the pointer whose first entries look like plants in every given group, and its count field (of the
// int fields that fit every group, the one covering the most plants; a smaller field, e.g. a flag that is 1, fits too)
// motion-vector timing, for the log: views written, views with no previous-frame time (paused / jump), views whose
// previous time the old order-based guess got wrong, game time going backwards between views, longest frame time
static std::atomic<uint32_t> g_mvViews{0}, g_mvStill{0}, g_mvGuessOff{0}, g_mvBack{0}, g_mvMaxDt{0}, g_mvMaxOff{0};
static bool g_cpPending = false;     // not found in the first component's groups yet: RefreshFoliage keeps trying plant groups
static bool DetectCp(const uintptr_t* rds, int n, long long* plantsOut) {
    float b[6];
    auto allCp = [&](int co) { for (int i = 0; i < n; ++i) if (!BoundsAt(rds[i], OFF_RD_BOUNDS, b) || !CpAt(rds[i], co, b)) return false; return true; };
    int co = allCp(OFF_RD_CP) ? OFF_RD_CP : -1;
    for (int o = 0x400; o <= 0xA00 && co < 0; o += 8) if (allCp(o)) co = o;
    int cn = -1; long long bestTotal = 0;
    if (co >= 0) for (int no = 0x40; no <= 0x200; no += 4) {
        long long total = 0;
        for (int i = 0; i < n; ++i) { if (!BoundsAt(rds[i], OFF_RD_BOUNDS, b)) { total = 0; break; } int c = CpCountAt(rds[i], co, no, b); if (!c) { total = 0; break; } total += c; }
        if (total > bestTotal || (total == bestTotal && total && no == OFF_RD_CPCOUNT)) { bestTotal = total; cn = no; }
    }
    if (co < 0 || cn < 0) return false;
    OFF_RD_CP = co; OFF_RD_CPCOUNT = cn;
    // the change hash sits just before the count in 1.0.0.5; where that would be inside the bounds, watch the count only
    OFF_RD_HASH = cn - 8;
    if (OFF_RD_HASH + 4 > OFF_RD_BOUNDS && OFF_RD_HASH < OFF_RD_BOUNDS + 24) OFF_RD_HASH = OFF_RD_CPCOUNT;
    if (plantsOut) *plantsOut = bestTotal;
    return true;
}

// returns false while this component can't tell (no render datas yet)
static bool DetectRdLayout(uintptr_t comp) {
    static bool seeded = false;
    if (!seeded) {   // the offsets this game build is expected to use
        seeded = true;
        if (g_build->meRds) OFF_ME_RDS = g_build->meRds;
        if (g_build->rdCp) OFF_RD_CP = g_build->rdCp;
    }
    uintptr_t rds[4]; int n = 0;
    const int d0 = OFF_ME_RDS, d1 = OFF_RD_COV, d2 = OFF_RD_BOUNDS, d3 = OFF_RD_CP, d4 = OFF_RD_CPCOUNT;
    { uintptr_t arr = 0; int32_t cnt = 0; Rd(comp + OFF_ME_RDS, arr); Rd(comp + OFF_ME_RDS + 8, cnt); if (!arr || cnt <= 0) {
        // an empty array at the known offset is normal for a component still streaming in; only search once the
        // known offset has looked empty on a few components
        static int empties = 0; if (++empties < 50) return false; } }
    if (!RdsAt(comp, OFF_ME_RDS, OFF_RD_BOUNDS, rds, n)) {
        int found = -1, fb = OFF_RD_BOUNDS;
        for (int off = 0x100; off <= 0x800 && found < 0; off += 8) if (RdsAt(comp, off, fb, rds, n)) found = off;
        for (int bo = 0x08; bo <= 0x400 && found < 0; bo += 4) {    // bounds moved too: search both
            if (bo == OFF_RD_BOUNDS) continue;
            for (int off = 0x100; off <= 0x800 && found < 0; off += 8) if (RdsAt(comp, off, bo, rds, n)) { found = off; fb = bo; }
        }
        if (found < 0) {
            // not a component with plant groups at all? let a few more components try before giving up
            static int misses = 0; if (++misses < 20) return false;
            Log("foliage layout: plant data list not found in the MassiveEnvironment component - plant classes off"); g_rdLayout = -1; return true;
        }
        OFF_ME_RDS = found; OFF_RD_BOUNDS = fb;
    }
    auto allCov = [&](int off) { int a = 0; for (int i = 0; i < n; ++i) { int c = CovAt(rds[i], off); if (c < 0) return -1; a += c; } return a; };
    if (allCov(OFF_RD_COV) < 0) {   // search: the texture list whose names look most like coverage (alpha) textures
        for (int i = 0; i < n; ++i) {   // what the known offset holds, for the log
            uintptr_t arr = 0, tex = 0; int32_t cnt = 0, mx = 0; char nm[160] = "", cn[96] = "";
            Rd(rds[i] + OFF_RD_COV, arr); Rd(rds[i] + OFF_RD_COV + 8, cnt); Rd(rds[i] + OFF_RD_COV + 12, mx);
            if (arr && cnt > 0 && Rd(arr, tex) && tex) { ObjName(tex, nm, sizeof(nm)); ClassName(tex, cn, sizeof(cn)); }
            Log("foliage layout: group %d at +0x%X: array %p, %d of %d, first %p '%s' (%s), result %d", i, OFF_RD_COV, (void*)arr, cnt, mx, (void*)tex, nm, cn, CovAt(rds[i], OFF_RD_COV));
        }
        int f = -1, best = 0;
        for (int off = 0x08; off <= 0x400; off += 8) { int c = allCov(off); if (c > best) { best = c; f = off; } }
        if (f < 0) { Log("foliage layout: coverage textures not found - plant classes off"); g_rdLayout = -1; return true; }
        OFF_RD_COV = f;
    }
    long long plants = 0;
    bool cpOk = DetectCp(rds, n, &plants);
    if (!cpOk) { g_cpLayoutOk = false; g_cpPending = true; Log("foliage layout: CPU plant copy not in these groups - checking plant groups as they load (touch sounds and effects wait for it)"); }
    bool same = d0 == OFF_ME_RDS && d1 == OFF_RD_COV && d2 == OFF_RD_BOUNDS && d3 == OFF_RD_CP && d4 == OFF_RD_CPCOUNT;
    Log("foliage layout (%d plant groups checked): list +0x%X, textures +0x%X, bounds +0x%X%s", n, OFF_ME_RDS, OFF_RD_COV, OFF_RD_BOUNDS,
        same || !cpOk ? " (as expected)" : " (differs from the expected layout)");
    g_rdLayout = 1;
    return true;
}

// what a plant group holds around the expected CPU-copy fields, for the log when the copy isn't found
static void DumpCp(uintptr_t rd) {
    float b[6]; if (!BoundsAt(rd, OFF_RD_BOUNDS, b)) return;
    float ext[3] = { (b[3] - b[0]) * 0.5f, (b[4] - b[1]) * 0.5f, (b[5] - b[2]) * 0.5f };
    int32_t ints[16] = {}; RdBytes(rd + 0x70, ints, sizeof(ints));
    Log("  plant group %p: extent (%.0f %.0f %.0f), ints at +0x70: %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d", (void*)rd, ext[0], ext[1], ext[2],
        ints[0], ints[1], ints[2], ints[3], ints[4], ints[5], ints[6], ints[7], ints[8], ints[9], ints[10], ints[11], ints[12], ints[13], ints[14], ints[15]);
    int shown = 0;
    for (int o = 0x400; o <= 0xA00 && shown < 6; o += 8) {      // pointers whose first entries have plausible positions
        uintptr_t cp = 0; if (!Rd(rd + o, cp) || !cp || (cp & 3)) continue;
        uint8_t e[64]; if (!RdBytes(cp, e, 64)) continue;
        int pos = 0, quat = 0;
        for (int i = 0; i < 16; ++i) { uint8_t x[32]; if (!RdBytes(cp + 32ull * i, x, 32)) break; const float* p = (const float*)(x + 4);
            bool ok = true; for (int a = 0; a < 3; ++a) if (!std::isfinite(p[a]) || fabsf(p[a]) > ext[a] * 1.2f + 200.f) ok = false;
            pos += ok; quat += PlausibleCP(x, ext); }
        if (pos < 8) continue;
        ++shown;
        char hx[200]; int L = 0; for (int i = 0; i < 64 && L < 190; ++i) L += snprintf(hx + L, sizeof(hx) - L, "%02X%s", e[i], (i & 3) == 3 ? " " : "");
        Log("    +0x%X -> %p: %d/16 positions plausible, %d/16 full check; first entries %s", o, (void*)cp, pos, quat, hx);
    }
    if (!shown) Log("    no pointer in +0x400..+0xA00 leads to plausible plant positions");
}

static void ClassifyRd(RdInfo& r) {
    uintptr_t covArr = 0; int32_t nCov = 0;
    Rd(r.rd + OFF_RD_COV, covArr); Rd(r.rd + OFF_RD_COV + 8, nCov);
    if (nCov < 0 || nCov > MAX_MATS || !covArr) nCov = 0;
    r.nMat = nCov; r.plant = false; memset(r.cls, 0, sizeof(r.cls)); memset(r.still, 0, sizeof(r.still));
    char nm[160];
    for (int m = 0; m < nCov; ++m) {
        uintptr_t tex = 0; nm[0] = 0;
        if (Rd(covArr + 8 * m, tex) && tex) ObjName(tex, nm, sizeof(nm));
        r.cls[m] = (uint8_t)ClassifyName(nm);
        r.dry[m] = (nm[0] && g_dryMatch[0] && ListHas(g_dryMatch, nm)) ? 1 : 0;
        r.still[m] = (r.cls[m] && g_still[0] && ListHas(g_still, nm)) ? 1 : 0;
        if (r.cls[m]) r.plant = true;
    }
    r.gen = g_cfgGen.load();
}

static bool RdBounds(uintptr_t rd, float c[3], float mn[3], float mx[3]) {
    float b[6]; if (!RdBytes(rd + OFF_RD_BOUNDS, b, sizeof(b))) return false;
    for (int i = 0; i < 6; ++i) if (!std::isfinite(b[i]) || fabsf(b[i]) > 1e8f) return false;
    for (int i = 0; i < 3; ++i) { mn[i] = b[i]; mx[i] = b[i + 3]; c[i] = (b[i] + b[i + 3]) * 0.5f; }
    return true;
}

static void FreeSlot(RdInfo& r, ULONGLONG now) {
    if (r.slot < 0) return;
    for (int d = r.slot; d < r.slot + r.len; ++d) { g_dwUsed[d] = false; g_dwFreedAt[d] = now; }
    r.slot = -1; r.len = 0;
}

static bool AllocSlot(RdInfo& r, ULONGLONG now) {
    int len = (r.nMat + 7) / 8; if (len <= 0 || len > TABLE_DWORDS) return false;
    for (int s = 0; s + len <= TABLE_DWORDS; ++s) {
        bool ok = true;
        for (int d = s; d < s + len; ++d) if (g_dwUsed[d] || (g_dwFreedAt[d] && now - g_dwFreedAt[d] < SLOT_QUARANTINE_MS)) { ok = false; s = d; break; }
        if (!ok) continue;
        for (int d = s; d < s + len; ++d) {
            uint32_t w = 0;
            for (int k = 0; k < 8; ++k) { int m = (d - s) * 8 + k; if (m < r.nMat && !r.still[m]) w |= (uint32_t)(r.cls[m] & 15) << (4 * k); }   // still: class 0 for the shader
            g_table[d] = w; g_dwUsed[d] = true;
        }
        r.slot = s; r.len = len;
        return true;
    }
    return false;
}

static void WriteClassDump() {
    wchar_t path[MAX_PATH]; IniPath(path, L"FinalFoliage_classes.txt");
    FILE* f = _wfopen(path, L"w"); if (!f) return;
    fprintf(f, "Coverage textures of loaded foliage and the class each one got (see FinalFoliage.ini)\n\n");
    // distinct names, grouped by class
    static char names[4096][96]; static uint8_t ncls[4096]; int nn = 0;
    char nm[160];
    for (int i = 0; i < g_nRds; ++i) {
        uintptr_t covArr = 0; int32_t nCov = 0;
        Rd(g_rds[i].rd + OFF_RD_COV, covArr); Rd(g_rds[i].rd + OFF_RD_COV + 8, nCov);
        for (int m = 0; m < nCov && m < MAX_MATS; ++m) {
            uintptr_t tex = 0; nm[0] = 0;
            if (!Rd(covArr + 8 * m, tex) || !tex || !ObjName(tex, nm, sizeof(nm))) continue;
            bool dup = false; for (int k = 0; k < nn; ++k) if (!strcmp(names[k], nm)) { dup = true; break; }
            if (dup || nn >= 4096) continue;
            strncpy(names[nn], nm, 95); names[nn][95] = 0; ncls[nn] = (uint8_t)ClassifyName(nm); ++nn;
        }
    }
    for (int k = 0; k < g_nCls; ++k) {
        int cnt = 0; for (int j = 0; j < nn; ++j) if (ncls[j] == k) ++cnt;
        fprintf(f, "[%d] %s (gain %.2f): %d textures\n", k, g_cls[k].name, k ? g_cls[k].gain : 0.f, cnt);
        for (int j = 0; j < nn; ++j) if (ncls[j] == k) fprintf(f, "    %s%s\n", names[j], (k && g_still[0] && ListHas(g_still, names[j])) ? "   (still)" : "");
        fputc('\n', f);
    }
    fclose(f);
}

static void FindMeComponentClass() {
    if (g_meCompClass || !g_nameBlocks) return;
    uintptr_t arr = g_base + RVA_GUObjectArray + 0x10, chunks; int32_t num;
    if (!Rd(arr, chunks) || !Rd(arr + 0x14, num) || !chunks) return;
    char cn[128];
    for (int32_t i = 0; i < num; ++i) {
        uintptr_t chunk, obj, cls;
        if (!Rd(chunks + 8 * (i / 65536), chunk) || !chunk) continue;
        if (!Rd(chunk + 24 * (i % 65536), obj) || !obj || !Rd(obj + OFF_UObject_Class, cls) || !cls) continue;
        if (ObjName(cls, cn, sizeof(cn)) && !strcmp(cn, "MassiveEnvironmentComponent")) { g_meCompClass = cls; Log("MassiveEnvironmentComponent class %p", (void*)cls); return; }
    }
}

static ULONGLONG g_lastClassDump = 0;
static void RefreshFoliage(bool verbose) {
    if (!g_nameBlocks && !FindNamePool()) return;
    bool reloaded = LoadConfig();
    FindMeComponentClass();
    if (!g_meCompClass) return;
    ULONGLONG now = GetTickCount64();
    if (reloaded) {      // reclassify everything, drop all slots
        for (int i = 0; i < g_nRds; ++i) FreeSlot(g_rds[i], now);
        g_nRds = 0;
    }
    float cam[3]; AcquireSRWLockShared(&g_camLock); memcpy(cam, g_camPos, 12); ReleaseSRWLockShared(&g_camLock);
    // walk components -> render datas
    uintptr_t arr = g_base + RVA_GUObjectArray + 0x10, chunks; int32_t num;
    if (!Rd(arr, chunks) || !Rd(arr + 0x14, num) || !chunks) return;
    int comps = 0, newRds = 0;
    for (int32_t i = 0; i < num; ++i) {
        uintptr_t chunk, obj, cls; int32_t flags;
        if (!Rd(chunks + 8 * (i / 65536), chunk) || !chunk) continue;
        if (!Rd(chunk + 24 * (i % 65536), obj) || !obj || !Rd(obj + OFF_UObject_Class, cls) || cls != g_meCompClass) continue;
        if (!Rd(obj + OFF_UObject_Flags, flags) || (flags & (RF_ClassDefaultObject | RF_ArchetypeObject))) continue;
        ++comps;
        if (g_rdLayout == 0 && !DetectRdLayout(obj)) continue;
        if (g_rdLayout < 0) return;
        uintptr_t rdArr; int32_t nrd;
        if (!Rd(obj + OFF_ME_RDS, rdArr) || !Rd(obj + OFF_ME_RDS + 8, nrd) || nrd <= 0 || nrd > 4096) continue;
        for (int k = 0; k < nrd; ++k) {
            uintptr_t rd; if (!Rd(rdArr + 8 * k, rd) || !rd) continue;
            float c[3], mn[3], mx[3]; if (!RdBounds(rd, c, mn, mx)) continue;
            int j = 0; while (j < g_nRds && g_rds[j].rd != rd) ++j;
            if (j < g_nRds && memcmp(g_rds[j].c, c, 12) != 0) { FreeSlot(g_rds[j], now); g_rds[j] = g_rds[--g_nRds]; j = g_nRds; }   // memory reused
            if (j == g_nRds) {
                if (g_nRds >= MAX_RD) continue;
                RdInfo& r = g_rds[g_nRds++]; memset(&r, 0, sizeof(r));
                r.rd = rd; memcpy(r.c, c, 12); r.slot = -1; ClassifyRd(r); ++newRds;
            }
            RdInfo& r = g_rds[j];
            r.seen = now;
            // distance from the camera to the block's bounds
            float d2 = 0.f; for (int a = 0; a < 3; ++a) { float e = cam[a] < mn[a] ? mn[a] - cam[a] : (cam[a] > mx[a] ? cam[a] - mx[a] : 0.f); d2 += e * e; }
            float d = sqrtf(d2);
            if (!r.plant) continue;
            if (r.slot < 0 && d < SLOT_RANGE) AllocSlot(r, now);
            else if (r.slot >= 0 && d > SLOT_RANGE_OUT) FreeSlot(r, now);
        }
    }
    // CPU plant copy not found in the first groups: try plant groups (one with plant textures) as they stream in
    if (g_cpPending) {
        static int tries = 0, dumps = 0;
        for (int i = 0; i < g_nRds && g_cpPending; ++i) {
            if (!g_rds[i].plant || g_rds[i].seen != now || g_rds[i].cpTried) continue;
            uintptr_t one = g_rds[i].rd; long long pl = 0;
            g_rds[i].cpTried = true;
            if (DetectCp(&one, 1, &pl)) {
                g_cpPending = false; g_cpLayoutOk = true;
                Log("foliage layout: CPU plant copy at +0x%X / count +0x%X, hash +0x%X (%lld plants in the group that matched, %d tried first)", OFF_RD_CP, OFF_RD_CPCOUNT, OFF_RD_HASH, pl, tries);
                break;
            }
            ++tries;
            if (dumps < 3) { ++dumps; Log("foliage layout: CPU plant copy not found in plant group %d:", tries); DumpCp(one); }
            if (tries >= 200) { g_cpPending = false; Log("foliage layout: CPU plant copy not found in %d plant groups - touch sounds and effects off", tries); }
        }
    }
    // forget render datas that disappeared
    for (int i = 0; i < g_nRds; ) {
        if (g_rds[i].seen != now) { FreeSlot(g_rds[i], now); g_rds[i] = g_rds[--g_nRds]; } else ++i;
    }
    // publish
    int back = 1 - g_fsnapFront.load();
    FoliageSnap& s = g_fsnap[back];
    memcpy(s.table, g_table, sizeof(s.table));
    for (int k = 0; k < MAX_CLASSES; ++k) {     // the shader reads |gain|; a negative value selects part mode
        float g = (k > 0 && k < g_nCls) ? fabsf(g_cls[k].gain) : 0.f;
        s.gains[k] = (k > 0 && k < g_nCls && g_cls[k].part && g > 0.f) ? -g : g;
    }
    s.n = 0; int slots = 0, used = 0;
    for (int i = 0; i < g_nRds && s.n < MAX_SNAP; ++i) {
        if (g_rds[i].slot < 0) continue;
        memcpy(s.c[s.n], g_rds[i].c, 12); s.slot1[s.n] = (uint32_t)g_rds[i].slot + 1; ++s.n; ++slots; used += g_rds[i].len;
    }
    g_fsnapFront.store(back); g_fsnapReady.store(1);
    static ULONGLONG layoutAt = 0; static int summaries = 0;   // two summaries after the layout is found (10 s and 60 s), for player logs
    if (!layoutAt && g_rdLayout > 0) layoutAt = now;
    if (layoutAt && summaries < 2 && now - layoutAt > (summaries ? 60000u : 10000u)) { ++summaries; verbose = true; }
    if (verbose || reloaded || (newRds && g_debugLog)) {
        int plants = 0; for (int i = 0; i < g_nRds; ++i) plants += g_rds[i].plant;
        Log("foliage: %d components, %d blocks (%d with plants, %d new), %d in table using %d/%d dwords; groups entries tagged %u/%u",
            comps, g_nRds, plants, newRds, slots, used, TABLE_DWORDS, g_groupsTagged.load(), g_groupsEntries.load());
        {   // motion vectors since the last summary
            static ULONGLONG last = 0; static uint32_t v0 = 0;
            uint32_t vw = g_mvViews.load(), md = g_mvMaxDt.exchange(0), mo = g_mvMaxOff.exchange(0); float mdt, mof; memcpy(&mdt, &md, 4); memcpy(&mof, &mo, 4);
            Log("motion vectors: %u views (%.0f/s), %u without a previous frame, %u where the old guess was off (by up to %.1f ms), %u time steps back, longest frame %.1f ms",
                vw - v0, last ? (vw - v0) * 1000.0 / (double)(now - last) : 0.0, g_mvStill.exchange(0), g_mvGuessOff.exchange(0), mof * 1000.f, g_mvBack.exchange(0), mdt * 1000.f);
            v0 = vw; last = now;
        }
        if (!g_groupsTagged.load() && slots) {   // nothing matched: show what the groups buffers hold next to the nearest plant block
            for (int k = 0; k < 2; ++k) for (int j = 0; j < g_gsampN[k]; ++j) {
                const float* p = g_gsamp[k][j]; float bd = 1e30f; int bi = -1;
                for (int i = 0; i < g_nRds; ++i) { float d = 0; for (int a = 0; a < 3; ++a) d += (g_rds[i].c[a] - p[a]) * (g_rds[i].c[a] - p[a]); if (d < bd) { bd = d; bi = i; } }
                Log("  %s groups position %d: (%.1f %.1f %.1f), nearest plant block (%.1f %.1f %.1f) %.1f cm away", k ? "culling" : "rendering", j, p[0], p[1], p[2],
                    bi >= 0 ? g_rds[bi].c[0] : 0.f, bi >= 0 ? g_rds[bi].c[1] : 0.f, bi >= 0 ? g_rds[bi].c[2] : 0.f, bi >= 0 ? sqrtf(bd) : -1.f);
            }
        }
    }
    static bool dumpPending = false;   // new plant groups within 5 s of the last dump: write it once that time is up
    if (newRds) dumpPending = true;
    if (reloaded || (dumpPending && now - g_lastClassDump > 5000)) { WriteClassDump(); g_lastClassDump = now; dumpPending = false; }
}

// ---- render-thread side
static void WriteFoliageView(uint8_t* v) {
    {   // wind for no-sway plants: View regs 8, 9 (unused TranslatedWorldToOrthographicClip)
        float rad = g_windDirDeg * 3.14159265f / 180.f;
        // reg 9.zw = (previous frame's game time, 1): the shaders bend the previous-frame position with it, so the
        // wind's motion reaches the motion vectors. The engine gives each view its own previous-frame time
        // (View_PrevFrameGameTime), the one its own previous-frame positions use. Pauses, loads and jumps (> 0.25 s
        // or backwards) give zero wind motion instead of a streak.
        float t, pf; memcpy(&t, v + 2760, 4); memcpy(&pf, v + 2720, 4);   // View_GameTime, View_PrevFrameGameTime
        bool ok = std::isfinite(t) && std::isfinite(pf) && t > pf && t - pf < 0.25f;
        float prevT = ok ? pf : t;
        {   // for the log: how the views' times behave (an earlier build guessed the previous time from the view order)
            static float curT = 0.f, guessT = 0.f; static bool have = false;
            if (!have) { curT = guessT = t; have = true; }
            else if (t != curT) { if (t < curT) g_mvBack.fetch_add(1, std::memory_order_relaxed); guessT = (t > curT && t - curT < 0.25f) ? curT : t; curT = t; }
            g_mvViews.fetch_add(1, std::memory_order_relaxed);
            if (!ok) g_mvStill.fetch_add(1, std::memory_order_relaxed);
            // a real miss: off by more than a quarter of the frame and 0.5 ms (game time is a big float: smaller is rounding)
            float off = fabsf(guessT - prevT);
            if (ok && off > 0.0005f && off > 0.25f * (t - pf)) {
                g_mvGuessOff.fetch_add(1, std::memory_order_relaxed);
                uint32_t u; memcpy(&u, &off, 4); uint32_t m = g_mvMaxOff.load(std::memory_order_relaxed); while (u > m && !g_mvMaxOff.compare_exchange_weak(m, u)) {}
            }
            if (ok) { float d = t - pf; uint32_t u; memcpy(&u, &d, 4); uint32_t m = g_mvMaxDt.load(std::memory_order_relaxed); while (u > m && !g_mvMaxDt.compare_exchange_weak(m, u)) {} }
        }
        float w[8] = { cosf(rad), sinf(rad), g_windStrength, g_windSpeed, g_windFadeStart, 1.f / (g_windFadeEnd - g_windFadeStart), prevT, 1.f };
        memcpy(v + 8 * 16, w, sizeof(w));
    }
    if (!g_fsnapReady.load()) { memset(v + VIEW_REG_GAINS * 16, 0, 64); return; }
    const FoliageSnap& s = g_fsnap[g_fsnapFront.load()];
    memcpy(v + VIEW_REG_GAINS * 16, s.gains, sizeof(s.gains));
    memcpy(v + VIEW_REG_TABLE_A * 16, s.table, TABLE_A_DWORDS * 4);
    memcpy(v + VIEW_REG_TABLE_B * 16, s.table + TABLE_A_DWORDS, (TABLE_DWORDS - TABLE_A_DWORDS) * 4);
}

static void OnGroupsUB(int kind, const uint8_t* cc) {
    uint8_t* c = const_cast<uint8_t*>(cc);
    float* pos = (float*)(c + g_build->groupsPosOff[kind]);   // RenderDataPositions: float3 + padding, 16-byte stride
    const FoliageSnap* s = g_fsnapReady.load() ? &g_fsnap[g_fsnapFront.load()] : nullptr;
    uint32_t tagged = 0; int ns = 0;
    for (int i = 0, n = g_build->groupsCount[kind]; i < n; ++i) {
        if (g_build->groupsPosOff[kind] + 16 * i + 16 > g_build->groupsSize[kind]) break;   // last float3 of the buffer: no .w to write
        float* p = pos + 4 * i; uint32_t w = 0;
        if (ns < 3 && std::isfinite(p[0]) && (p[0] != 0.f || p[1] != 0.f)) memcpy(g_gsamp[kind][ns++], p, 12);   // for the log
        if (s && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])) {
            for (int k = 0; k < s->n; ++k) {
                if (fabsf(s->c[k][0] - p[0]) < 2.f && fabsf(s->c[k][1] - p[1]) < 2.f && fabsf(s->c[k][2] - p[2]) < 2.f) { w = s->slot1[k]; ++tagged; break; }
            }
        }
        memcpy(p + 3, &w, 4);
    }
    if (ns) g_gsampN[kind] = ns;
    g_groupsTagged.fetch_add(tagged, std::memory_order_relaxed);
    g_groupsEntries.fetch_add(1, std::memory_order_relaxed);
}
static void OnGroupsCaller(uintptr_t, uintptr_t) {}

// ---- slower recovery: a "wake" behind moving characters
// Each nearby character keeps a short position history. The wake is a polyline through the positions the character
// had at fixed ages (fractions of recovery_ms); the shader bends plants by their distance to it, with strength
// trail_strength * (1 - (age/recovery)^2). An endpoint that coincides with the character's current position is faded
// out, so a character standing still gets no extra bend and the wake shrinks back smoothly after it stops.
static constexpr int HIST = 128;

struct Trail { uintptr_t obj; int n, head; float p[HIST][3]; double t[HIST]; double lastUse; };
static Trail g_trails[24];
static SRWLOCK g_trailLock = SRWLOCK_INIT;

static double NowMs() {
    static LARGE_INTEGER f = {}; LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c); return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

static Trail* TrailFor(uintptr_t obj) {
    Trail* freeT = nullptr; Trail* oldest = &g_trails[0];
    for (auto& t : g_trails) {
        if (t.obj == obj) return &t;
        if (!t.obj && !freeT) freeT = &t;
        if (t.lastUse < oldest->lastUse) oldest = &t;
    }
    Trail* t = freeT ? freeT : oldest;
    memset(t, 0, sizeof(*t)); t->obj = obj;
    return t;
}

// position the character had `age` ms ago (linear between samples; oldest sample if the history is shorter)
static void TrailAt(const Trail* t, double now, double age, float out[3]) {
    double want = now - age;
    for (int k = 0; k < t->n; ++k) {
        int i = (t->head - 1 - k + 2 * HIST) % HIST;
        if (t->t[i] <= want) {
            if (k == 0) { memcpy(out, t->p[i], 12); return; }
            int j = (i + 1) % HIST;                                  // newer neighbour
            double span = t->t[j] - t->t[i]; float f = span > 0 ? (float)((want - t->t[i]) / span) : 0.f;
            for (int a = 0; a < 3; ++a) out[a] = t->p[i][a] + (t->p[j][a] - t->p[i][a]) * f;
            return;
        }
    }
    memcpy(out, t->p[(t->head - t->n + 2 * HIST) % HIST], 12);
}

// segs[k] = { A.xyz, A.strength, B.xyz, B.strength }; returns the number of segments written (max maxSegs)
// now = engine game time of the frame being rendered (ms): the wake ages in step with what is drawn and pauses with the game
static int WakeSegments(const uintptr_t* objs, const float (*pos)[3], int n, float segs[][8], int maxSegs, double now) {
    float rec = g_recoveryMs; if (rec < 50.f || maxSegs <= 0 || g_trailStrength <= 0.f) return 0;
    int ns = 0;
    AcquireSRWLockExclusive(&g_trailLock);
    // Several views are built per frame; some (scene captures etc.) can carry a different game time. Ignore views whose
    // clock is behind the newest one seen; only a clock that stays behind for ~1 s (load / restart) resets the trails.
    static double lastNow = 0; static int behind = 0;
    if (now < lastNow - 50.0) {
        if (++behind < 120) { ReleaseSRWLockExclusive(&g_trailLock); g_wakeSkipped.fetch_add(1, std::memory_order_relaxed); return 0; }
        for (auto& t : g_trails) t.n = 0;
        g_wakeResets.fetch_add(1, std::memory_order_relaxed);
    }
    behind = 0;
    if (now > lastNow) lastNow = now;
    for (int i = 0; i < n; ++i) {                       // record history for every near character
        Trail* t = TrailFor(objs[i]); t->lastUse = now;
        int last = (t->head - 1 + HIST) % HIST;
        if (t->n) {
            float dx = pos[i][0] - t->p[last][0], dy = pos[i][1] - t->p[last][1], dz = pos[i][2] - t->p[last][2];
            if (dx * dx + dy * dy > 1500.f * 1500.f || fabsf(dz) > 500.f) t->n = 0;     // teleport / cut
        }
        if (t->n == 0 || now - t->t[last] >= 8.0) {                // one sample per rendered frame, time only moves forward
            memcpy(t->p[t->head], pos[i], 12); t->t[t->head] = now; t->head = (t->head + 1) % HIST; if (t->n < HIST) ++t->n;
        }
    }
    // every wake holder gets the same 2-segment wake, so a change of order never changes the result
    static const float ages[] = { 0.0f, 0.4f, 1.0f };
    const int nPts = 3;
    for (int i = 0; i < n && ns < maxSegs; ++i) {
        Trail* t = TrailFor(objs[i]);
        float pts[3][4];
        for (int k = 0; k < nPts; ++k) {
            TrailAt(t, now, ages[k] * rec, pts[k]);
            float a = ages[k];
            pts[k][3] = g_charStrength * g_trailStrength * (1.f - a * a);   // starts equal to the character's own bend; shader shows only the excess
        }
        for (int k = 0; k + 1 < nPts && ns < maxSegs; ++k) {
            memcpy(segs[ns], pts[k], 16); memcpy(segs[ns] + 4, pts[k + 1], 16); ++ns;
        }
    }
    ReleaseSRWLockExclusive(&g_trailLock);
    return ns;
}

static float CharStrength() { return g_charStrength; }
