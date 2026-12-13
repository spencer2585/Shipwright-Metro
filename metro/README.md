# Metro build

Ship of Harkinian 9.3.2 ("Dewey Charlie") with the changes the Metro cross-game randomizer needs.

- `soh/soh/Enhancements/Metro/`: console commands the app sends over Sail
  - `metro_pause 1|0`: freeze/resume gameplay (frame advance) and mute
  - `metro_notify <text>`: show a notification
  - `metro_doors <entrance> ...`: entrances that lead into another game. Taking one sends a
    `MetroDoor` Sail hook `{entrance}` once the door's fade-out is done; the game is held on
    that black screen before the next scene loads (a non-fade transition lands first, then
    freezes) (`Metro_OnEntrance`, called from `Entrance_OverrideNextIndex`,
    `Entrance_OverrideDynamicExit`, grotto loads and grotto exits). Every other entrance sends
    `MetroEntrance {entrance, target}` (target: where SoH's entrance shuffle sends it)
  - `metro_warp <entrance>`: resume and take Link to an entrance (when held on a door's black
    screen, that scene load goes there instead; grotto 0x700/0x800 numbers
    go through `Grotto_OverrideSpecialEntrance`)
  - `metro_save`: save now (same rules as autosave), answered with `MetroSaved {ok}` once the
    file is written
  - `metro_status`: answered with `MetroStatus {loaded, fileNum, seed, counter, sceneNum,
    entrance}` (counter: randomizerInf word 34, the app's received-item count)
  - every scene arrival sends `MetroArrived {sceneNum, entrance}`
- When the game is paused or leaves through a door into another game and SoH has the
  keyboard, it hands the foreground back to the app's window (`MetroWin.cpp`): only the
  foreground program may, so the app can't take it back itself.
- `metro/libultraship.patch` (applied to the submodule by the workflow): when the
  `METRO_PARENT_HWND` environment variable holds a window handle, the DirectX 11 game window
  is a borderless tool window that the app places over its game area. It starts visible
  but off-screen, left of every monitor, rather than hidden (Metro 7). (It used to be
  a child of the app's window, but a cross-process child ties both programs' input together
  and dragging the app's windows lagged.) F11 in the game is posted to the app's window as
  `WM_APP + 0x4D` (the app's fullscreen key). The app posts `WM_APP + 0x4E` (wParam 1 show,
  0 hide) to the game window, which shows or hides itself (from Metro 5; before that the
  app showed and hid it from outside).
- It draws with the high-performance GPU (`gMetroAdapter` in the libultraship patch:
  `EnumAdapterByGpuPreference`; and `NvOptimusEnablement` / `AmdPowerXpressRequestHighPerformance`
  in `MetroWin.cpp`). Windows can otherwise run an unknown program on the integrated GPU of a
  PC that also has a graphics card, where it was slow to start and could hang (Metro 6).
- `metro_doors` and `metro_warp` ignore anything that isn't an entrance number the game has
  (Metro 7). A warp that resolves to no real entrance while a door is held lets the door's own
  destination load instead of leaving the game frozen.
- `METRO_AUTOPLAY=1` (`MetroBoot.cpp`): once the file select has the run's seed, file 1 opens on
  its own: made from the seed on the first launch (named after `METRO_PLAYER_NAME`), loaded
  after that. The app also boots SoH straight to the file select.
- `METRO_EXTRACT_ONLY=1` with `soh-metro.exe <rom>` (`OTRGlobals.cpp`): make the game data from the ROM
  and quit. Exit code 0 when done, 2 if extracting failed, 3 if the file isn't a supported ROM.
- From Metro 5 the program is `soh-metro.exe`, and its file details (`soh/properties.h.in`)
  name it Ship of Harkinian Metro: an unsigned build carrying the official soh.exe's name
  and details looks like an altered copy of it to antivirus software.
- `metro.txt` says `metro <version> <commit>`. The version is bumped whenever the app needs
  something new from the mod (2: autoplay and extract-only).
- `.github/workflows/metro-build.yml`: builds `soh-metro-windows` (adds `metro.txt`, which the
  app looks for).
