# God Hand PS2 Recomp

![Status: experimental](https://img.shields.io/badge/status-experimental-orange)
![Platform: Windows x64](https://img.shields.io/badge/platform-Windows%20x64-0078D6)
![Renderer: Direct3D 12](https://img.shields.io/badge/renderer-Direct3D%2012-555555)
![Disc: SLUS-21503 (US)](https://img.shields.io/badge/disc-SLUS--21503%20(US)-1f6feb)
![Progress: Stage 1](https://img.shields.io/badge/progress-Stage%201-yellowgreen)

An experimental Windows x64 port of the US PlayStation 2 release of *God Hand* (`SLUS_215.03`). It uses [PS2-ELFRecomp](https://github.com/PotatoRecomp/PS2-ELFRecomp) to compile the game's executable locally.

**You need your own US disc image and access to the private PotatoRecomp SDK.** This repository contains no ISO, extracted game executable, or precompiled game code.

## Status

![Status map: PS2 libraries replaced by this port, and how each PS2 part is handled](docs/status.svg)

| Area | Status | Notes |
|---|---|---|
| Boot and main menu | ![works](https://img.shields.io/badge/-works-brightgreen) | |
| Clover intro movie | ![works](https://img.shields.io/badge/-works-brightgreen) | Plays from the disc with its ADX soundtrack. Press Start to skip. |
| Stage 1, “The Beginning” | ![works](https://img.shields.io/badge/-works-brightgreen) | Movement, combat, saloon floor and lighting |
| Gamepad and keyboard | ![works](https://img.shields.io/badge/-works-brightgreen) | |
| Save and load | ![works](https://img.shields.io/badge/-works-brightgreen) | Slot 01 saved and was recognized by LOAD after a restart |
| Music | ![works](https://img.shields.io/badge/-works-brightgreen) | |
| Sound effects | ![partial](https://img.shields.io/badge/-partial-yellow) | Most effects play. Some may be missing. |
| Character voices and dialog | ![works](https://img.shields.io/badge/-works-brightgreen) | |
| Textures in combat | ![partial](https://img.shields.io/badge/-partial-yellow) | Gene, the floor and the HUD can turn white for about a second |
| 60 FPS mode | ![partial](https://img.shields.io/badge/-partial-yellow) | Opt-in. Combat runs at about 60 FPS on a GeForce MX350 laptop. |
| Stage code (overlay modules) | ![partial](https://img.shields.io/badge/-partial-yellow) | The `qmtc2` crash is fixed but not yet retested on the stage where it occurred |
| Later stages and full playthrough | ![untested](https://img.shields.io/badge/-untested-lightgrey) | |
| Vulkan and Direct3D 11 | ![untested](https://img.shields.io/badge/-untested-lightgrey) | Only Direct3D 12 has been tested, on Intel UHD Graphics and a GeForce MX350 |
| Other disc regions | ![unsupported](https://img.shields.io/badge/-unsupported-red) | Unsupported |

Gameplay defaults to 30 FPS.

## Build on Windows

Install Git, Visual Studio 2022 or Build Tools with **Desktop development with C++** and a Windows SDK, LLVM for Windows (`clang`, `clang++`, `lld-link`), CMake 3.25 or newer, and Ninja. Install 7-Zip and put `7z.exe` on `PATH` if you want the build script to extract the game executable. The first build downloads dependencies, including SDL and FFmpeg.

### 1. Prepare the source

Run these commands in PowerShell. The SDK revision matters: `sdk.patch` contains the runtime and recompiler changes this port needs. Apply it once to a clean SDK checkout.

```powershell
git clone https://github.com/PotatoRecomp/GodHand-PS2Recomp.git
cd GodHand-PS2Recomp
git clone https://github.com/PotatoRecomp/PS2-ELFRecomp.git sdk
git -C sdk switch --detach 2be3decaff3bafcb894638b648b33c40a52241e4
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

- [God Hand: Rearmed](https://github.com/God-Hand-Rearmed/God-Hand-Rearmed) by K and contributors (GPL-3.0): the 60 FPS fixes (`src/fps60`, generated by `tools/fps60_port.py`), the OPTIONS screen's layout, text and painted titles (`src/options`, `resources/options`), and the widescreen camera (`src/widescreen`). Ported onto this project's own SDK; no PCSX2 code is used.
- The "Widescreen 16:9" PCSX2 patch for SLUS-21503 by nemesis2000 and Arapapa, and the [godhand60fps](https://github.com/DevSeville/godhand60fps) patch: the addresses the widescreen and 60 FPS work started from.
- Fonts: Archivo Narrow (SIL OFL) and DejaVu Sans; button prompts by Xelu (CC0). Their licences are in `resources/`.

## License

GPL-3.0, see [LICENSE](LICENSE). The SDK under `sdk/` keeps its own licence.

This is an unofficial project, unaffiliated with Capcom or Clover Studio.
