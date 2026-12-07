# UltraAmbient

**[Français](README.fr.md)**

Fills the black side bars of **ultrawide monitors** (21:9, 32:9: 2560×1080, 3440×1440, 3840×1600, 5120×1440, 5120×2160…) with a real-time **ambient glow** computed from the game running in the middle, like the *Ambient light for YouTube* browser extension, but for any game or app.

![UltraAmbient in game on a 32:9 monitor](docs/ingame.jpg)

| | |
|---|---|
| **Without** | ![Without UltraAmbient](docs/before.jpg) |
| **With** | ![With UltraAmbient](docs/after.jpg) |

<sub>Photos of a 32:9 5120×1440 monitor running a 16:9 game. The light on the wall comes from the monitor's own LEDs and is visible in all three photos.</sub>

- A single ~240 KB `.exe`. No installer, no dependencies (Windows 10 2004+ / Windows 11).
- All image processing runs on the GPU. CPU use is ~0 % on a still image and under 1 % of total CPU while a game runs, with ~45 MB of RAM. The GPU device is released after 15 s of inactivity.
- No injection, no hooks into the game, so it is safe with anti-cheat systems.
- Interface in English and French (follows the Windows language, can be changed in the menu).

## Download

Grab `UltraAmbient.exe` from the [Releases](../../releases) page. Each release is **built by GitHub Actions directly from this source code** and comes with its SHA-256 checksum and a link to the build log. You can also [build it yourself](#building).

## Usage

1. Run `UltraAmbient.exe`. An icon appears in the notification area (system tray).
2. Start your game in **borderless windowed / windowed fullscreen** mode.
3. The bars light up automatically and turn off when you go back to the desktop.

| Action | Effect |
|---|---|
| **Ctrl+Alt+F12** | Toggle on / off |
| Double-click the tray icon | Toggle on / off |
| Right-click the tray icon | Settings menu |

### Handled automatically
- **Fullscreen game drawing its own black bars** (the game fills the screen but renders a 16:9 picture in the middle): the aspect ratio is **auto-detected** (16:9, 16:10, 4:3, 3:2, 5:4, 21:9…) at any screen resolution. Detection needs sharp edges at the exact position of a standard ratio, so dark scenes never make the bars eat into the picture.
- **Borderless game window narrower than the screen** (e.g. 2560×1440 on a 5120×1440 display), centered or not: the bars follow the window's exact position.
- **Fullscreen video** in a browser (YouTube F11, etc.) works too. The **player controls** that stretch into the bars (progress bar, time, title, buttons) stay **visible on top of the glow**, and so does any game HUD drawn there.
- **Multiple monitors**: the widest display is picked by default. The glow stays on while you click on another monitor, as long as the game is still visible.

## Settings (right-click menu)

| Setting | Description |
|---|---|
| Game aspect ratio | `Auto` (recommended) or forced: 16:9, 16:10, 4:3, 21:9 |
| Intensity | Glow brightness |
| Saturation | Color vividness |
| Responsiveness | How fast colors follow the game (`Instant` = no smoothing) |
| Glow spread | How much of the game picture is extended into the bars |
| Fade to edges | Darkening towards the outer edges of the screen |
| Max update rate | 30 / 60 / 120 / 144 / 240 updates per second |
| Display | Auto or a specific monitor |
| Always on | Keep the glow active even when no fullscreen app has focus |
| Language | Auto / English / Français |
| Start with Windows | Adds/removes a per-user startup entry |

Settings are stored in `%APPDATA%\UltraAmbient\settings.ini`. You can edit the file, then use the menu's *Reload settings*. Extra keys: `BlackThreshold` (black level used by detection), `ExcludeFromCapture` (1 = bars are invisible in screenshots/streams), `DebugLog` (1 = write `log.txt`).

## Is it safe?

The whole program is one C++ file ([src/main.cpp](src/main.cpp), ~1300 lines) so it is easy to audit. In short:

- **No network access at all.** No telemetry, no update check, no sockets.
- **No admin rights**, no driver, no service, no DLL injection, no memory reading of other processes.
- It only **writes** `%APPDATA%\UltraAmbient\settings.ini` (plus `log.txt` if you turn on debug logging) and, only if you tick *Start with Windows*, one value under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.
- It **reads** the screen through the official Windows [Desktop Duplication API](https://learn.microsoft.com/windows/win32/direct3ddxgi/desktop-dup-api), the same API used by OBS and Discord. Frames stay in GPU memory. The only data copied back to the CPU is 6 rows of pixels, 5 times per second, for black-bar detection. Nothing is ever saved or sent anywhere.
- Release binaries are built in the open by [GitHub Actions](.github/workflows/build.yml), with a published SHA-256.

## Limitations
- **Exclusive fullscreen** can't be covered, because Windows doesn't allow drawing on top of it. Pick *borderless / windowed fullscreen* in the game's options.
- **Windows with a title bar** aren't picked up automatically (so normal app windows don't trigger it). Use borderless mode, or *Always on* plus a forced aspect ratio.
- The bars are deliberately **excluded from screenshots and streams** (OBS, Discord…). This is also what lets auto-detection see the real black bars underneath. Set `ExcludeFromCapture=0` to include them, but auto-detection then freezes once the bars are shown, and player controls in the bars are no longer shown on top of the glow.
- In **HDR**, the captured image is converted to SDR, so the glow keeps the right colors but is a bit less bright than the game.

## Building
Requires Visual Studio 2022 or newer (or the Build Tools) with the "Desktop development with C++" workload.

```
build.bat
```

This produces `UltraAmbient.exe` with a static CRT, so there are no DLLs to ship. `tools\make_icon.ps1` regenerates the icon.

## How it works
1. **Capture**: DXGI Desktop Duplication. The image stays on the GPU and is only processed when the dirty rectangles touch the game area.
2. **Downscale**: the game area is copied, then GPU mipmaps shrink it (e.g. 2560×1440 → 160×90) with linear-light (sRGB-correct) filtering.
3. **Blur**: a separable Gaussian, plus a second, very diffuse level (40×23) for the far field.
4. **Temporal smoothing**: an exponential moving average that doesn't depend on frame rate.
5. **Render**: two click-through overlay windows that never take focus. They mirror the edge of the picture outwards, with blur that grows with distance from the game, bicubic upsampling and dithering against banding.
6. **Bar detection**: 6 pixel rows are read back every 200 ms (~120 KB). This works because `WDA_EXCLUDEFROMCAPTURE` hides the bars from the capture itself.
7. **Controls on top**: for the same reason, the program can see what the app draws under the bars (normally black). Those pixels are composited over the glow as their own coverage over black (`ui + glow × (1 − coverage)`), so player controls stay visible. Updates caused by the bars' own redraws are recognized and ignored, so this costs nothing when nothing changes.

## License
[MIT](LICENSE)
