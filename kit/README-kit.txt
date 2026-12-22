LARecomp-ARM64 build kit (Windows x64)
======================================

This kit builds Midnight Club: Los Angeles Complete Edition (Xbox 360) for Windows, or as an APK for
Android (arm64), from your own copy of the game. The kit holds no game code and no game data: your
default.xex is recompiled on this computer, and the shader pack is made from your xarchive_cache.rpf.

You need
- Your copy of the game: the disc image (.iso), or a folder holding default.xex and the xarchive_*.rpf
  files (what the Xbox 360 disc holds).
- Windows 10/11 x64, a CPU with x86-64-v2 (SSE4.2), about 1 GB free disk space plus 6.2 GB when the game
  files are on another drive than the kit (on the same drive they are hard-linked, not copied).
- Microsoft's C++ libraries and the Windows SDK. Either install "Visual Studio Build Tools" with the
  "Desktop development with C++" workload, or let the kit download them from Microsoft with xwin
  (about 400 MB; you accept Microsoft's license terms for them).
  Visual Studio must be 2022 17.14 (MSVC 14.44) or newer: the prebuilt libraries are compiled against
  MSVC 14.44, and an older C++ library fails at link time.
- For the APK: Android NDK r30. The kit downloads it from Google (about 730 MB, checked by SHA-256)
  after you accept Google's terms, or uses one you give it with --ndk / --ndk-zip.

Start it
- Double-click lakit.exe, drop your .iso or game folder on the window, press Enter, pick 1 (PC),
  2 (APK) or 3 (both).
- Or from a terminal:
    lakit pc  --game D:\MCLA.iso
    lakit apk --game D:\MCLA.iso
    lakit play
- Everything is written to the "data" folder next to lakit.exe (change it with --data <folder>):
    data\LARecomp\larecomp.exe          the PC game, with the game files next to it
    data\android\LARecomp-ARM64-*.apk   the APK, signed with a key made on this PC
    data\android\android-files\         copy this to the phone (see below)
    data\signing\                       your APK signing key: keep it, every update must use the same key

Android
- Install the APK (adb install, or copy it to the device). Copy your game files (default.xex and the
  xarchive_*.rpf files) and data\android\android-files\assets to the folder the app names on first start.
- The port is tested on an AYN Odin 3 (Snapdragon 8 Elite). An APK built by this kit release was checked
  (signature, alignment) but not run on a device before release. Package name org.larecomp.android: an
  installed android-v0.1 APK has another signing key and must be uninstalled first.

Times measured on a 16-core Ryzen 9 5950X, game on an SSD, fresh kit folder: PC build 2 min 37 s (codegen
15 s, shader pack 40 s, Microsoft library download about 70 s, compile and link 30 s); APK build 2 min 46 s
with 8 compile jobs and a local NDK zip.

Licences: LICENSES\ (third-party components) and LICENSES\THIRD_PARTY.md. The kit's tools and libraries
are built from public sources: LARecomp-ARM64 (fork of mzzvxm/LARecomp), ReXGlue SDK, LAR-XenosRecomp,
Plume, SDL3, fmt, spdlog, zlib, libmspack, LLVM (clang, lld), xwin.
