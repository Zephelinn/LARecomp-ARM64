// lzx_decompress for rpf_dump: the SDK's src/system/lzx.cpp (libmspack's LZX decoder over memory "files")
// without its rex logging/memory dependencies.
#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" {
#include <lzx.h>
#include <mspack.h>
}

namespace {

struct MemFile {
    mspack_system sys;
    void* buffer;
    off_t size;
    off_t offset;
};

MemFile* MemOpen(void* buffer, size_t size) {
    if (size >= INT_MAX) return nullptr;
    auto f = static_cast<MemFile*>(std::calloc(1, sizeof(MemFile)));
    if (f) {
        f->buffer = buffer;
        f->size = off_t(size);
    }
    return f;
}

int MemRead(mspack_file* file, void* buffer, int chars) {
    auto f = reinterpret_cast<MemFile*>(file);
    const off_t n = std::min(off_t(chars), f->size - f->offset);
    std::memcpy(buffer, static_cast<uint8_t*>(f->buffer) + f->offset, n);
    f->offset += n;
    return int(n);
}

int MemWrite(mspack_file* file, void* buffer, int chars) {
    auto f = reinterpret_cast<MemFile*>(file);
    const off_t n = std::min(off_t(chars), f->size - f->offset);
    std::memcpy(static_cast<uint8_t*>(f->buffer) + f->offset, buffer, n);
    f->offset += n;
    return int(n);
}

void* MemAlloc(mspack_system*, size_t chars) { return std::calloc(chars, 1); }
void MemFree(void* p) { std::free(p); }
void MemCopy(void* src, void* dst, size_t chars) { std::memcpy(dst, src, chars); }

}  // namespace

int lzx_decompress(const void* lzx_data, size_t lzx_len, void* dest, size_t dest_len, uint32_t window_size,
                   void* window_data, size_t window_data_len) {
    (void)window_data;
    (void)window_data_len;
    const int window_bits = __builtin_ctz(window_size);
    mspack_system sys = {};
    sys.read = MemRead;
    sys.write = MemWrite;
    sys.alloc = MemAlloc;
    sys.free = MemFree;
    sys.copy = MemCopy;
    MemFile* src = MemOpen(const_cast<void*>(lzx_data), lzx_len);
    MemFile* dst = MemOpen(dest, dest_len);
    int result = 1;
    if (src && dst) {
        lzxd_stream* lzxd = lzxd_init(&sys, reinterpret_cast<mspack_file*>(src), reinterpret_cast<mspack_file*>(dst),
                                      window_bits, 0, 0x8000, off_t(dest_len), 0);
        if (lzxd) {
            result = lzxd_decompress(lzxd, off_t(dest_len));
            lzxd_free(lzxd);
        }
    }
    std::free(src);
    std::free(dst);
    return result;
}
