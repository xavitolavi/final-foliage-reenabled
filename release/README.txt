Final Foliage Reenabled 1.2.2 (game 1.0.0.4) / 1.2.1 (game 1.0.0.5)  -  living foliage for FINAL FANTASY VII REBIRTH (PC)
================================================================================


WHAT'S NEW IN 1.2.2 (game version 1.0.0.4 download only)
  - Swaying flowers and grass no longer blur on some PCs. The mod told the upscaler (DLSS,
    FSR, XeSS, TAA) how far plants moved since the last frame using its own estimate of the
    previous frame's time, which could be off by a whole frame, mostly at lower frame rates
    or during stutters. It now uses the game's own value.
  Updating from 1.2.1 for 1.0.0.4: replace winmm.dll (the pak is unchanged). Your
  FinalFoliage.ini is kept.

GAME VERSION 1.0.0.4
  - Final Foliage now also runs on game version 1.0.0.4, with everything it does on
    1.0.0.5: bending, sword and spell reactions, wind, sharp plants under DLSS / FSR / XeSS /
    TAA, rustle sounds and leaf bursts. Get the download whose name ends in game1.0.0.4.
  - It replaces the 1.3-beta test download for 1.0.0.4, which started but never bent a plant.
    If you installed that one, copy this download over it.
  - Players on 1.0.0.5 keep the main download: it is the same 1.2.1 as before.

WHAT'S NEW IN 1.2.1
  - The flat flower beds on the ground in Kalm (fallen purple flowers) no longer slide or float
    around: they stay put, and still rustle and burst leaves when you walk through them. Thanks to
    idaho42 for the report.
  - New setting still= in [global]: plants whose texture name contains an entry keep their sounds
    and leaf bursts but never bend or move in the mod's wind. Default: still=T_Flower_Kalm_
  - FinalFoliage.log now names each plant texture the first time a character brushes it, so you
    can find the name of any plant to put in still= (or exclude=) by walking through it.
  Updating from 1.2: replace winmm.dll only (the pak is unchanged). Your FinalFoliage.ini is kept;
  the still= line is added to it on the first start.

WHAT'S NEW IN 1.2
  - One wind for every plant. The wind settings (strength, speed, direction) now move all
    plants, including the ones that already swayed in the unmodded game. Before, they only
    moved the plants that used to stand still, so the two kinds could look different.
  - New setting game_sway in [wind]:
        game_sway=1   plants keep the game's own sway animation, with the wind on top (default)
        game_sway=0   the game's own sway is switched off: every plant moves only with the
                      wind settings, so they all look alike
    A change applies to plants as they load; fast travel or reload to see it everywhere.
  - Sharper plants in motion with DLSS, FSR, XeSS or TAA. Swaying plants now tell the
    upscaler how they move, so it no longer smears or blurs them while they sway.
  - Works with UE4SS mods. UE4SS 3.0.1 misread how this mod hooks the game, and UE4SS mods
    that rely on that hook crashed the game at start-up. The hook now uses a form UE4SS
    reads correctly, so no extra fix mod is needed.
  - Leaf bursts work together with A Bit Better Traversal Movement. Both mods hook the same
    game function; Final Foliage used to switch its leaf bursts off when it found the other
    hook, and now runs alongside it.
  - Safer on unsupported versions of the game (such as the Epic Games Store version): the
    mod now checks the game's renderer before hooking it and switches itself off cleanly
    instead of risking a crash.

  Updating from 1.0 or 1.1: replace both files (winmm.dll and zz_FinalFoliage_P.pak).
  Your FinalFoliage.ini settings are kept; add the line game_sway=1 (or 0) under [wind]
  if you want to change it (without the line, the game's sway stays on).

  Using POM Textures with its Final Foliage core? That core carries its own copy of the
  plant shaders, so update it to the version made for Final Foliage 1.2 as well, or the
  plants that already swayed won't follow the wind settings and swaying plants stay blurry
  under the upscaler.

WHAT'S NEW IN 1.1
  - Much faster. Each plant now checks first whether anything is near it, and only plants
    near a character, a sword swing or a spell run the full bending code. The rest skip it.
    In a wide grass field the mod's cost dropped by about 75%. Tested on an RTX 4060 Laptop
    GPU at 1920x1080 with frame generation on:
        unmodded game     68.8 FPS
        1.0               51.4 FPS
        1.1               63.2 FPS
  - Looks and plays exactly the same as 1.0.


WHAT IT DOES
  - Grass, flowers and bushes bend when characters walk through them.
  - Sword swings and spells push plants around.
  - Plants keep moving in the wind much farther away (80 m instead of a few metres).
  - Plants that never moved now sway gently, and the wind settings move every plant alike.
  - Soft rustle sounds and little leaf bursts when you brush past plants.


INSTALL
  There is one download per game version: the main download is for game version 1.0.0.5,
  the one whose name ends in game1.0.0.4 is for 1.0.0.4. Use the one for your game. The plant
  shaders of the other one stop the game at start-up ("Missing global shader ...").

  1. Close the game.
  2. Copy the "End" folder from this download into your game folder
     (the folder that already has an "End" folder). Say yes if Windows asks to merge folders
     or replace files. A mod manager can install the download as it is.
  3. Play.

  Not sure which game version you have? Copy only End\Binaries\Win64\winmm.dll from the
  game1.0.0.4 download (it knows both versions), start the game once, and open
  FinalFoliage.log in the same folder: it says "game build 1.0.0.5" or "game build 1.0.0.4".
  Then do step 2 with that download.

  That puts two files in place:
      End\Binaries\Win64\winmm.dll          (the mod)
      End\Content\Paks\zz_FinalFoliage_P.pak (the plant shaders)

  The game folder is usually:
      C:\Program Files (x86)\Steam\steamapps\common\FINAL FANTASY VII REBIRTH
  (in Steam: right-click the game > Manage > Browse local files)


UNINSTALL
  Delete these files:
      End\Binaries\Win64\winmm.dll
      End\Content\Paks\zz_FinalFoliage_P.pak
  (and FinalFoliage.ini / FinalFoliage.log in the Win64 folder if you want them gone too)


AFTER A GAME UPDATE
  If the update changes the game too much, the mod switches itself off and the game
  runs as normal. Wait for a new version of the mod.


CHANGE SETTINGS (optional)
  The first time you play, the mod creates this file:
      <game folder>\End\Binaries\Win64\FinalFoliage.ini
  Open it with Notepad, change a number and save. It applies right away, even with the game running.

  The most useful ones:
    volume=          how loud the rustle sounds are (0 to 1)
    sounds=0         turns the sounds off
    vfx=0            turns the leaf bursts off
    gain=            how much a type of plant bends (in each [class] section; 0 = not at all)
    still=           plants that never move but keep their sounds and leaf bursts (in [global];
                     texture names, see FinalFoliage.log "touched plant")
    game_wind_reach_m=   how far away plants keep moving in the wind (0 = no limit)
    strength=        how strongly the wind moves the plants (in [wind]; 0 = no extra wind)
    game_sway=0      only your wind settings move the plants (the game's own sway is off)

  To go back to the default settings, delete FinalFoliage.ini; the game creates a fresh one.


REQUIREMENTS
  - Steam PC version of the game: version 1.0.0.5 (update of 28 October 2025) with the main
    download, or 1.0.0.4 with the game1.0.0.4 download. The Epic Games Store and Microsoft
    Store versions aren't supported; the mod switches itself off there.
  - Windows 10 or 11, or Linux / Steam Deck through Proton (see below).


GOOD TO KNOW
  - Works together with ReShade, OptiScaler, ShaderInjector, UE4SS, A Bit Better Traversal
    Movement and texture mods.
  - The mod never changes the game's files; it is loaded by the game as winmm.dll.
  - If another mod also uses a file called winmm.dll, only one of them can be installed.
    OptiScaler can be installed under several file names; if yours is winmm.dll, give it
    one of its other names (see OptiScaler's own instructions).
  - Linux / Steam Deck (Proton): add this to the game's Steam launch options so the mod
    loads:
        WINEDLLOVERRIDES=winmm.dll=n,b %command%
    With ShaderInjector too:
        WINEDLLOVERRIDES=dsound.dll,winmm.dll=n,b %command%
  - Plant shadows don't bend, only the plants.


SOMETHING WRONG?
  Look for FinalFoliage.log in End\Binaries\Win64 and send it along with your report.
  No log at all means the mod isn't installed: check that winmm.dll is in End\Binaries\Win64.
