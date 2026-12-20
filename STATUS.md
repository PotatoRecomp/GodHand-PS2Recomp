# God Hand - PS2 Recomp Status

![Status map: PS2 libraries replaced by this port, and how each PS2 part is handled](docs/status.svg)

| Area | Status | Notes |
|---|---|---|
| Boot, menus & Clover intro movie | ![works](https://img.shields.io/badge/-works-brightgreen) | Intro plays from disc with ADX soundtrack; press Start to skip |
| Gameplay & stage overlays | ![works](https://img.shields.io/badge/-works-brightgreen) | Stage overlays run with 60 FPS and option patches applied; `r301` cannon softlock at 60 FPS fixed |
| Gamepad & keyboard | ![works](https://img.shields.io/badge/-works-brightgreen) | Full gamepad and keyboard support |
| Touch controls (Android) | ![works](https://img.shields.io/badge/-works-brightgreen) | Editable layout, scale, opacity, and unified dark UI dialogs |
| In-app game import (Android) | ![works](https://img.shields.io/badge/-works-brightgreen) | Import `.iso` / `.chd` directly from the app without manual folder copying |
| Save & load (`.ps2` memory card) | ![works](https://img.shields.io/badge/-works-brightgreen) | Persistent `mc0/` plus `.ps2` memory card import and export |
| Audio (music, voices, SFX) | ![works](https://img.shields.io/badge/-works-brightgreen) | Separate volume mixers for music, sound effects, and voices |
| 60 FPS mode | ![works](https://img.shields.io/badge/-works-brightgreen) | Opt-in via `OPTIONS > Gameplay`, PC `F10`, or Android Settings; includes adaptive pacing and effect fixes. Scripted scenes can still run at 30 FPS. |
| Smoke & Dust filter | ![works](https://img.shields.io/badge/-works-brightgreen) | `Full` / `Reduced` / `Off` in Graphics settings to reduce heavy smoke, distortion, and multi-pass blur load on mobile GPUs |
| Gameplay options & presets | ![works](https://img.shields.io/badge/-works-brightgreen) | S / E / X / Y Style Switcher, `OPTIONS > PRESETS`, Modern Controls, Free Camera, Camera/FOV presets, Strafing Tiger, Radar Glow, Sprint Traversal, Buck Breaker, Punish Fit, NPC Poses, Modern Roulette Bar, and D-Pad Up/Down God Reel selection |
| Cheats | ![works](https://img.shields.io/badge/-works-brightgreen) | Costume switcher (Original / Devil Hand / Karate / Carnival), Double God Hand, Free God Hand, God Mode, Invincible, All Reels, All Techniques, and Roulette Timer (`Default` / `2x` / `3x` / `Unlimited`) |
| Custom user patches (`.pnach`) | ![works](https://img.shields.io/badge/-works-brightgreen) | Add/import `patch=1,EE,...` patches by category with live ON/OFF toggle on Windows, Android Settings, and in-game `OPTIONS > PATCHES` |
| Modded disc images (USA) | ![works](https://img.shields.io/badge/-works-brightgreen) | Auto-detects modified functions in NTSC-U (`SLUS_215.03`) modded disc images |
| Vulkan & Direct3D 12 | ![works](https://img.shields.io/badge/-works-brightgreen) | Windows (Vulkan / D3D12) and Android (Vulkan with `dualSrcBlend`, persistent `VkPipelineCache`, and dynamic resolution) |
| Direct3D 11 | ![untested](https://img.shields.io/badge/-untested-lightgrey) |  |
| Android on Mali | ![works](https://img.shields.io/badge/-works-brightgreen) | Tested extensively on Redmi 13C (Helio G85 / Mali-G52 MC2) |
| Android on Adreno & PowerVR | ![partial](https://img.shields.io/badge/-partial-yellow) | Adreno proprietary drivers use a safe profile (`Turnip` runs normally); PowerVR runs in compatibility mode (`dualSrcBlend=0`, full-FP32 shader) |
| Auto-Updater & Bug Reporter (Android) | ![works](https://img.shields.io/badge/-works-brightgreen) | `Settings > System > Check for Updates` (GitHub Releases) and `Report a Bug` (uploads logs, settings, and screenshot without saves/ISO) |
| Other disc regions | ![unsupported](https://img.shields.io/badge/-unsupported-red) | NTSC-U (`SLUS_215.03`) only |

Gameplay defaults to 30 FPS. Android builds automatically use profile-guided optimization (`PGO USE`) when a local profile is present.
