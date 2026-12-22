#!/bin/bash
# build-win-prebuilt.sh: builds the ReXGlue SDK and LARecomp for the Windows kit (Git Bash on Windows).
# Everything is compiled against the Visual Studio 2022 17.14 C++ library (MSVC 14.44), the version the kit
# downloads with xwin: a library built against a newer STL needs that newer STL at link time.
#   W=<work root with sdk/ and LARecomp/ (generated/ from codegen); default: the current folder> build-win-prebuilt.sh
set -euo pipefail
W=${W:-$PWD}
VCVARS=${VCVARS:-"C:\\Program Files (x86)\\Microsoft Visual Studio\\2022\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat"}
VCVER=${VCVER:-14.44}
JOBS=${JOBS:-24}
LLVM_W=${LLVM_W:-"C:\\Program Files\\LLVM"}
NINJA_DIR=${NINJA_DIR:-$(cygpath -w "$(dirname "$(command -v ninja)")")}
WW=$(cygpath -w "$W")
cat > "$W/build-prebuilt.cmd" <<EOT
@echo off
call "$VCVARS" x64 -vcvars_ver=$VCVER || exit /b 1
set "PATH=$LLVM_W\\bin;$NINJA_DIR;%PATH%"
echo VCToolsInstallDir=%VCToolsInstallDir%
cd /d "$WW"
cmake -S sdk -B build\\sdk-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ "-DCMAKE_C_FLAGS=-march=x86-64-v2" "-DCMAKE_CXX_FLAGS=-march=x86-64-v2" -DCMAKE_CXX_STANDARD=23 -DREXGLUE_USE_VULKAN=ON -DREXGLUE_ENABLE_TRACY=OFF -DREXGLUE_BUILD_TESTS=OFF -DCMAKE_EXPORT_NO_PACKAGE_REGISTRY=ON -DCMAKE_INSTALL_PREFIX=$WW\\install\\sdk-win || exit /b 1
ninja -C build\\sdk-win -j $JOBS || exit /b 1
cmake --install build\\sdk-win || exit /b 1
cmake -S LARecomp -B build\\lar-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ "-DCMAKE_CXX_FLAGS=-march=x86-64-v2" -DCMAKE_PREFIX_PATH=$WW\\install\\sdk-win -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF || exit /b 1
ninja -C build\\lar-win -j $JOBS || exit /b 1
EOT
cmd.exe //c "$(cygpath -w "$W/build-prebuilt.cmd")"
# cmake --install of a package config may register it in HKCU\Software\Kitware\CMake\Packages: remove ours
reg.exe query 'HKCU\Software\Kitware\CMake\Packages\rexglue' > /dev/null 2>&1 && reg.exe delete 'HKCU\Software\Kitware\CMake\Packages\rexglue' //f || true
