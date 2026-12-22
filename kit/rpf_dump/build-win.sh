#!/bin/bash
# build-win.sh <LARecomp dir> <SDK dir> <zlib dir> <out dir>: builds rpf_dump.exe with clang on Windows from
# LARecomp's modloader sources (rpf3, aes256, xcompress), the SDK's libmspack LZX decoder and zlib.
set -e
L=$1; S=$2; Z=$3; W=$4
H=$(cd "$(dirname "$0")" && pwd)
M=$L/src/mc_engine/modloader; MS=$S/thirdparty/libmspack/libmspack/mspack
mkdir -p $W/inc/rex/system $W/obj
cp $M/rpf3.cpp $M/aes256.cpp $M/aes256.h $M/xcompress.cpp $M/xcompress.h $W/
sed '0,/^ private:/s#^ private:#    bool EntryAt(uint32_t i, Rpf3Entry\& o) const { if (i >= entries_.size()) return false; o = entries_[i]; return true; }\n\n private:#' \
  $M/rpf3.h > $W/rpf3.h
grep -q EntryAt $W/rpf3.h
cat > $W/inc/rex/system/lzx.h <<'EOT'
#pragma once
#include <cstddef>
#include <cstdint>
int lzx_decompress(const void* lzx_data, size_t lzx_len, void* dest, size_t dest_len, uint32_t window_size,
                   void* window_data, size_t window_data_len);
EOT
CC=${CC:-clang}; CXX=${CXX:-clang++}
objs=()
for c in adler32 crc32 inffast inflate inftrees zutil; do $CC -O2 -w -c $Z/$c.c -I$Z -o $W/obj/z_$c.o; objs+=($W/obj/z_$c.o); done
$CC -O2 -w -c $MS/lzxd.c -I$MS -o $W/obj/lzxd.o; objs+=($W/obj/lzxd.o)
$CXX -std=c++20 -O2 -w -D_CRT_SECURE_NO_WARNINGS -I$W -I$W/inc -I$MS -I$Z \
  $H/rpf_dump.cpp $H/lzx_shim.cpp $W/rpf3.cpp $W/aes256.cpp $W/xcompress.cpp "${objs[@]}" -o $W/rpf_dump${EXE_SUFFIX:-.exe}
echo built $W/rpf_dump${EXE_SUFFIX:-.exe}
