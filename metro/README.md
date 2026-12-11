# Metro build

Ship of Harkinian 9.3.2 ("Dewey Charlie") with the changes the Metro cross-game randomizer needs.

- `soh/soh/Enhancements/Metro/`: console commands the app sends over Sail
  - `metro_pause 1|0`: freeze/resume gameplay (frame advance) and mute
  - `metro_notify <text>`: show a notification
  - `metro_doors <entrance> ...`: entrances that lead into another game. Taking one sends a
    `MetroDoor` Sail hook `{entrance}`; the vanilla transition finishes hidden, then the game
    freezes (`Metro_OnEntrance`, called from `Entrance_OverrideNextIndex`,
    `Entrance_OverrideDynamicExit` and grotto exits)
  - `metro_warp <entrance>`: resume and take Link to an entrance (grotto 0x700/0x800 numbers
    go through `Grotto_OverrideSpecialEntrance`)
- `metro/libultraship.patch` (applied to the submodule by the workflow): when the
  `METRO_PARENT_HWND` environment variable holds a window handle, the DirectX 11 game window
  is created as a child of that window (drawn inside the app).
- `.github/workflows/metro-build.yml`: builds `soh-metro-windows` (adds `metro.txt`, which the
  app looks for).
