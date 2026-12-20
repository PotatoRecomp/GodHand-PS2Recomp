# God Hand - PS2 Recomp

An unofficial native PC (Windows x64) and Android (ARM64) port of the PlayStation 2 version of **God Hand**, with native 60 FPS support, widescreen, higher internal resolution scaling, customizable controls, custom patches, and other enhancements.

This port was created using the [PS2 ELF Recomp](https://github.com/PotatoRecomp/PS2-ELFRecomp) SDK.

> [!IMPORTANT]
> This project is under active development. Gameplay, menus, FMVs, audio, and saves are functional, though minor graphical glitches, GS/SPU2 edge cases, and platform-specific bugs may still occur. See [STATUS.md](STATUS.md) for the full compatibility and progress breakdown.

> [!NOTE]
> This project does not include any game assets. You must provide the files from your own legally acquired NTSC-U copy of the game (`.iso`, `.chd`, or `SLUS_215.03`) to install or build.

## Installation

Prebuilt releases are available on the [Releases page](https://github.com/PotatoRecomp/GodHand-PS2Recomp/releases/tag/v1.0.0).

### Windows
- Extract `GodHand-PC-v1.0.0.zip` and put your NTSC-U game `.iso`, `.chd`, or `SLUS_215.03` in the `assets` folder beside `GodHand.exe`.
- Run `GodHand.exe`. The first start compiles `GodHand.dll` locally for your PC; this only happens once.
- Settings can be adjusted at any time through the Settings overlay, opened with <kbd>F10</kbd> by default, or in `settings.toml` beside the exe.

### Android
- Install the APK (`GodHand-v1.0.0.apk`) and grant **All Files Access** on first launch.
- Use the in-app **Import Game** button, or place your NTSC-U game `.iso` or `.chd` directly inside `/storage/emulated/0/GodHand/`.
- Open the side menu via the on-screen menu button (or use the in-game **OPTIONS** menu) to configure graphics, controls, audio, gameplay, cheats, patches, and system/language settings.

## Features

### Display
- **Display Mode** - Switch between Fullscreen, Borderless, and Windowed on Windows.
- **Widescreen Support** - Multiple aspect ratio presets (including 16:9 and full-screen widescreen) with widescreen HUD layout and 4:3 preservation for menus and movies.
- **Resolution Scale** - Higher internal PS2 resolution scaling on Windows and configurable render percentage with optional Dynamic Resolution on Android.
- **V-Sync, Frame Skip & Frame Rate Cap** - Toggle V-Sync, frame skip, and configurable FPS cap.
- **Debug Overlay** - `Off`, `Minimal` (FPS/VPS/Speed bar), or `Full` (frametime graph, VRAM, primitives, EE/GS/VU/GPU breakdown, and device info).

### Graphics
- **Multiple Backends** - Native Direct3D 12 and Vulkan hardware GS renderers on Windows, and Vulkan on Android (with persistent `VkPipelineCache` and PGO-optimized ARM64 builds).
- **Anti-Aliasing** - `Off`, `FXAA`, `SMAA`, `MSAA 2x`, `MSAA 4x`, `MSAA 2x + FXAA`, and `MSAA 4x + SMAA`.
- **Scaling Filter (AMD FidelityFX)** - `Nearest`, `Bilinear`, `CAS` (Contrast Adaptive Sharpening), and `FSR 1` (EASU + RCAS).
- **Smoke & Dust Filter** - `Full`, `Reduced`, or `Off` to trim heavy smoke particles, distortion, and multi-pass radial blur bandwidth on low-end mobile GPUs.
- **Custom Vulkan Drivers (Android)** - Install and switch custom AdrenoTools Vulkan driver `.zip` packages on Qualcomm Adreno devices.

### Gameplay & Options
- **Native 60 FPS Mode** - Opt-in 60 FPS gameplay with adaptive pacing (plus 30 FPS mode for low-end devices).
- **S / E / X / Y Style Switcher & Presets** - Switch between moveset presets in-game and configure them under `OPTIONS > PRESETS`.
- **Camera & Controls** - Modern Controls, Free Camera, Camera/FOV presets, Strafing Tiger, Radar Glow, Sprint Traversal, Buck Breaker, Punish Fit, NPC Poses, Modern Roulette Bar, and D-Pad Up/Down God Reel selection.
- **Cheats** - Live toggles for Costume switcher (Original / Devil Hand / Karate / Carnival), Double God Hand, Free God Hand, God Mode, Invincible, All Reels, All Techniques, and Roulette Timer (`Default` / `2x` / `3x` / `Unlimited`).
- **Custom User Patches (`.pnach`)** - Add, import, organize by category, and toggle custom `patch=1,EE,...` patches live without restarting across Windows, Android Settings, and in-game `OPTIONS > PATCHES`.
- **In-Game Options Menu** - Integrated directly inside God Hand's native `OPTIONS` menu on both Windows and Android.

### Audio and Video
- **Native Audio Mixing** - 48 kHz stereo mixer via XAudio2 (Windows) and SDL3 (Android) with separate volume sliders for music, sound effects, and voices.
- **MPEG FMV Playback** - Full Sofdec movie playback with ADX audio.

### Textures and Modding
- **Custom Textures & Dumping** - Supports custom texture replacement and texture dumping/snapshots.
- **USA Mod ISO Support** - Automatically detects modified functions in NTSC-U (`SLUS_215.03`) modded disc images.

### Input
- **Controller** - SDL3 support for Xbox, PlayStation, and Switch controllers with rumble.
- **Keyboard** - Rebindable keyboard controls configured through the Settings overlay (<kbd>F10</kbd>).
- **Android Touch Controls** - Customizable on-screen touch controls with adjustable layout, scale, and opacity.

### General
- **Persistent Saves (`.ps2`)** - Memory card saves automatically to `memcards/mc0/` (Windows) and `/storage/emulated/0/GodHand/mc0/` (Android), with `.ps2` memory card import and export.
- **Language (Android)** - English and Indonesian UI localization (`Auto`, `English`, `Indonesia`) selectable from the **System** tab.
- **Auto-Updater (Android)** - Built-in GitHub Releases update check under `Settings > System > Check for Updates`.
- **In-App Bug Reporter (Android)** - `Settings > System > Report a Bug` attaches logs, settings, and a screenshot automatically (no saves or game files).
- **Pause On Focus Loss** - Pauses the game and audio when the window loses focus.

## System Requirements

### Windows (Minimum)
- **OS**: Windows 10 64-bit
- **CPU**: 64-bit x86-64 processor with SSE2 support
- **GPU**: Direct3D 12 or Vulkan 1.1 capable GPU
- **Memory**: 4 GB RAM
- **Storage**: 5 GB for the game disc image, compiled code, and saves

### Android (Minimum)
- **OS**: Android 10+ (ARM64 `arm64-v8a`)
- **GPU**: Vulkan 1.1+ capable GPU (Vulkan 1.3+ recommended)
- **Storage**: 5 GB free space for the game disc image and saves

## Building

### Windows
1. Place the `PS2-ELFRecomp` SDK beside this repository (`../PS2-ELFRecomp`) or inside it as `sdk/`.
2. Put your NTSC-U game `.iso`, `.chd`, or `SLUS_215.03` in the `assets/` folder.
3. Install Visual Studio 2022+ with **Desktop development with C++**, **C++ Clang tools for Windows** (or LLVM for Windows), and **C++ CMake tools for Windows** (plus Ninja).
4. Run `build_pc.bat` (or `build_pc.bat debug` for a debug build).

### Android
1. Ensure the recompiled C++ sources are generated (`generated/game/`) and JDK 17/21, the Android SDK/NDK, and Gradle are configured.
2. From the repository root, run:
   ```bat
   build_android.bat v1.0.0
   ```
3. The APK is output to `android/app/build/outputs/apk/release/app-release.apk`.

## Community & Support

- **Donate / Support**: https://sociabuzz.com/chizuui/tribe
- **Discord (Potato Recomp)**: https://discord.gg/QUMGWeJDbr
- **Telegram Chat**: https://t.me/indonesiarecompcomunity
- **Telegram Channel**: https://t.me/potatorecomp

## Credits

- [God Hand: Rearmed](https://github.com/God-Hand-Rearmed/God-Hand-Rearmed) by K and contributors (GPL-3.0): 60 FPS fixes, OPTIONS screen layout/assets, widescreen camera, and gameplay/camera/control/preset/roulette/HUD/cheat options.
- [Chizuui's God Hand: Rearmed fork](https://github.com/Chizuui/God-Hand-Rearmed/tree/android-sdl): earlier Android work and bug report server.
- Widescreen and 60 FPS research by nemesis2000, Arapapa, and DevSeville (`godhand60fps`).
- Fonts: Archivo Narrow (SIL OFL) and DejaVu Sans; button prompts by Xelu (CC0).

## License

GPL-3.0, see [LICENSE](LICENSE). The SDK under `sdk/` keeps its own license.

This is an unofficial project, unaffiliated with Capcom or Clover Studio.
