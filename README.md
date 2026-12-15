# God Hand PS2 Recomp

An experimental Windows x64 port of the US PlayStation 2 release of *God Hand* (`SLUS_215.03`). It uses [PS2-ELFRecomp](https://github.com/PotatoRecomp/PS2-ELFRecomp) to compile the game's executable locally.

**You need your own US disc image and access to the private PotatoRecomp SDK.** This repository contains no ISO, extracted game executable, or precompiled game code.

## What works

The Windows build reaches the main menu and Stage 1, “The Beginning”. Testing on Direct3D 12 covered movement, combat, the saloon floor and lighting, and saving to slot 01. The LOAD menu recognized that slot after a restart.

Gameplay defaults to 30 FPS. The Clover intro plays from the disc with its ADX soundtrack. Press Start to skip it. Later stages and a full playthrough remain unverified. Other disc regions are unsupported.

## Build on Windows

Install Git, Visual Studio 2022 or Build Tools with **Desktop development with C++** and a Windows SDK, LLVM for Windows (`clang`, `clang++`, `lld-link`), CMake 3.25 or newer, and Ninja. Install 7-Zip and put `7z.exe` on `PATH` if you want the build script to extract the game executable. The first build downloads dependencies, including SDL and FFmpeg.

### 1. Prepare the source

Run these commands in PowerShell. The SDK revision matters: `sdk.patch` contains the runtime and recompiler changes this port needs. Apply it once to a clean SDK checkout.

```powershell
git clone https://github.com/PotatoRecomp/GodHand-PS2Recomp.git
cd GodHand-PS2Recomp
git clone https://github.com/PotatoRecomp/PS2-ELFRecomp.git sdk
git -C sdk switch --detach 620dd80c3b8b435e5132ed651371c909a62f060e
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

This is an unofficial project, unaffiliated with Capcom or Clover Studio.
