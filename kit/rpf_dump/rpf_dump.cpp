// rpf_dump: writes every file of an MCLA RPF3 archive that holds Xbox 360 shader containers, decompressed, to a
// folder, for XenosRecomp to scan. Uses LARecomp's own archive reader (src/mc_engine/modloader/rpf3.cpp); the
// archive is the player's own game file and nothing extracted here is published.
//   rpf_dump <xarchive_cache.rpf> <out dir>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include <zlib.h>

#include "rpf3.h"
#include "xcompress.h"

using namespace mc::modloader;

namespace {

uint32_t LoadBE32(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

// The container flags word is big-endian 0x102A11xx (XenosRecomp forEachShaderContainer).
size_t CountContainerMagic(const std::vector<uint8_t>& d) {
    size_t n = 0;
    for (size_t i = 0; i + 4 <= d.size(); ++i)
        if (d[i] == 0x10 && d[i + 1] == 0x2A && d[i + 2] == 0x11) ++n;
    return n;
}

// rsc5.cpp ParseRsc5Header, without the rest of rsc5.cpp.
bool Unpack(const std::vector<uint8_t>& raw, std::vector<uint8_t>& out) {
    constexpr uint32_t kRsc5 = 0x05435352u, kXCompress = 0x0FF512EFu;
    if (raw.size() < 20 || LoadBE32(raw.data()) != kRsc5 || LoadBE32(raw.data() + 12) != kXCompress) return false;
    const uint32_t flag = LoadBE32(raw.data() + 8);
    const size_t vsize = size_t(flag & 0x7FFu) << (((flag >> 11) & 0xFu) + 8);
    const size_t psize = size_t((flag >> 15) & 0x7FFu) << (((flag >> 26) & 0xFu) + 8);
    size_t payload = LoadBE32(raw.data() + 16);
    if (20 + payload > raw.size()) payload = raw.size() - 20;
    return LzxDecompress(raw.data() + 20, payload, out, vsize + psize);
}

// Plain files with flag bit 30 are raw deflate: the low 30 bits are the stored length, `size` the inflated one.
bool Inflate(const std::vector<uint8_t>& in, size_t out_size, std::vector<uint8_t>& out) {
    out.assign(out_size, 0);
    z_stream z = {};
    if (inflateInit2(&z, -15) != Z_OK) return false;
    z.next_in = const_cast<Bytef*>(in.data());
    z.avail_in = uInt(in.size());
    z.next_out = out.data();
    z.avail_out = uInt(out.size());
    const int r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    return (r == Z_STREAM_END || r == Z_BUF_ERROR) && z.avail_out == 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: rpf_dump <archive.rpf> <out dir>\n");
        return 2;
    }
    Rpf3Reader rpf;
    if (!rpf.Open(argv[1])) {
        std::fprintf(stderr, "cannot open %s as RPF3\n", argv[1]);
        return 1;
    }
    std::filesystem::create_directories(argv[2]);
    size_t inflated = 0, inflate_failed = 0, files = 0, resources = 0, unpack_failed = 0, written = 0, containers = 0;
    // Every TOC entry once, by index (the TOC holds hashes, not names). EntryAt is added to a copy of rpf3.h by
    // build.sh; upstream's reader only resolves paths.
    for (uint32_t i = 0;; ++i) {
        Rpf3Entry e;
        if (!rpf.EntryAt(i, e)) break;
        if (e.is_directory()) continue;
        ++files;
        std::vector<uint8_t> raw, data;
        const bool deflated = !e.is_resource() && (e.flag & 0x40000000u) != 0;
        Rpf3Entry stored = e;
        if (deflated) stored.size = e.flag & 0x3FFFFFFFu;
        if (!rpf.ReadFile(stored, raw)) continue;
        if (deflated) {
            ++inflated;
            if (!Inflate(raw, e.size, data)) {
                ++inflate_failed;
                continue;
            }
            raw.swap(data);
            data.clear();
        }
        if (e.is_resource() || (raw.size() >= 20 && LoadBE32(raw.data()) == 0x05435352u)) {
            ++resources;
            if (!Unpack(raw, data)) {
                ++unpack_failed;
                continue;
            }
        } else {
            data.swap(raw);
        }
        const size_t n = CountContainerMagic(data);
        if (n == 0) continue;
        containers += n;
        char name[64];
        std::snprintf(name, sizeof(name), "%05u_%08x_t%u.bin", i, e.hash, e.resource_type());
        std::ofstream(std::filesystem::path(argv[2]) / name, std::ios::binary)
            .write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        ++written;
    }
    std::printf("deflated files %zu (failed %zu)\n", inflated, inflate_failed);
    std::printf("files %zu, resources %zu (unpack failed %zu), written %zu holding ~%zu container magics\n", files,
                resources, unpack_failed, written, containers);
    return 0;
}
