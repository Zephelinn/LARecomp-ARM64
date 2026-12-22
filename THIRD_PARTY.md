# Third-party components

This file lists the software that LARecomp-ARM64, its build-your-own kits and the APKs the kits build are made of or
use. Licence identifiers are SPDX. "Used in" means: **source** (this repository, its submodules or its patches),
**Windows kit** (`LARecomp-Kit-<ver>-windows-x64.zip`), **Linux kit** (if built), **APK** (the Android package the kit
builds on your PC). Full licence texts are in each component's own source tree; the kits carry them next to the
binaries.

Version notes: SDK submodules are the commits the ReXGlue SDK v0.10.0 release (`c94f5eb`) pins.

## LARecomp and the runtime

| component | version / commit | licence | used in | link |
| --- | --- | --- | --- | --- |
| LARecomp (upstream) | fork base `ee94821` (merges mzzvxm/LARecomp `main`) | **none stated**: upstream has no licence file; all rights reserved by its authors. This fork redistributes it with credit. Upstream's README asks that its code not be copied into other recompilations. | source, Windows kit, Linux kit, APK | https://github.com/mzzvxm/LARecomp |
| LARecomp fonts (`assets/fonts/*.ttf`) | from upstream | upstream, licence not stated | source, Windows kit, Linux kit, APK | https://github.com/mzzvxm/LARecomp |
| ReXGlue SDK | v0.10.0 (`c94f5eb`) + `android/rexglue-sdk-0.10.0-android.patch` | BSD-3-Clause (copyright Tom Clay; portions derived from Xenia) | Windows kit (`rexglue.exe`, `rexruntime.dll`, `rexgpu-xenos.dll`), Linux kit, APK (runtime, GPU plugin) | https://github.com/rexglue/rexglue-sdk |
| Xenia (code inside the ReXGlue SDK and ports in `src/gpu`) | via the SDK | BSD-3-Clause (copyright Ben Vanik and Xenia project contributors) | Windows kit, Linux kit, APK | https://github.com/xenia-project/xenia |
| Plume | mzzvxm/plume `265dba3` + `android/plume-larecomp-arm64.patch` (fork of renderbag/plume) | MIT (copyright renderbag and contributors) | source (submodule), Windows kit, Linux kit, APK | https://github.com/mzzvxm/plume, https://github.com/renderbag/plume |
| XenosRecomp | mzzvxm/LAR-XenosRecomp (fork of hedge-dev/XenosRecomp) + the kit's patch | MIT (copyright hedge-dev and contributors) | Windows kit, Linux kit (shader pack build) | https://github.com/hedge-dev/XenosRecomp |

## ReXGlue SDK submodules and vendored code

| component | version / commit | licence | used in | link |
| --- | --- | --- | --- | --- |
| SDL3 | 3.5.0 (`8bf3b72`) | Zlib | Windows kit, Linux kit, APK (static in the SDK runtime) | https://github.com/libsdl-org/SDL |
| SDL3 Android Java sources (`android-project/.../org/libsdl/app`) | same as SDL3 | Zlib | APK | https://github.com/libsdl-org/SDL |
| fmt | 12.1.0 (`407c905`) | MIT | Windows kit, Linux kit, APK | https://github.com/fmtlib/fmt |
| spdlog | 1.17.0 (`79524dd`) | MIT | Windows kit, Linux kit, APK | https://github.com/gabime/spdlog |
| libmspack (LZX decoder `lzxd.c` only) | `3059077` | LGPL-2.1-only (`COPYING.LIB`) | Windows kit, Linux kit, APK (static inside the SDK runtime library); Windows kit `rpf_dump` (see LGPL notes) | https://github.com/kyz/libmspack |
| FFmpeg (libavcodec, libavutil; decoders mp3, mp3float, wmapro, wmav2, xmaframes only) | 4.4 (`0604b46`) | LGPL-2.1-or-later (no GPL components enabled) | Windows kit, Linux kit, APK (static inside the SDK runtime library) | https://ffmpeg.org |
| glslang | `f4f1d8a` | BSD-3-Clause AND BSD-2-Clause AND MIT AND Apache-2.0 (per its `LICENSE.txt`) | Windows kit, Linux kit, APK (GPU plugin) | https://github.com/KhronosGroup/glslang |
| SPIRV-Tools | `9a49b08` | Apache-2.0 | Windows kit, Linux kit, APK | https://github.com/KhronosGroup/SPIRV-Tools |
| SPIRV-Headers | `29981f6` | MIT (Khronos) | Windows kit, Linux kit, APK | https://github.com/KhronosGroup/SPIRV-Headers |
| Vulkan-Headers | 1.4.357 (`e3b1eec`); Plume carries its own copy | Apache-2.0 OR MIT | Windows kit, Linux kit, APK | https://github.com/KhronosGroup/Vulkan-Headers |
| Vulkan-Loader | `5f157b6` | Apache-2.0 | Windows kit, Linux kit | https://github.com/KhronosGroup/Vulkan-Loader |
| VulkanMemoryAllocator | 3.3.0 (`1d8f600`); Plume carries its own copy | MIT (AMD) | Windows kit, Linux kit, APK | https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator |
| Dear ImGui | 1.92.5 (`6d910d5`) | MIT | Windows kit, Linux kit, APK | https://github.com/ocornut/imgui |
| toml++ | `3017243` | MIT | Windows kit, Linux kit, APK | https://github.com/marzer/tomlplusplus |
| xxHash | 0.8.3 (`e626a72`); XenosRecomp carries its own copy | BSD-2-Clause | Windows kit, Linux kit, APK | https://github.com/Cyan4973/xxHash |
| SIMDe | 0.8.2 (`71fd833`) | MIT | APK (vector code to NEON), Linux kit | https://github.com/simd-everywhere/simde |
| utfcpp | `63d64de` | BSL-1.0 | Windows kit, Linux kit, APK | https://github.com/nemtrif/utfcpp |
| CLI11 | 2.6.1 (`bfffd37`) | BSD-3-Clause | Windows kit, Linux kit (`rexglue`) | https://github.com/CLIUtils/CLI11 |
| o1heap | 3.0.0 (`388a73f`) | MIT | Windows kit, Linux kit, APK | https://github.com/pavel-kirienko/o1heap |
| inja | `7d1b460` | MIT | Windows kit, Linux kit (`rexglue` codegen templates) | https://github.com/pantor/inja |
| nlohmann/json | 3.11.3, vendored inside inja (`third_party/include/nlohmann/json.hpp`) | MIT | Windows kit, Linux kit (`rexglue`) | https://github.com/nlohmann/json |
| PowerPC disassembler (`thirdparty/disasm`, from GNU binutils `ppc-dis.c`) | as vendored in the SDK | GPL-2.0-or-later | Windows kit, Linux kit (`rexglue` codegen only; not in the runtime or the APK) | https://www.gnu.org/software/binutils/ |
| Tracy | `05cceee` | BSD-3-Clause | source only (off unless `REXGLUE_ENABLE_TRACY`) | https://github.com/wolfpld/tracy |
| aes_128 | as vendored | MIT (LuoPeng) | Windows kit, Linux kit, APK | https://github.com/rexglue/rexglue-sdk |
| cppDES (`thirdparty/crypto/des`) | as vendored | MIT (Faraz Fallahi) | Windows kit, Linux kit, APK | https://github.com/fffaraz/cppDES |
| TinySHA1, rijndael, rc4, sha256 (`thirdparty/crypto`) | as vendored | per file headers (TinySHA1 is derived from Boost, BSL-1.0; rijndael-alg-fst is public domain) | Windows kit, Linux kit, APK | https://github.com/rexglue/rexglue-sdk |
| tiny-AES-c | as vendored | Unlicense (per upstream; no licence text vendored in the SDK) | Windows kit, Linux kit, APK | https://github.com/kokke/tiny-AES-c |
| disruptorplus | as vendored | MIT (per upstream; no licence text vendored in the SDK) | Windows kit, Linux kit, APK | https://github.com/lewissbaker/disruptorplus |
| DXBCChecksum (AMD), `pe_image.h` (Microsoft), `renderdoc_app.h`, `stb_image.h` | as vendored from Xenia | per file headers (renderdoc_app.h MIT; stb_image public domain or MIT; the others carry their authors' copyright notices only) | Windows kit, Linux kit | https://github.com/xenia-project/xenia |
| DXC API headers (`thirdparty/dxc`) | DirectXShaderCompiler `6b6f402` | NCSA (University of Illinois/NCSA Open Source License) | source | https://github.com/microsoft/DirectXShaderCompiler |

## In this repository (`thirdparty/`, `android/compat`, `assets/`)

| component | version / commit | licence | used in | link |
| --- | --- | --- | --- | --- |
| AMD FidelityFX Super Resolution 1 (`thirdparty/ffx-fsr1`) | `a21ffb8` | MIT (AMD) | source, Windows kit, Linux kit, APK (compiled shaders) | https://github.com/GPUOpen-Effects/FidelityFX-FSR |
| Snapdragon Game Super Resolution 1 (`thirdparty/sgsr1`) | `d926f07` | BSD-3-Clause (Qualcomm Innovation Center) | source, Windows kit, Linux kit, APK (compiled shaders) | https://github.com/SnapdragonGameStudios/snapdragon-gsr |
| NVIDIA FXAA 3.11 (`thirdparty/fxaa`) | from Xenia `95a5c3e` | BSD-3-Clause (NVIDIA) | source, Windows kit, Linux kit, APK | https://github.com/xenia-project/xenia |
| SMAA (`thirdparty/smaa`) | as vendored | MIT (Jimenez, Echevarria, Masia, Navarro, Gutierrez) | source, Windows kit, Linux kit, APK | https://github.com/iryoku/smaa |
| Monocypher (`thirdparty/monocypher`) | 4.0.3 | CC0-1.0 OR BSD-2-Clause | source, Windows kit, Linux kit, APK | https://monocypher.org |
| DirectX-Headers `dxgiformat.h` (`android/compat`) | as vendored | MIT (Microsoft) | source, APK | https://github.com/microsoft/DirectX-Headers |
| SDL_GameControllerDB (`assets/gamecontrollerdb.txt`) | as vendored by upstream | Zlib | source, Windows kit, Linux kit, APK | https://github.com/mdqinc/SDL_GameControllerDB |
| D3D12 Agility SDK runtime (`assets/D3D12/D3D12Core.dll`) | 1.619.3.0 | Microsoft proprietary (DirectX 12 Agility SDK licence; D3D12Core.dll is a listed redistributable). No licence text is in the repository. | source (from upstream), Windows kit | https://devblogs.microsoft.com/directx/directx12agility/ |
| DXC binaries (`assets/D3D12/dxcompiler.dll`, `dxil.dll`; `thirdparty/dxc-bin`, renderbag/dxc-bin `737ac9f`) | as shipped by renderbag/dxc-bin | `dxcompiler.dll`, `dxc.exe`: NCSA (LLVM-based); `dxil.dll`: Microsoft proprietary, redistributable under Microsoft's DXC release licence. `thirdparty/dxc-bin` contains **no licence files**. | source, Windows kit, Linux kit (shader compilation) | https://github.com/microsoft/DirectXShaderCompiler, https://github.com/renderbag/dxc-bin |

## Plume's bundled code (`thirdparty/plume/contrib`)

| component | version / commit | licence | used in | link |
| --- | --- | --- | --- | --- |
| volk | as vendored by Plume | MIT | Windows kit, Linux kit, APK | https://github.com/zeux/volk |
| D3D12MemoryAllocator | as vendored by Plume | MIT (AMD) | Windows kit | https://github.com/GPUOpen-LibrariesAndSDKs/D3D12MemoryAllocator |
| VulkanMemoryAllocator, Vulkan-Headers | as vendored by Plume | MIT; Apache-2.0 OR MIT | Windows kit, Linux kit, APK | see above |
| metal-cpp | as vendored by Plume | Apache-2.0 | source only (macOS) | https://developer.apple.com/metal/cpp/ |

## XenosRecomp's bundled code (shader pack build)

| component | version / commit | licence | used in | link |
| --- | --- | --- | --- | --- |
| smol-v | as vendored | MIT OR Unlicense (public domain), per its `license.txt` | Windows kit, Linux kit | https://github.com/aras-p/smol-v |
| zstd | as vendored | BSD-3-Clause OR GPL-2.0-only (used under BSD-3-Clause) | Windows kit, Linux kit | https://github.com/facebook/zstd |
| fmt, xxHash | as vendored | MIT; BSD-2-Clause | Windows kit, Linux kit | see above |
| zlib (kit's `rpf_dump`) | as used by the kit | Zlib | Windows kit | https://zlib.net |

## Android

| component | version / commit | licence | used in | link |
| --- | --- | --- | --- | --- |
| libadrenotools | built from source given in `LARECOMP_ADRENOTOOLS_DIR` | BSD-2-Clause | APK (custom driver loading and its hook libraries) | https://github.com/bylaws/libadrenotools |
| liblinkernsbypass | via libadrenotools (its `lib/linkernsbypass`) | BSD-2-Clause | APK | https://github.com/bylaws/liblinkernsbypass |
| Android NDK | r30, **not bundled** | Android Software Development Kit License Agreement | the kit downloads it from `dl.google.com` after you accept Google's licence; that licence does not allow redistributing the NDK, so it is not in the kit | https://developer.android.com/ndk |
| libc++ (`libc++_shared.so`) | from your NDK | Apache-2.0 WITH LLVM-exception | APK (copied from the NDK on your PC) | https://libcxx.llvm.org |
| Turnip (Mesa) driver packages | not bundled | MIT (Mesa) | only if you put a driver package in `files/drivers/` yourself | https://mesa3d.org |

## Toolchain in the kits

| component | version | licence | used in | link |
| --- | --- | --- | --- | --- |
| LLVM / Clang / LLD (`clang.exe`, `lld-link.exe`) | 23.1.7 | Apache-2.0 WITH LLVM-exception | Windows kit (bundled) | https://llvm.org |
| xwin | 0.10.0 | MIT OR Apache-2.0 | Windows kit (bundled) | https://github.com/Jake-Shadle/xwin |
| Microsoft C runtime and Windows SDK | **not bundled** | Microsoft licence terms | taken from an installed Visual Studio / Build Tools, or downloaded from Microsoft by xwin after you accept Microsoft's licence | https://visualstudio.microsoft.com |

## Rust crates (lakit)

Generated from `kit/lakit/Cargo.lock`.

Crates compiled into `lakit.exe` (Windows x86-64 target, normal and build dependencies; from `cargo metadata`).
`webpki-roots` carries Mozilla's CA certificate list under CDLA-Permissive-2.0.

| crate | version | licence |
| --- | --- | --- |
| adler2 | 2.0.1 | 0BSD OR MIT OR Apache-2.0 |
| base64 | 0.22.1 | MIT OR Apache-2.0 |
| block-buffer | 0.10.4 | MIT OR Apache-2.0 |
| bumpalo | 3.20.4 | MIT OR Apache-2.0 |
| cc | 1.15.0 | MIT OR Apache-2.0 |
| cfg-if | 1.0.5 | MIT OR Apache-2.0 |
| cpufeatures | 0.2.17 | MIT OR Apache-2.0 |
| crc32fast | 1.5.6 | MIT OR Apache-2.0 |
| crypto-common | 0.1.7 | MIT OR Apache-2.0 |
| deranged | 0.5.9 | MIT OR Apache-2.0 |
| digest | 0.10.7 | MIT OR Apache-2.0 |
| displaydoc | 0.2.7 | MIT OR Apache-2.0 |
| equivalent | 1.0.3 | Apache-2.0 OR MIT |
| find-msvc-tools | 0.1.18 | MIT OR Apache-2.0 |
| flate2 | 1.1.11 | MIT OR Apache-2.0 |
| form_urlencoded | 1.2.3 | MIT OR Apache-2.0 |
| generic-array | 0.14.7 | MIT |
| getrandom | 0.2.17 | MIT OR Apache-2.0 |
| hashbrown | 0.17.2 | MIT OR Apache-2.0 |
| icu_collections | 2.2.0 | Unicode-3.0 |
| icu_locale_core | 2.2.0 | Unicode-3.0 |
| icu_normalizer | 2.2.0 | Unicode-3.0 |
| icu_normalizer_data | 2.2.0 | Unicode-3.0 |
| icu_properties | 2.2.0 | Unicode-3.0 |
| icu_properties_data | 2.2.0 | Unicode-3.0 |
| icu_provider | 2.2.0 | Unicode-3.0 |
| idna | 1.1.0 | MIT OR Apache-2.0 |
| idna_adapter | 1.2.2 | Apache-2.0 OR MIT |
| indexmap | 2.15.0 | Apache-2.0 OR MIT |
| litemap | 0.8.3 | Unicode-3.0 |
| log | 0.4.35 | MIT OR Apache-2.0 |
| memchr | 2.8.4 | Unlicense OR MIT |
| miniz_oxide | 0.9.1 | MIT OR Zlib OR Apache-2.0 |
| num-conv | 0.1.0 | MIT OR Apache-2.0 |
| once_cell | 1.21.4 | MIT OR Apache-2.0 |
| pem | 3.0.6 | MIT |
| percent-encoding | 2.3.2 | MIT OR Apache-2.0 |
| potential_utf | 0.1.6 | Unicode-3.0 |
| powerfmt | 0.2.1 | MIT OR Apache-2.0 |
| proc-macro2 | 1.0.107 | MIT OR Apache-2.0 |
| quote | 1.0.47 | MIT OR Apache-2.0 |
| rcgen | 0.13.2 | MIT OR Apache-2.0 |
| ring | 0.17.14 | Apache-2.0 AND ISC |
| rustls | 0.23.49 | Apache-2.0 OR ISC OR MIT |
| rustls-pki-types | 1.16.0 | MIT OR Apache-2.0 |
| rustls-webpki | 0.103.17 | ISC |
| serde | 1.0.230 | MIT OR Apache-2.0 |
| serde_core | 1.0.230 | MIT OR Apache-2.0 |
| sha2 | 0.10.9 | MIT OR Apache-2.0 |
| shlex | 2.0.1 | MIT OR Apache-2.0 |
| simd-adler32 | 0.3.10 | MIT |
| smallvec | 1.16.7 | MIT OR Apache-2.0 |
| stable_deref_trait | 1.2.1 | MIT OR Apache-2.0 |
| subtle | 2.6.1 | BSD-3-Clause |
| syn | 3.0.10 | MIT OR Apache-2.0 |
| synstructure | 0.14.0 | MIT |
| time | 0.3.45 | MIT OR Apache-2.0 |
| time-core | 0.1.7 | MIT OR Apache-2.0 |
| tinystr | 0.8.5 | Unicode-3.0 |
| typenum | 1.20.1 | MIT OR Apache-2.0 |
| unicode-ident | 1.0.27 | (MIT OR Apache-2.0) AND Unicode-3.0 |
| untrusted | 0.9.0 | ISC |
| ureq | 2.12.1 | MIT OR Apache-2.0 |
| url | 2.5.9 | MIT OR Apache-2.0 |
| utf8_iter | 1.1.0 | Apache-2.0 OR MIT |
| utf_types | 1.0.0 | Apache-2.0 OR MIT |
| version_check | 0.9.5 | MIT/Apache-2.0 |
| webpki-roots | 1.0.12 | CDLA-Permissive-2.0 |
| webpki-roots | 0.26.11 | CDLA-Permissive-2.0 |
| writeable | 0.6.4 | Unicode-3.0 |
| yasna | 0.5.2 | MIT OR Apache-2.0 |
| yoke | 0.8.4 | Unicode-3.0 |
| yoke-derive | 0.8.4 | Unicode-3.0 |
| zerofrom | 0.1.8 | Unicode-3.0 |
| zerofrom-derive | 0.1.8 | Unicode-3.0 |
| zeroize | 1.9.2 | Apache-2.0 OR MIT |
| zerotrie | 0.2.5 | Unicode-3.0 |
| zerovec | 0.11.9 | Unicode-3.0 |
| zerovec-derive | 0.11.7 | Unicode-3.0 |
| zip | 2.6.1 | MIT |
| zopfli | 0.8.3 | Apache-2.0 |


## LGPL notes (libmspack, FFmpeg)

- libmspack (LZX decoder only) and FFmpeg (libavcodec, libavutil) are linked into the ReXGlue SDK runtime library
  (`rexruntime.dll` on Windows, the runtime shared library on Android and Linux). The game executable
  (`larecomp.exe`, `libmain.so`) uses that library as a separate shared library.
- The complete corresponding source of the runtime library is public: the ReXGlue SDK v0.10.0 source and
  `android/rexglue-sdk-0.10.0-android.patch` in this repository. Anyone can rebuild the library, with a modified
  libmspack or FFmpeg, and replace it.
- The kit links the game on the user's own machine; no LGPL component is shipped linked into a closed binary.
- The kit's `rpf_dump` tool links libmspack's `lzxd.c` statically; its full source and build script are in `kit/`,
  so it can be relinked with a modified libmspack.
- Only LGPL parts of FFmpeg are built (no `--enable-gpl` components; the decoder list is fixed in the SDK's
  `thirdparty/ffmpeg-overlay`).

## GPL note (binutils disassembler)

The SDK's `thirdparty/disasm` is GNU binutils' PowerPC disassembler (GPL-2.0-or-later). It is linked only into the
`rexglue` code generator, so a `rexglue` binary in a kit is distributed under GPL-2.0-or-later as a whole; its
corresponding source is the public ReXGlue SDK source plus this repository's SDK patch. The game runtime and the APK
do not contain it.

## What is not included

No game code, no recompiled output (`generated/`), no shader packs, no `default.xex`, no ISO contents, no `.rpf`
archives and no game art are in this repository or in the kits. The kits build these from your own copy of the game,
on your PC.
