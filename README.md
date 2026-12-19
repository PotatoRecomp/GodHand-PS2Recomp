# God Hand PS2 Recomp

![Status: experimental](https://img.shields.io/badge/status-experimental-orange)
![Platform: Windows x64 | Android arm64](https://img.shields.io/badge/platform-Windows%20x64%20%7C%20Android%20arm64-0078D6)
![Renderer: Vulkan | Direct3D 12](https://img.shields.io/badge/renderer-Vulkan%20%7C%20Direct3D%2012-555555)
![Disc: SLUS-21503 (US)](https://img.shields.io/badge/disc-SLUS--21503%20(US)-1f6feb)
![Progress: later stages in testing](https://img.shields.io/badge/progress-later%20stages%20in%20testing-yellowgreen)

An experimental Windows x64 and Android arm64 port of the US PlayStation 2 release of *God Hand* (`SLUS_215.03`). It uses [PS2-ELFRecomp](https://github.com/PotatoRecomp/PS2-ELFRecomp) to compile the game's executable locally.

**You need your own US disc image and access to the private PotatoRecomp SDK.** This repository contains no ISO, extracted game executable, or precompiled game code.

## Status

![Status map: PS2 libraries replaced by this port, and how each PS2 part is handled](docs/status.svg)

| Area | Status | Notes |
|---|---|---|
| Boot and main menu | ![works](https://img.shields.io/badge/-works-brightgreen) |  |
| Clover intro movie | ![works](https://img.shields.io/badge/-works-brightgreen) | Plays from the disc with its ADX soundtrack. Press Start to skip. |
| Stage 1, “The Beginning” | ![works](https://img.shields.io/badge/-works-brightgreen) | Movement, combat, saloon floor and lighting |
| Later stages | ![partial](https://img.shields.io/badge/-partial-yellow) | Testers reach later stages, including the ship stage and its cutscenes. A cannon softlock there at 60 FPS is fixed but not yet retested. No full playthrough yet. |
| Stage code (overlay modules) | ![works](https://img.shields.io/badge/-works-brightgreen) | Runs in an interpreter, with the 60 FPS and option patches applied |
| Gamepad and keyboard | ![works](https://img.shields.io/badge/-works-brightgreen) |  |
| Touch controls (Android) | ![works](https://img.shields.io/badge/-works-brightgreen) | Editable layout and opacity |
| Save and load | ![works](https://img.shields.io/badge/-works-brightgreen) | PS2 memory card files (`.ps2`) can be imported and exported |
| Music and character voices | ![works](https://img.shields.io/badge/-works-brightgreen) | Separate volume for music, sound effects and voices |
| Sound effects | ![partial](https://img.shields.io/badge/-partial-yellow) | Most effects play. Some may be missing. |
| Textures | ![partial](https://img.shields.io/badge/-partial-yellow) | The texture cache can fill up after about a minute of play and has to evict textures |
| 60 FPS mode | ![partial](https://img.shields.io/badge/-partial-yellow) | Opt-in under OPTIONS > Gameplay. Scripted scenes can still run at 30 FPS. |
| God Hand: Rearmed options | ![works](https://img.shields.io/badge/-works-brightgreen) | Camera and FOV presets, control styles, free camera, moveset presets, roulette and HUD options, ported to this SDK |
| Cheats | ![works](https://img.shields.io/badge/-works-brightgreen) | Double God Hand, costumes, roulette timer and more |
| Modded disc images | ![partial](https://img.shields.io/badge/-partial-yellow) | Functions the mod changes in the executable run in an interpreter. Mods that need their own engine code may not work. |
| Vulkan | ![works](https://img.shields.io/badge/-works-brightgreen) | Windows (Intel UHD, checked with the validation layers) and Android |
| Direct3D 12 | ![works](https://img.shields.io/badge/-works-brightgreen) | Intel UHD Graphics and a GeForce MX350 |
| Direct3D 11 | ![untested](https://img.shields.io/badge/-untested-lightgrey) |  |
| Android on Mali and PowerVR | ![works](https://img.shields.io/badge/-works-brightgreen) | Redmi 13C (Mali-G52) is the main test phone |
| Android on Adreno | ![partial](https://img.shields.io/badge/-partial-yellow) | Qualcomm's own driver hung the GPU, so it now gets a safer, slower profile. Turnip drivers run normally. |
| In-game bug reports (Android) | ![works](https://img.shields.io/badge/-works-brightgreen) | Report a Bug in the side menu uploads logs, settings and a screenshot |
| Other disc regions | ![unsupported](https://img.shields.io/badge/-unsupported-red) | Unsupported |

Gameplay defaults to 30 FPS. Android builds use profile-guided optimization when a local profile is present.

## Build on Windows

Install Git, Visual Studio 2022 or Build Tools with **Desktop development with C++** and a Windows SDK, LLVM for Windows (`clang`, `clang++`, `lld-link`), CMake 3.25 or newer, and Ninja. Install 7-Zip and put `7z.exe` on `PATH` if you want the build script to extract the game executable. The first build downloads dependencies, including SDL and FFmpeg.

### 1. Prepare the source

Run these commands in PowerShell. The SDK revision matters: `sdk.patch` contains the runtime and recompiler changes this port needs. Apply it once to a clean SDK checkout.

```powershell
git clone https://github.com/PotatoRecomp/GodHand-PS2Recomp.git
cd GodHand-PS2Recomp
git clone https://github.com/PotatoRecomp/PS2-ELFRecomp.git sdk
git -C sdk switch --detach 209ffe9f818f7fa11c426aad05014d0826a7947c
git -C sdk apply --index ../sdk.patch
mkdir assets
```

### 2. Add the disc image

Place one US ISO in `assets/`, for example `assets/GodHand.iso`. Keep it there for gameplay. If you don't have `7z` on `PATH`, extract `SLUS_215.03` from the disc into the same directory yourself.

`build.bat` checks the SHA-256 of **the extracted executable**, not the ISO:

```text
1742f95bef65bdb2aa57b7a77df4ac7619a092e9646e1ea325bc32ec8a64f3cd
```

### 3. Compile and run

```powershell
.\build.bat
```

Choose `Y` when the build finishes, or run `.\out\build\release\GodHand.exe` later. Keep `GodHand.dll` and the other runtime DLLs beside the executable. For a debug build, run `.\build.bat debug`.

## Experimental 60 FPS

Run this in PowerShell from the project root:

```powershell
$env:PS2_GODHAND_60FPS = '1'
.\out\build\release\GodHand.exe
```

Keep the frame cap at 60. This selects the game's half-step animation mode rather than doubling the guest clock. Scripted scenes can still run at 30 FPS. If combat slows down, try 1× resolution or remove the variable with `Remove-Item Env:PS2_GODHAND_60FPS` and relaunch. A 60 FPS target does not guarantee sustained 60 FPS.

## Controls and saves

Use a gamepad or keyboard. The default keyboard bindings include **Enter** for Start, **WASD** for movement, **C** for Square, and **V** for Triangle. The game uses PlayStation button prompts.

In SAVE, select a slot, confirm with Cross or Circle, then move from **No** to **Yes** and confirm again. Wait for “Save completed.” Triangle cancels. If an older build left a zero-byte slot, save again. A zero-byte file contains no progress to recover.

The release build stores the virtual memory card in `out/build/release/memcards/mc0/`. Back up this directory before removing `out/` or switching builds.

## Report a problem

[Open an issue](https://github.com/PotatoRecomp/GodHand-PS2Recomp/issues) with the stage, steps to reproduce, GPU, graphics backend, and relevant lines from `out/build/release/logs/godhand.log`. For rendering problems, include the camera angle and a screenshot. Remove personal paths from logs and keep disc images, extracted files, and generated game code out of reports and pull requests.

## Credits

- [God Hand: Rearmed](https://github.com/God-Hand-Rearmed/God-Hand-Rearmed) by K and contributors (GPL-3.0): the 60 FPS fixes (`src/fps60`, generated by `tools/fps60_port.py`), the OPTIONS screen's layout, text and painted titles (`src/options`, `resources/options`), the widescreen camera (`src/widescreen`), and the gameplay, camera, control, roulette, HUD and cheat options (`src/gameplay`, `src/cheats`). Rewritten onto this project's own SDK; no PCSX2 code is used.
- [Chizuui's God Hand: Rearmed fork](https://github.com/Chizuui/God-Hand-Rearmed/tree/android-sdl) (`android-sdl` branch): the earlier Android version of Rearmed, which this port's Android features and its bug report server came from.
- The "Widescreen 16:9" PCSX2 patch for SLUS-21503 by nemesis2000 and Arapapa, and the [godhand60fps](https://github.com/DevSeville/godhand60fps) patch: the addresses the widescreen and 60 FPS work started from.
- Fonts: Archivo Narrow (SIL OFL) and DejaVu Sans; button prompts by Xelu (CC0). Their licences are in `resources/`.

## License

GPL-3.0, see [LICENSE](LICENSE). The SDK under `sdk/` keeps its own licence.

This is an unofficial project, unaffiliated with Capcom or Clover Studio.
