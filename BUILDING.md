# Building Final Foliage Reenabled

Everything is built from this source plus files from your own copy of the game. No game files are included in this repository.

## Requirements
- Windows 10/11.
- FINAL FANTASY VII REBIRTH, Steam PC build of 28 Oct 2025 (`ff7rebirth_.exe` SHA-256 `752807180c4ed919667ff0ec163046410187e873888dd75248e78aaa72e363dc`, unmodified).
- Visual Studio 2022 with "Desktop development with C++" (MSVC x64).
- Python 3.11 (standard library only).
- [repak](https://github.com/trumank/repak) 0.2.3 → `tools/repak/repak.exe`.
- [DirectXShaderCompiler](https://github.com/microsoft/DirectXShaderCompiler/releases) 1.9 → `tools/dxc/`, so that these exist:
  - `tools/dxc/bin/x64/dxc.exe`
  - `tools/dxc/bin/x64/dxcompiler.dll`
  - `tools/dxc/bin/x64/dxil.dll`
  - `tools/dxc/inc/dxcapi.h`

Run all commands from the repository root. Wherever a command contains `<game>`, use your game folder.

## 1. The DLL (`winmm.dll`)
```
dll\build.bat
```
This produces `dll\winmm.dll`. `build.bat` expects Visual Studio 2022 Community in its default folder; edit the `vcvars64.bat` path if yours is elsewhere. It:
- compiles `dll\version.rc` (the file's name/author/version metadata);
- assembles `dll\winmm_proxy.asm`, the 181 forwarding stubs exported through `dll\winmm.def`;
- compiles and links the mod.

The game imports `WINMM.dll`, so Windows loads this `winmm.dll` from the game folder at startup. It forwards every winmm call to `System32\winmm.dll`, and the game exe is never modified.

The proxy and wind-patch sources are generated and committed. Regenerate them only if they need to change:
```
python tools\gen_winmm_proxy.py
set FF7R_GAME=<game>
python tools\gen_windpatch.py
```
- `gen_winmm_proxy.py` reads the export table of your `System32\winmm.dll` and writes `winmm.def`, `winmm_proxy.asm` and `winmm_proxy.inc`.
- `gen_windpatch.py` builds the wind-distance code cave from `patch_wind.py` against unmodified exes of both supported game builds (1.0.0.5 from `FF7R_GAME`, 1.0.0.4 from `FF7R_EXE_1004`, default `..\game_104\files\...`) and writes `windpatch_data.inc`. The DLL writes the cave for the running build into the game's memory at startup.

### Game version 1.0.0.4
The DLL carries a table per game build (`GAME_BUILDS` in `dll/FoliageBend.cpp`). The 1.0.0.4 files come from Steam with `..\game_104\get_104_files.ps1 -Manifest 6351449259010459507` (DepotDownloader; only the exe and `pakchunk0`, about 700 MB). `tools\port1004.py <exe 1.0.0.5> <exe 1.0.0.4>` finds each address in 1.0.0.4: every 1.0.0.5 instruction that references it becomes a byte pattern (relative operands wildcarded), and the 1.0.0.4 address most matches agree on wins. It writes `tools\port1004.json`. Classes and the object table aren't in the table for 1.0.0.4: the DLL finds them by name and structure at run time.

### Sign the DLL (recommended)
```
powershell -ExecutionPolicy Bypass -File tools\sign_dll.ps1
```
This generates a free, self-signed code-signing certificate in your user certificate store the first time (reused afterwards), then signs and timestamps `dll\winmm.dll`. The signature is real; because it is self-signed rather than issued by a certificate authority, Windows lists the publisher as unverified. It proves the file has not been altered since you built it and gives it a named publisher, which reduces antivirus false positives on an otherwise unsigned DLL. The public certificate is written to `tools\FinalFoliage-codesign.cer` (safe to share); the private key never leaves your certificate store. For a verified publisher instead, buy a certificate from a certificate authority and sign with `signtool` — not required for a mod.

## 2. The shader pak (`zz_FinalFoliage_P.pak`)
The pak holds the game's global shader archive, with the foliage mesh shaders patched to bend plants.

1. Build the DXIL assembler. Run this from an "x64 Native Tools Command Prompt for VS 2022":
   ```
   cl /nologo /O2 /EHsc /I tools\dxc\inc tools\dxasm\dxasm.cpp /Fe:tools\dxasm\dxasm.exe ole32.lib
   ```
2. Extract the shader archive from the game:
   ```
   tools\repak\repak.exe unpack -o extract\shaders -i End/Content/ShaderArchive-Global-PCD3D_SM6.ushaderbytecode "<game>\End\Content\Paks\pakchunk0-WindowsNoEditor.pak"
   ```
3. Disassemble the foliage mesh shaders. This writes 752 shaders to `extract\shaders\ms`.
   ```
   python tools\extract_shaders.py
   ```
4. Patch them, then reassemble and validate them. This should report 320 `MainInBasePass` and 240 `MainInPrePass` shaders OK.
   ```
   python tools\build_bend.py
   ```
5. Rebuild the archive:
   ```
   python tools\make_archive.py
   ```
6. Pack it:
   ```
   cd build
   ..\tools\repak\repak.exe pack -q --version V11 -m "../../../" pak zz_FoliageBend_P.pak
   cd ..
   ```

### The 1.0.0.4 pak
Set `FF_GAME=1004` and repeat steps 2-5 with the 1.0.0.4 archive extracted to `extract\shaders1004` (from `game_104\files\End\Content\Paks\pakchunk0-WindowsNoEditor.pak`). It should report 80 `MainInBasePass` and 180 `MainInPrePass` shaders OK. `build_bend.py` sets `prev_output` to `TEXCOORD4` for this build: 1.0.0.4 names the previous-frame clip position (motion vectors) `TEXCOORD4` (current: `TEXCOORD3`) where 1.0.0.5 says `PREVIOUS_CLIP_SPACE_POSITION`, and it should report the previous position bent in 40 base-pass shaders. The renderer hook slot differs too: `vtCreateUB` 34 on 1.0.0.4, 35 on 1.0.0.5. Pack `build\pak1004` as `build\zz_FinalFoliage_P_1004.pak`:
```
set FF_GAME=1004
python tools\extract_shaders.py
python tools\build_bend.py
python tools\make_archive.py
cd build
..\tools\repak\repak.exe pack -q --version V11 -m "../../../" pak1004 zz_FinalFoliage_P_1004.pak
```

## 3. The release zip
```
python tools\make_release.py v1.2.1 game1.0.0.4
```
This writes one folder and `.zip` per game version named on the command line (all of them when none is): `release\FinalFoliageReenabled_v1.2.1_game1.0.0.4`, `..._game1.0.0.5`. The 1.0.0.5 download of 1.2.1 is the earlier `FinalFoliageReenabled_v1.2.1.zip` (no suffix, its own 1.2.1.0 DLL); the script never touches it. Each mirrors the game folder (`End\Binaries\Win64\winmm.dll`, `End\Content\Paks\zz_FinalFoliage_P.pak`) with that game's pak in place; the DLL from `dll\` goes into each zip built. Never ship one pak for another game version: its archive lacks that game's global shader maps and the game stops at start-up with "Missing global shader ...". There is no installer, and `ff7rebirth_.exe` is never touched. `FinalFoliage.ini` isn't shipped: the DLL writes the default one (`DEFAULT_INI` in `dll/foliage.inc`) on first run, so updates never overwrite a player's settings.

## What each part does
| Part | Files | Purpose |
|---|---|---|
| Loader + wind distance | `dll/proxy_wind.inc`, `dll/winmm*`, `dll/windpatch_data.inc`, `patch_wind.py` | Loads as `winmm.dll` and forwards winmm calls to System32. Checks the game build, then writes a small hook into the game's memory that clamps the per-plant wind fade distance (`AnimationDecayRatio`) when plant records are uploaded to the GPU. `[wind] game_wind_reach_m` in the ini sets the distance. |
| DLL | `dll/*.cpp`, `dll/*.inc` | Hooks `RHICreateUniformBuffer` and writes nearby character positions, attack gusts, per-material plant classes, wind settings and the trail into unused registers of the View uniform buffer. Detects characters touching plants (CPU copy of the plant positions), plays procedural rustles (XAudio2) and spawns the game's own Niagara effects through `UObject::ProcessEvent`. |
| Shader patch | `tools/bend_patch.py`, `tools/build_bend.py` | Inserts the bend into the DXIL of the MassiveEnvironment foliage mesh shaders. The bend reads those View registers, leans each plant away from characters and adds procedural wind to every plant (`[wind] game_sway=0` switches the game's own baked sway off through the same wind-distance hook). Shaders with a previous-frame position output get the wind a second time at the previous frame's game time (View register 9.zw, written by the DLL; `prev_wind`, default on), so motion vectors include the sway. |
