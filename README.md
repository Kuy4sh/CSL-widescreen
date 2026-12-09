# csl-widescreen

A small mod that lets **Chris Sawyer's Locomotion** (Steam version, `Loco.exe` 4.2.39.0, 32-bit) run
properly on modern monitors: borderless window at the desktop resolution and refresh rate, screen
sizes above 1600x1200 (for example 1920x1080), and an optional CRT filter.

It is a drop-in `ddraw.dll`. No game file is modified on disk, and no game assets are included.

## Features

- **Borderless window** at your desktop resolution and refresh rate. The display mode is never
  changed, so alt-tab is instant and multi-monitor setups are left alone. The game's 8-bit
  DirectDraw display is emulated in software.
- **Large screen sizes**: lifts the game's 1600x1200 limit (up to 3840x2160) by enlarging its
  screen-update grid in memory. Every patch checks the expected original bytes first and is skipped
  if they do not match.
- **CRT filter** (optional, off by default): scanlines, an RGB aperture-grille mask and corner
  vignette, applied to the final image. Press **Ctrl+F11** in game for its settings menu.
- **Mouse mapping** between the scaled window and the game's own coordinates.
- **Safe by default**: if the ini file is missing or the executable is not the supported build, the
  mod does nothing and forwards DirectDraw to Windows.

## Install

1. Download `ddraw.dll` and `csl-widescreen.ini` from the releases page.
2. Copy both next to `Loco.exe` (the game folder).
3. Start the game and pick your resolution in the in-game options.

To uninstall, delete `ddraw.dll` and `csl-widescreen.ini` from the game folder.

## Settings

All settings are in `csl-widescreen.ini`. A missing or misspelled value counts as off.

| Section | Key | Default | Meaning |
|---|---|---|---|
| General | `Enabled` | 1 | 0 turns the mod off (calls are only forwarded) |
| General | `Log` | 1 | write `csl-widescreen.log` next to the game (useful for bug reports) |
| Display | `Borderless` | 1 | borderless window at desktop size and refresh rate |
| Display | `LargeScreen` | 1 | allow screen sizes above 1600x1200 (needs `Borderless=1`) |
| CRT | `Filter` | 0 | 1 = CRT filter on at start (needs `Borderless=1`) |
| CRT | `Scanlines` | 15 | darkness of the gaps between scanlines, 0-100 |
| CRT | `Mask` | 4 | strength of the red/green/blue column mask, 0-100 |
| CRT | `Vignette` | 15 | darkening towards the corners, 0-100 |
| CRT | `ScanlineSize` | 0 | 0 = automatic, 1-3 = fixed (larger = wider or more spaced lines) |

### CRT filter menu

Press **Ctrl+F11** in game to open the menu, and again to close it. It is used with the mouse:

- click **[-]** / **[+]**, or turn the mouse wheel over a line, to change a value
- click the **Filter** line to switch the filter on or off
- **Reset to defaults** restores Scanlines 15, Mask 4, Vignette 15, Scanline size Auto
- **Save and close** writes the changed values to the `[CRT]` section of the ini

Changes show at once. Clicks on the menu do not reach the game.

At a scale of 2x or more (for example a 1536x864 game screen on a 4K display) each game row
becomes one scanline. Near 1:1 (for example `LargeScreen` at the desktop size) every 2nd, 3rd or
4th screen row is darkened instead (automatic size at 1080p, 1440p and 2160p).

## Build

Requires Visual Studio (or Build Tools) with the C++ x86 tools.

```
build.bat
```

The result is `build\ddraw.dll` (32-bit). The build is reproducible: no PDB, no embedded paths or
timestamps.

## Compatibility

Only Steam `Loco.exe` 4.2.39.0 is supported. Other versions are left untouched. Tested on Windows 11.

## License

[MIT](LICENSE). Chris Sawyer's Locomotion is the property of its owners; this project contains no
game code or assets and is not affiliated with them.
