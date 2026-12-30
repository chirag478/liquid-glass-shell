# Liquid Glass Shell

A demo desktop shell for Windows 10 and 11: a refracting dock, menu bar, search, Control Center, widgets and a tabbed file browser, all drawn by one Direct3D 11 glass shader.

The look follows [BubuOS](https://github.com/hellomyfriend19/BubuOS), and the glass itself is its shader, used under the MIT licence (`third_party/BubuOS-LICENSE.txt`). The app code, icons, wallpaper and name are this project's own; nothing from the BubuOS app, video or pictures is included.

![Light](docs/light.jpg)
![Dark, with search open](docs/dark.jpg)

## Try it

- **In a browser:** open `web/index.html`. Move the mouse to move the lens, click the desktop to change look, drag the window behind the dock, press `1`–`4` for a look, `D` for light or dark, or `/` to search. *Your own video* loads a video or picture from your computer (it stays there).
- **On Windows, in a window:** `LiquidGlassShell.exe --demo`. Nothing on your desktop changes.
- **On Windows, for real:** `LiquidGlassShell.exe`. The taskbar hides and the shell takes over.

| | |
|---|---|
| Search | `Ctrl+Space` (`Ctrl+Alt+Space` if another app has it) |
| Quit and bring the taskbar back | `Ctrl+Alt+Q`, or the drop menu > Quit |
| Taskbar missing for any reason | `LiquidGlassShell.exe --restore` |
| Files | `Ctrl+T` / `Ctrl+W` / `Ctrl+Tab` for tabs, `Alt+arrows` to move, type to filter |
| Dock | Click to open, switch or minimise; right-click to pin, unpin or close |

Settings are in the dock's gear: four looks (Slab, Water drop, Frosted, Prism), light / dark / match Windows, and sliders for refraction, edge thickness, blur, colour split, tint, edge light, shadow, corner radius, dock size and magnify. They are saved in `%APPDATA%\LiquidGlassShell\settings.ini`.

## What goes online

Only the weather widget. It asks `ipwho.is` roughly where your internet address is, then `open-meteo.com` for the weather there. Type `weather Mumbai` in search to choose a city and skip the first step, or switch *Weather widget* off in settings and nothing is sent. `--demo` shows a made-up sample.

## Build

- **Windows:** `build.bat` from an *x64 Native Tools Command Prompt* (Visual Studio 2019+, Windows 10 SDK).
- **Linux, macOS, WSL:** `./build.sh` with MinGW-w64.
- **GitHub:** every code change on `main` is built and tested on Windows by `.github/workflows/build.yml`. Download the app from the latest run on the **Actions** tab, under *Artifacts* > *LiquidGlassShell* (kept for 90 days). *Run workflow* there starts a build by hand. `tests/smoke.ps1` is the test: it draws the demo in four states, then starts the full shell, ends it abruptly and checks that the taskbar comes back.

The result is one `.exe` with no installer and no dependencies beyond Windows. It is unsigned, so SmartScreen will ask before the first run.

## How the glass works

1. **What is behind it.** DXGI Desktop Duplication supplies the live screen as a texture: wallpaper, any window, playing video. The shell's own windows are marked `WDA_EXCLUDEFROMCAPTURE`, so the glass sees past itself.
2. **Bending.** Each panel is a rounded slab with a curved rim. `shaders/glass.hlsl` works out how far each pixel is from the edge, bends the picture there through the rim, and lets red, green and blue bend by slightly different amounts. Pieces that come close flow into each other like drops, which is how Control Center opens.
3. **Then the rest.** Optional blur and tint, light along the rim, and a soft shadow. Clear glass that carries white text dims itself over bright windows.
4. **Showing it.** Transparent, click-through DirectComposition windows display the result. Small invisible windows take the mouse only where there is glass.

It is an ordinary app: public Windows APIs, no administrator rights, no hooks, nothing loaded into other programs. The taskbar is hidden, not closed, and a second copy of the program waits in the background to restore it if the shell crashes or is ended from Task Manager.

## Known limits

- Live glass needs Windows 10 version 2004 or later. Older versions refract the wallpaper only.
- Main display only. Other displays keep working as normal.
- Because the shell is excluded from capture, it does not appear in screenshots, recordings or screen sharing.
- Copy-protected video (most streaming services) reaches the capture as black, so the glass over it is black too.
- Notification-area icons are not reproduced; use the drop menu > Windows quick settings, or show the taskbar.
- The shell hides while a full-screen app or video is in front.
- Files opens things but does not move, rename or delete them.

## Files

| | |
|---|---|
| `shaders/glass.hlsl`, `scene.hlsl` | The glass, and the picture behind it |
| `src/gfx.cpp` | Direct3D, screen capture, composition |
| `src/shell.cpp` | Menu bar, dock, search, Control Center, settings, widgets |
| `src/files.cpp` | Tabbed file browser |
| `src/system.cpp` | Settings, icons, windows, taskbar, sound, brightness |
| `src/main.cpp` | Windows, input, frame loop |
| `web/` | Browser demo (BubuOS's WebGL 2 version of the same shader) |
| `res/fonts/`, `web/fonts/` | Inter and M PLUS Rounded 1c, under the SIL Open Font License |

`--demo --shot out.bmp` with `--open files|search|control|settings|menu|none`, `--look 0-3`, `--size 1920x1080`, `--dark` / `--light` and `--backdrop 1-3` saves a picture and exits, which is handy for checking shader changes.

`--stats out.txt` adds a line each second saying how many frames were drawn and why, for tracking down needless work.
