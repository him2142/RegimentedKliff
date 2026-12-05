# Regimented Kliff 3.0.2 - source

Crimson Desert ASI mod by him2142: an in-game menu that changes the outfits of loaded NPCs
(one NPC, the Greymane camp groups, or everyone nearby).

## What the code does
- `src/main.cpp`, `src/engine.h`: checks the game build, hooks two game functions with MinHook
  (the movement tick, to apply outfits on the game thread, and the mercenary outfit change), and
  applies the chosen armour pieces to NPCs with the game's own equipment functions. Settings are saved
  in `RegimentedKliff.ini`, diagnostics in `RegimentedKliff.log`, both next to the .asi.
- `src/rk_overlay.cpp`: the menu window. A click-through overlay drawn over the game window
  (UpdateLayeredWindow). Opens with F8 or LB + D-pad Left. While the menu is open it holds back the
  game's controller input (XInputGetState hook) and keyboard messages (the game window's message
  procedure), so menu keys don't also move the character. Nothing is recorded or sent anywhere.
- `src/rk_ui.cpp`, `src/ui_common.cpp`, `src/raster.cpp`: menu layout, drawn with Dear ImGui draw lists
  and a small software renderer.
- `src/rk_iconload.cpp`: reads the item's inventory icon from the installed game's own package files
  (read only) to show it in the menu.
- No network access, no downloads, no process injection, no files written outside the mod's .ini and .log.

## Build
1. Install Visual Studio 2022 or later (or the Build Tools) with "Desktop development with C++".
2. Run `build.bat`.
3. Output: `build\Regimented Kliff.asi`.

## Third-party code (licences in `licenses/`)
- MinHook (BSD 2-Clause) - `third_party/minhook`
- Dear ImGui (MIT) - `third_party/imgui`
- Cinzel font (SIL OFL 1.1), embedded in `src/font_cinzel.inc`
