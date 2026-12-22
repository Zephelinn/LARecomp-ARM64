<p align="center"><img src="documentation/images/banner.png" alt="LARecomp-ARM64" width="1280"></p>

# LARecomp-ARM64

> [!CAUTION]
> At this point, I'm not granting permission to use LARecomp's features in your own recomps. Once we officially launch, feel free to use our code as a reference, but please don't copy and paste our code.
> Contributions to the repository are welcome.

LARecomp-ARM64 is a fork of [mzzvxm/LARecomp](https://github.com/mzzvxm/LARecomp), the static recompilation of
**Midnight Club: Los Angeles (Complete Edition)** for the Xbox 360. All credit for LARecomp goes to its authors (see
[Credits](#credits)). LARecomp is built on the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) by Tom Clay and
contributors, which carries code derived from [Xenia](https://xenia.jp).

Static recompilation translates the PowerPC code in the game's `default.xex` into C++ that is compiled for the host.
There is no emulator or interpreter in the loop; file I/O, GPU commands, audio and threading go through the ReXGlue
runtime.

This fork adds:

- an Android ARM64 build (`libmain.so` in an APK, SDL3, Vulkan);
- the native Plume renderer path on Android (`mcla_gpu = true`);
- frame generation;
- Snapdragon Game Super Resolution 1 (SGSR1) and AMD FSR1 with RCAS as upscalers;
- loading of custom Vulkan drivers (Turnip) on Android;
- experimental System Link between devices;
- a build-your-own kit that turns your own copy of the game into a Windows executable or an Android APK on your PC.

This repository contains no game code, no recompiled output and no game assets. You need your own legally obtained
copy of the game.

## Platforms

| platform | status |
| --- | --- |
| Windows x64 | supported (upstream's platform) |
| Android ARM64 (Android 11+, Vulkan, a controller) | tested on an AYN Odin 3 (Snapdragon 8 Elite, Adreno 830); also ran on a Galaxy S22+ (Adreno 730) with a Turnip driver |
| Linux | no kit; a Linux x86-64 host builds the Android APK from source (see Build from source). A Linux PC build is not tested |

There are no touch controls on Android yet.

## Features (Android measurements from [documentation/ANDROID.md](documentation/ANDROID.md))

| feature | state |
| --- | --- |
| Native renderer (Plume, `mcla_gpu = true`) | about 60 fps (the cap) while driving on the Odin 3 with a Turnip driver |
| Xenos path (the SDK's GPU emulation) | 29-30 fps while driving on the Odin 3 after the optimizations listed in ANDROID.md; the first build ran 3D scenes at 5 to 9 fps |
| Frame generation | measured 56 -> 111 fps on screen on the title/attract screen with a 60 fps cap, about 1.3 ms of GPU time per generated frame; known artifacts around moving cars |
| Snapdragon GSR1 | upscaler on the present pass |
| FSR1 + RCAS | upscaler and sharpening on the present pass |
| Turnip driver loading | a driver package in `files/drivers/` is loaded through libadrenotools; on the Galaxy S22+ the phone's own driver fails every pipeline and Turnip renders |
| System Link | experimental. ANDROID.md records one session between two devices (Odin 3 and Galaxy S22+) on one WiFi network. The Windows kit build was not tested in a race: a relay and two clients on one PC started, but no session was opened |

Known issues on Android: red and green lines on car body edges facing the sun (also seen on PC), and no touch
controls. Upstream's known issues are in [upstream's README](https://github.com/mzzvxm/LARecomp#known-issues).

## Install with the kit

The kit is `LARecomp-Kit-<ver>-windows-x64.zip`. It contains no game code. It builds the game from your copy on your
PC:

1. Unpack the zip and run `lakit.exe`.
2. Point it at your own Midnight Club: Los Angeles Complete Edition Xbox 360 ISO, or at a folder that holds
   `default.xex` and the `xarchive_*.rpf` archives.
3. The kit extracts the files, recompiles `default.xex` (ReXGlue codegen), compiles the result with the bundled
   Clang, builds the shader pack from your copy of the game, and produces `larecomp.exe`.

Microsoft's C runtime and Windows SDK headers and libraries are taken from an installed Visual Studio or Build Tools,
or the kit downloads them from Microsoft (with xwin) after you accept Microsoft's licence. They are not in the kit.

For Android, the kit downloads the Android NDK from Google after you accept Google's Android SDK licence, builds an
APK signed with a key generated on your PC, and can install it on a connected device with adb.

Commands (`lakit help` lists all options):

```
lakit                                     asks for the game and what to build
lakit pc  --game D:\MCLA.iso              build data\LARecomp\larecomp.exe
lakit apk --game D:\MCLA.iso              build data\android\LARecomp-ARM64-<ver>.apk
lakit play                                start the PC build
lakit extract D:\MCLA.iso D:\MCLA         extract the disc image only
```

| option | default | what |
| --- | --- | --- |
| `--data <folder>` | `data` next to `lakit.exe` | where the build, the downloads and the signing key go |
| `--msvc auto\|system\|download` | `auto` | Microsoft's C++ libraries from Visual Studio 2022 17.14 or newer / Build Tools, or downloaded with xwin (CRT 14.44, Windows SDK 10.0.26100) |
| `--accept-microsoft-license` | off | agree to Microsoft's terms for that download without a prompt |
| `--ndk <folder>`, `--ndk-zip <file>` | download | Android NDK r30 to use (the zip is checked by SHA-256) |
| `--accept-android-sdk-license` | off | agree to Google's terms for the NDK download without a prompt |
| `--install` | off | APK: install with adb and copy the game files to the device |
| `--jobs <n>` | all cores | parallel compiles |

Measured on a Ryzen 9 5950X (16 cores) with the game on an SSD, fresh kit folder, Microsoft libraries downloaded:
2 min 37 s in all: codegen 15 s, shader pack 40 s, download and unpack of Microsoft's libraries about 70 s,
compiling and linking 30 s. An APK build with a local NDK zip took 2 min 46 s with 8 compile jobs. A PC build uses about
1 GB in the data folder, plus 6.2 GB for a copy of the game files when they are on another drive (on the same drive
they are hard-linked).

The APK is signed with an APK Signature Scheme v2 key (ECDSA P-256) that the kit makes on the first APK build and
keeps in `data\signing\`. Keep that folder: Android installs an update only when it is signed with the same key.
The kit's APK uses the package name `org.larecomp.android`, the same as the `android-v0.1` release, which has a
different signing key: uninstall that app first (its saves in `Android/data/org.larecomp.android` are removed with it).

On the device, the game files go to `Android/data/org.larecomp.android/files/game/` and the kit's
`data\android\android-files\assets` folder to `.../files/assets/`
([documentation/ANDROID.md](documentation/ANDROID.md#files-on-the-device)).

## RecompLauncher

The kit zip carries a `recomplauncher.json` for [RecompLauncher](https://recomplauncher.com): the launcher asks for
the disc image or game folder, runs `lakit prepare` without a window and starts the built game. LARecomp-ARM64 is not
in RecompLauncher's catalog yet.

## Build from source

### Windows

You need the ReXGlue SDK 0.10.0, CMake 3.25 or newer, Clang (from LLVM or Visual Studio; MSVC does not build this),
Ninja, and the game files extracted from your disc (`default.xex` and the `xarchive_*.rpf` archives).

1. Initialise the submodules (`thirdparty/plume`, `thirdparty/dxc-bin`) and apply this fork's Plume changes:
   `git -C thirdparty/plume apply ../../android/plume-larecomp-arm64.patch` (made against Plume `265dba3`).
2. Run codegen with the manifest: `rexglue codegen larecomp_manifest.toml` (it reads `../MCLA_Game_Files/default.xex`).
3. Build:
   ```
   cmake --preset win-amd64-relwithdebinfo .
   cmake --build out/build/win-amd64-relwithdebinfo
   ```
4. Run `out/build/win-amd64-relwithdebinfo/larecomp.exe` with `REX_LOG_LEVEL=warn`.

Game data lookup, settings and environment variables are described in upstream's README and in
[documentation/RUNNING.md](documentation/RUNNING.md).

### Android

A Linux x86-64 build host with NDK r30, Android SDK build-tools 35 and platform 35, JDK 17, the prebuilt linux-amd64
ReXGlue SDK 0.10.0 (for codegen) and your own `default.xex`. The ReXGlue SDK v0.10.0 source needs
[`android/rexglue-sdk-0.10.0-android.patch`](android/rexglue-sdk-0.10.0-android.patch) (`git apply`), and Plume needs
[`android/plume-larecomp-arm64.patch`](android/plume-larecomp-arm64.patch). Then:

```
BUILD_TYPE=Release android/scripts/build-sdk-android.sh             # SDK runtime + GPU plugin
BUILD_TYPE=Release android/scripts/build-larecomp-android.sh all    # codegen + libmain.so
BUILD_TYPE=Release android/scripts/build-apk.sh                     # out/larecomp-release.apk
```

The folder layout, the environment variables and the device-side files are in
[documentation/ANDROID.md](documentation/ANDROID.md#building).

## Credits

Upstream's credits, as written in [mzzvxm/LARecomp](https://github.com/mzzvxm/LARecomp)'s README:

**[mzzvxm](https://github.com/mzzvxm)**, author and maintainer of **[LARecomp](https://github.com/mzzvxm/larecomp)**, the original static recompilation of Midnight Club: Los Angeles, in development since 2025. This repository is the LARecomp project: the ReXGlue port, the in-game pause menu and settings system, the ISO install wizard, save porting from Xenia and RPCS3, custom music, Discord Rich Presence, the mod loader, and the bulk of the engine hook work.

Also the custom ReXGlue build LARecomp is developed against, which is not published yet. Its rendering fixes are what removed the broken car body reflections and the intermittent HUD glitches, leaving dithered alpha as the only rendering issue outstanding.

**[BadassBaboon](https://github.com/BadassBaboon)** and the **[midnightclub fork](https://github.com/BadassBaboon/midnightclub)**.

Frame timing and high-frame-rate work, developed in the fork and carried into LARecomp:

- Real frame delta injection. The 2x speed bug needed hooks on **two** fixed-timestep paths, not the one the Xenia patch addresses, and it had to keep the timer reset guard that the Xenia patch skips. Dropping that guard caused a loud audio blowout.
- Frame pacing. Identifying the 15.625 ms grid as Windows timer granularity, and establishing that both `timeBeginPeriod(1)` and vsync off are required.
- The wall-clock frame limiter, deliberately not vblank-based so pacing stays continuous.
- Continuous-time chase camera, chassis roll and ground depth smoothing.
- Ambient traffic and pedestrian density tuning, with the corrected `mcAmbientDensityTuning` field offsets.
- Texture cache sizing that takes `texture_cache_misses` to zero.

Fixes made directly in LARecomp:

- **Unclickable setup wizards.** ReXGlue moved windowing and input to SDL3, but the ISO installer and the save import wizard still pumped messages with Win32 `PeekMessageW`, which never drains SDL3's event queue. ImGui received no mouse events at all, so the buttons did nothing.
- **Access violation on the aspect ratio patch.** `flt_8201E7EC` sits in `.rdata`, which the XEX loader maps read-only. Once `g_guest_mem` was actually populated, the patch stopped exiting early and wrote straight into a read-only page. It now unprotects the page first.
- **Ambient density tuning did nothing.** The hook was placed after the `density_tuning.xml` parse, on a code path that never executes. Moved to the constructor epilogue at `0x826F5CA0`, where all 32 zones apply.
- **Pause menu crash on SAVE SETTINGS.** The custom row installer clears the list's table-source pointer, and the game's menu update path dereferences it without a null check.
- **Settings that disabled each other.** The FPS cap and the city LOD slider were gated behind the frame delta option, so turning that off silently switched both off too. The option was also named "60 FPS" while sitting directly above "FPS LIMIT"; it is now REAL FRAME DELTA.
- **Save button replaced with auto-save**, since every setting already applied immediately and the button existed only to write the file.
- **Log noise.** A routine "entry not found, create it" branch logged at warning level, producing about 180 warnings per session and burying the real ones. Now 10.
- **Clean builds were broken.** `enable_language(RC)` picked Microsoft `rc.exe`, which cannot parse clang's line markers and fails with `RC2019`.
- Frame-time instrumentation, and the diagnosis of the vblank interrupt storm behind the long-session frame rate collapse.
- **D3D fence spin-wait throttling (`Patch_FenceSpinThrottle`).** Replaced the unconstrained PowerPC pipeline NOP busy-wait loop (`mr r31, r31`) in `sub_82412F98` (called by `D3DDevice_BlockOnFence`) with host CPU yielding (`YieldProcessor()` and adaptive `SwitchToThread()`), dropping Render Thread CPU load from 98.8% to 82.2% during fence waits.
- **Single-tile un-tiled rendering (`Patch_SingleTile` & `Patch_EdramLimit`).** Raised the internal EDRAM budget clamp from 2,048 tiles (10 MB console limit) to 4,096 tiles (20 MB ReXGlue limit). Guarded `Patch_SingleTile` to strictly target the main scene framebuffer (`r17 == 0`) while leaving offscreen passes native (`r17 != 0`), eliminating 2–3× multi-tile splitting overhead and yielding a 1.5× to 1.6× FPS boost (+15 to +27 FPS in dense areas) without breaking the pause menu or orbital camera.
- **Elimination of PM4 profiler overhead in ReXGlue SDK.** Identified and eliminated ~480,000 `QueryPerformanceCounter` calls per second (`PROFILE_SCOPE_US`) issued on every PM4 packet in `rexgpu-xenos`, which consumed 25.1% CPU of the bottleneck `GPU Commands` thread. Compiling out perf counters recovered this overhead, lifting dense area framerates into the 80–88+ FPS bracket.
- **Adaptive texture cache limits & D3D12 primary buffer submission.** Replaced hardcoded texture cache overrides with a universally safe 2560 MB soft / 4096 MB hard baseline that prevents VRAM exhaustion on 6 GB and 8 GB GPUs while respecting user TOML overrides on high-VRAM cards (12 GB–24 GB). Enabled `d3d12_submit_on_primary_buffer_end = true` to allow asynchronous overlap of GPU rendering with CPU command recording, smoothing out pipeline bubbles.
- **Guest profiler 144 FPS / GPU Commands call-stack sampling.** Added `profile_gpu_commands.ps1` helper for targeting `GPU Commands` with `RtlVirtualUnwind` stack sampling at 144 FPS / 7.0ms threshold.

**[Foxxyyy](https://github.com/Foxxyyy)**, for reverse-engineering work on **[CodeX.Games.MCLA](https://github.com/Foxxyyy/CodeX.Games.MCLA)**: the RAGE `RSC5` resource format, type layouts and string databases behind the typed structures used here.

**[ReXGlue Team](https://github.com/rexglue/rexglue)**, for the Xbox 360 static recompilation toolkit and runtime.

**Rockstar San Diego**, who made the game.

This fork also builds on:

- **[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk)**, by Tom Clay and contributors, with portions derived from
  **[Xenia](https://xenia.jp)** (Ben Vanik and Xenia project contributors).
- **[Plume](https://github.com/renderbag/plume)** (renderbag and contributors), through mzzvxm's fork.
- **[XenosRecomp](https://github.com/hedge-dev/XenosRecomp)** (hedge-dev and contributors), through mzzvxm's fork.
- **Snapdragon Game Super Resolution** (Qualcomm Innovation Center).
- **AMD FidelityFX Super Resolution 1** (Advanced Micro Devices).
- **[libadrenotools](https://github.com/bylaws/libadrenotools)** (bylaws).
- **Turnip**, the Mesa Vulkan driver for Adreno GPUs, and the people who publish Android builds of it.

Licences of all third-party components are listed in [THIRD_PARTY.md](THIRD_PARTY.md).

## Legal

This project is not affiliated with or endorsed by Rockstar Games, Take-Two Interactive, Microsoft or Qualcomm. Midnight
Club and Midnight Club: Los Angeles are trademarks of their respective owners. No game code or game assets are in this
repository or in the kits. You need your own legally obtained copy of the game.
