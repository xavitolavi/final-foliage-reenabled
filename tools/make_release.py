"""Build the release folders + zips, one per supported game version.
usage: python tools/make_release.py <version> [game suffix ...]   (e.g. v1.2.1 game1.0.0.4)

With game suffixes, only those zips are built (1.2.1 for game 1.0.0.4 shipped later than the 1.0.0.5 one, with its own
winmm.dll: the 1.0.0.5 download kept the 1.2.1 DLL it was released with). The main 1.0.0.5 download of 1.2.1 and
earlier has no suffix (FinalFoliageReenabled_v1.2.1.zip); this script never touches it.

No installer and no change to ff7rebirth_.exe. Each zip mirrors the game folder (End\\...), so players copy
the "End" folder into the game folder, and mod managers install it as is. The zips differ only in the pak:
winmm.dll is the same file for every game version (it detects the build at start-up), but the plant shaders
are built per game version and a pak made for another version stops the game at start-up ("Missing global
shader ..."). So every zip holds exactly one pak, already in place, and its name says which game it is for.
FinalFoliage.ini is not shipped: the DLL writes the default one on first run, so updating the mod never
overwrites a player's settings.
Needs: dll/winmm.dll (built + signed), build/zz_FoliageBend_P.pak (game 1.0.0.5) and build/zz_FinalFoliage_P_1004.pak
(game 1.0.0.4: FF_GAME=1004, see BUILDING.md)."""
import os, shutil, subprocess, sys, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERSION = sys.argv[1] if len(sys.argv) > 1 else 'v1.2.1'
ONLY = set(sys.argv[2:])
DLL = os.path.join(ROOT, 'dll', 'winmm.dll')
GAMES = [   # (zip suffix, pak)
    ('game1.0.0.5', os.path.join(ROOT, 'build', 'zz_FoliageBend_P.pak')),
    ('game1.0.0.4', os.path.join(ROOT, 'build', 'zz_FinalFoliage_P_1004.pak')),
]

# don't ship a DLL without its version metadata or signature
cmd = ("$ErrorActionPreference='Stop'; $f='%s';"
       "Write-Output ([bool]((Get-Item -LiteralPath $f).VersionInfo.ProductName));"
       "Write-Output ([bool]((Get-AuthenticodeSignature -LiteralPath $f).SignerCertificate))" % DLL.replace("'", "''"))
meta = subprocess.run(['powershell', '-NoProfile', '-Command', cmd], capture_output=True, text=True)
assert meta.stdout.split()[:2] == ['True', 'True'], (
    'winmm.dll is missing version metadata or a signature - run dll\\build.bat then tools\\sign_dll.ps1. (%r)'
    % (meta.stdout + meta.stderr))

lic = os.path.join(ROOT, 'release', 'source_files', 'LICENSE')
lic = lic if os.path.exists(lic) else os.path.join(ROOT, 'LICENSE')
assert not ONLY - {g for g, _ in GAMES}, 'unknown game suffix: %s' % (ONLY - {g for g, _ in GAMES})
for suffix, pak in GAMES:
    if ONLY and suffix not in ONLY:
        continue
    name = 'FinalFoliageReenabled_%s_%s' % (VERSION, suffix)
    out = os.path.join(ROOT, 'release', name)
    if os.path.exists(out):
        shutil.rmtree(out)
    w64 = os.path.join(out, 'End', 'Binaries', 'Win64')
    paks = os.path.join(out, 'End', 'Content', 'Paks')
    os.makedirs(w64); os.makedirs(paks)
    shutil.copy2(DLL, os.path.join(w64, 'winmm.dll'))
    shutil.copy2(pak, os.path.join(paks, 'zz_FinalFoliage_P.pak'))
    shutil.copy2(os.path.join(ROOT, 'release', 'README.txt'), out)
    shutil.copy2(lic, os.path.join(out, 'LICENSE.txt'))
    shutil.copy2(os.path.join(ROOT, 'release', 'CHANGELOG.txt'), out)

    zp = out + '.zip'
    with zipfile.ZipFile(zp, 'w', zipfile.ZIP_DEFLATED) as z:
        for dp, _, fs in os.walk(out):
            for fn in fs:
                full = os.path.join(dp, fn)
                z.write(full, os.path.join(name, os.path.relpath(full, out)))
    print('zip:', zp, os.path.getsize(zp) // 1024, 'KB')
    for dp, _, fs in os.walk(out):
        for fn in fs:
            full = os.path.join(dp, fn)
            print('  ', os.path.relpath(full, out), os.path.getsize(full))
