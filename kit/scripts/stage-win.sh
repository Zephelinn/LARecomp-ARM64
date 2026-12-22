#!/bin/bash
# stage-win.sh: assembles the Windows kit folder from finished builds (Git Bash on Windows).
#   stage-win.sh <out folder> <android-prebuilt.tar.gz>
# Inputs (environment, defaults are the build layout used for 0.2):
#   W      work root holding sdk/, LARecomp/, lxr/, build/{lar-win,lxr-win,rpfdump-win}, install/sdk-win
#   LLVM   the LLVM install whose clang.exe/lld-link.exe go into the kit (official LLVM Windows release)
#   VCREDIST  Microsoft.VC143.CRT folder of Visual Studio (app-local C++ runtime DLLs, redistributable)
#   XWIN   xwin.exe (github.com/Jake-Shadle/xwin release)
#   LAKIT  lakit.exe (cargo build --release in kit/lakit)
# No game file and nothing built from one goes in: the recompiled objects (larecomp_recomp.dir) and main.cpp's
# object are left out, and a final check refuses the kit if any file holds recompiled-function symbols.
set -euo pipefail
OUT=${1:?out folder}; APK_PREBUILT=${2:?android-prebuilt.tar.gz}
W=${W:-$PWD}
LLVM=${LLVM:-"/c/Program Files/LLVM"}
VCREDIST=${VCREDIST:-$(ls -d "/c/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Redist/MSVC/"14.*/x64/Microsoft.VC143.CRT | tail -1)}
XWIN=${XWIN:-$W/dl/xwin/xwin-0.10.0-x86_64-pc-windows-msvc/xwin.exe}
LAKIT=${LAKIT:-$W/cargo-target/release/lakit.exe}
KITSRC=$(cd "$(dirname "$0")/.." && pwd)
B=$W/build/lar-win; I=$W/install/sdk-win; L=$W/LARecomp
LLVM_AR="$LLVM/bin/llvm-ar.exe"

rm -rf "$OUT"; mkdir -p "$OUT"/{tools,llvm/bin,llvm/lib,src/LARecomp,pc/include,pc/lib,pc/runtime,LICENSES}
cp "$LAKIT" "$OUT/lakit.exe"

# tools: codegen (rexglue + its runtime DLL), shader pack tools, xwin, the C++ runtime DLLs they need
cp "$I/bin/rexglue.exe" "$I/bin/rexruntime.dll" "$OUT/tools/"
cp "$W/build/lxr-win/XenosRecomp/XenosRecomp.exe" "$W/build/lxr-win/XenosRecomp/dxcompiler.dll" "$OUT/tools/"
cp "$W/lxr/XenosRecomp/shader_common.h" "$OUT/tools/"
cp "$W/build/rpfdump-win/rpf_dump.exe" "$OUT/tools/"
cp "$XWIN" "$OUT/tools/xwin.exe"
for d in msvcp140.dll msvcp140_1.dll msvcp140_2.dll msvcp140_atomic_wait.dll vcruntime140.dll vcruntime140_1.dll; do
  cp "$VCREDIST/$d" "$OUT/tools/"
  cp "$VCREDIST/$d" "$OUT/pc/runtime/"
done

# compiler: clang (driver, used as clang++ via --driver-mode=g++), lld-link, clang's own headers
cp "$LLVM/bin/clang.exe" "$LLVM/bin/lld-link.exe" "$OUT/llvm/bin/"
CLV=$(ls "$LLVM/lib/clang" | tail -1)
mkdir -p "$OUT/llvm/lib/clang/$CLV"
cp -r "$LLVM/lib/clang/$CLV/include" "$OUT/llvm/lib/clang/$CLV/"
cp "$KITSRC"/licenses/*.txt "$OUT/LICENSES/"   # LLVM (its installer ships none), DXC/dxil, D3D12 Agility SDK   # the LLVM Windows installer ships no licence file

# LARecomp sources the build compiles against: headers, main.cpp, the codegen manifest and config
( cd "$L" && find src thirdparty android/compat -type f \( -name '*.h' -o -name '*.hpp' -o -name '*.inl' -o -name '*.inc' \) \
    ! -path 'thirdparty/plume/*' ! -path 'thirdparty/dxc-bin/*' -print0 | xargs -0 -I{} cp --parents {} "$OUT/src/LARecomp/" )
cp "$L/src/main.cpp" "$OUT/src/LARecomp/src/"
cp "$L/larecomp_manifest.toml" "$L/larecomp_config.toml" "$OUT/src/LARecomp/"

# PC: SDK headers, LARecomp's own code as one archive (no recompiled code, no main.cpp), libraries, runtime files
cp -r "$I/include/." "$OUT/pc/include/"
( cd "$B" && find CMakeFiles/larecomp.dir src/gpu/CMakeFiles/larecomp_gpu.dir -name '*.obj' ! -path '*/src/main.cpp.obj' \
    | sort > "$OUT/objs.txt" )
if grep -q larecomp_recomp "$OUT/objs.txt"; then echo "recompiled objects in the list"; exit 1; fi
( cd "$B" && "$LLVM_AR" qcs "$OUT/pc/lib/larecomp_app.lib" $(cat "$OUT/objs.txt") )
echo "larecomp_app.lib: $(wc -l < "$OUT/objs.txt") objects"; rm "$OUT/objs.txt"
cp "$B/CMakeFiles/larecomp.dir/src/larecomp.rc.res" "$OUT/pc/lib/larecomp.rc.res"
cp "$B/CMakeFiles/larecomp.dir/keycaps.rc.res" "$OUT/pc/lib/keycaps.rc.res"
cp "$B/thirdparty/plume/plume.lib" "$OUT/pc/lib/"
for l in o1heap rexruntime spdlog fmt SDL3-static; do cp "$I/lib/$l.lib" "$OUT/pc/lib/"; done
cp "$I/bin/rexruntime.dll" "$I/bin/rexgpu-xenos.dll" "$OUT/pc/runtime/"
cp -r "$L/assets/D3D12" "$OUT/pc/runtime/"
cp "$L/assets/gamecontrollerdb.txt" "$OUT/pc/runtime/"

# Android: prebuilt on the Linux build host (stage-android-prebuilt.sh)
tar xzf "$APK_PREBUILT" -C "$OUT"

# licences and docs
cp "$W/sdk/LICENSE" "$OUT/LICENSES/rexglue-sdk.txt"
cp "$W/sdk/thirdparty/sdl3/LICENSE.txt" "$OUT/LICENSES/SDL3.txt"
cp "$W/sdk/thirdparty/fmt/LICENSE"* "$OUT/LICENSES/fmt.txt"
cp "$W/sdk/thirdparty/spdlog/LICENSE" "$OUT/LICENSES/spdlog.txt"
cp "$W/sdk/thirdparty/libmspack/libmspack/COPYING.LIB" "$OUT/LICENSES/libmspack-LGPL-2.1.txt"
cp "$W/sdk/thirdparty/FFmpeg/COPYING.LGPLv2.1" "$OUT/LICENSES/FFmpeg-LGPL-2.1.txt"
cp "$W/lxr/LICENSE.md" "$OUT/LICENSES/XenosRecomp.md"
cp "$L/thirdparty/plume/LICENSE"* "$OUT/LICENSES/plume.txt" 2>/dev/null || true
cp "$L/thirdparty/dxc-bin/"LICENSE* "$OUT/LICENSES/" 2>/dev/null || true
cp "$L/thirdparty/sgsr1/LICENSE.txt" "$OUT/LICENSES/sgsr1.txt"
cp "$W/zlib/LICENSE" "$OUT/LICENSES/zlib.txt"
cp "$(dirname "$XWIN")/LICENSE-MIT" "$OUT/LICENSES/xwin-MIT.txt"
cp "$(dirname "$XWIN")/LICENSE-APACHE" "$OUT/LICENSES/xwin-APACHE.txt"
cp "$KITSRC/README-kit.txt" "$OUT/README.txt" 2>/dev/null || true
cp "$KITSRC/recomplauncher.json" "$OUT/" 2>/dev/null || true
cp "${THIRD_PARTY:-$KITSRC/../public/THIRD_PARTY.md}" "$OUT/LICENSES/THIRD_PARTY.md"

# no recompiled code anywhere: the generated functions are defined as sub_8XXXXXXX / rex_sub_8XXXXXXX (about 30,000
# of them). LARecomp's own hooks define and reference a few by name; more than 1000 definitions means recompiled code.
: > "$W/stage-symbols.txt"
while IFS= read -r -d '' f; do
  n=$("$LLVM/bin/llvm-nm.exe" --defined-only "$f" 2>/dev/null | grep -cE " [TtWw] .*sub_8[0-9A-Fa-f]{7}" || true)
  echo "$n $f" >> "$W/stage-symbols.txt"
  if [ "$n" -gt 1000 ]; then echo "recompiled code in $f ($n functions)"; exit 1; fi
done < <(find "$OUT" -type f \( -name '*.lib' -o -name '*.a' -o -name '*.so' -o -name '*.dll' -o -name '*.exe' \) -print0)
sort -rn "$W/stage-symbols.txt" | head -5
du -sh "$OUT"

# the release archive: files at the top (RecompLauncher reads recomplauncher.json there)
if [ -n "${ZIP:-}" ]; then
  rm -f "$ZIP"
  # Windows' bsdtar writes forward slashes (PowerShell 5.1's Compress-Archive writes backslashes)
  ( cd "$OUT" && /c/Windows/System32/tar.exe -a -c -f "$(cygpath -w "$ZIP")" * )
  ls -la "$ZIP"; sha256sum "$ZIP"
fi
