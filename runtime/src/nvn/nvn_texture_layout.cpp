// Texture storage layout (docs/NVN.md, N4): how many bytes of a memory pool an NVN texture occupies, and how it is
// aligned. The SDK driver computes this through its device's surface-layout object, which only its own
// nvnDeviceInitialize (talking to the GPU kernel driver) sets up, so we compute it here: Maxwell block-linear.
//
// Format facts come from the driver's own format table (sdk+0xd34198 in SDK 16.2, 0x30 bytes per NVNformat):
//   word 2: block width (byte 0), block height (byte 1); word 4: bytes per block (byte 0).
// Block linear: the image is cut into GOBs of 64 bytes x 8 rows; GOBs stack vertically into blocks of
// 1..16 GOBs (the block height, picked per mip level from the level's height); a level's rows of blocks are
// 64-byte aligned in width and block-aligned in height. Pre-tiled data (BNTX) is laid out the same way, so the
// sizes must not come out smaller than the real driver's.
#include <algorithm>

#include "nvn.h"

namespace nx::nvn {

namespace {

constexpr uint64_t kFormatTable = 0xd34198;  // in sdk (SDK 16.2: Wonder)
constexpr uint32_t kFormatCount = 0xd0;
constexpr uint32_t kFormatEntry = 0x30;

struct FormatInfo {
    uint32_t block_w = 1, block_h = 1, bytes = 4;
};

// The table moves with the SDK, and its entries change shape (AoT2's NVN 13.3.2: 0xd34198 is past the end of that module,
// and the SDK 16 entry layout is not found in it either). A table is described by its entry size and by where, inside an
// entry, the block width/height and the bytes per block sit. SDK 16: 0x30 bytes, dims at +8/+9, bytes at +0x10. The
// table is recognized by three entries every NVN has: R8 (0x1) 1x1 of 1 byte, BC3 (0x44) 4x4 of 16, ASTC 12x12 (0x86)
// 12x12 of 16. Wonder's offset and layout are tried first, then a scan over entry sizes and byte positions.
struct TableLayout {
    uint64_t base = 0;
    uint32_t stride = kFormatEntry, dims = 8, bytes = 0x10;
};

bool entry_matches(const uint8_t* t, const TableLayout& l) {
    auto at = [&](uint32_t format, uint32_t off) { return t + uint64_t(format) * l.stride + off; };
    return at(0x1, l.dims)[0] == 1 && at(0x1, l.dims)[1] == 1 && at(0x1, l.bytes)[0] == 1 && at(0x44, l.dims)[0] == 4 &&
           at(0x44, l.dims)[1] == 4 && at(0x44, l.bytes)[0] == 16 && at(0x86, l.dims)[0] == 12 &&
           at(0x86, l.dims)[1] == 12 && at(0x86, l.bytes)[0] == 16;
}

TableLayout find_table(const LoadedModule& m) {
    const uint8_t* d = reinterpret_cast<const uint8_t*>(m.base);
    TableLayout l;
    l.base = kFormatTable;
    if (l.base + uint64_t(kFormatCount) * kFormatEntry <= m.size && entry_matches(d + l.base, l)) return l;
    for (uint32_t stride = 0x10; stride <= 0x40; stride += 4) {
        const uint64_t span = uint64_t(0x87) * stride + stride;
        for (uint64_t p = 0; p + span + 2 <= m.size; p++) {
            if (d[p] != 1 || d[p + 1] != 1) continue;  // R8's block dims
            if (d[p + 0x44 * stride] != 4 || d[p + 0x44 * stride + 1] != 4) continue;
            if (d[p + 0x86 * stride] != 12 || d[p + 0x86 * stride + 1] != 12) continue;
            // The entry starts somewhere in the `stride` bytes before the dims; try the bytes-per-block position.
            for (uint32_t dims = 0; dims < stride && dims <= p; dims++) {
                if (p - dims + span > m.size) break;
                for (uint32_t bytes = 0; bytes < stride; bytes++) {
                    TableLayout c{p - dims, stride, dims, bytes};
                    if (bytes != dims && bytes != dims + 1 && entry_matches(d + c.base, c)) return c;
                }
            }
        }
    }
    l.base = 0;
    return l;
}

TableLayout format_table() {
    const LoadedModule* m = module_at(find_symbol("nvnBootstrapLoader"));
    TableLayout none{};
    none.base = 0;
    if (!m) return none;
    TableLayout l = find_table(*m);
    if (!l.base) {
        log("nvn: format table not found in %s (size %llx): every format taken as 1x1, 4 bytes", m->info->name,
            (unsigned long long)m->size);
        return none;
    }
    log("nvn: format table at %s: entry %x bytes, dims at +%x, bytes per block at +%x", describe(m->base + l.base).c_str(),
        l.stride, l.dims, l.bytes);
    for (uint32_t f : {0x1u, 0x38u, 0x44u, 0x86u}) {
        const uint8_t* e = reinterpret_cast<const uint8_t*>(m->base + l.base + uint64_t(f) * l.stride);
        log("nvn: format %02x: block %ux%u, %u bytes", f, e[l.dims], e[l.dims + 1], e[l.bytes]);
    }
    l.base += m->base;
    return l;
}

FormatInfo format_info(uint32_t format) {
    static const TableLayout table = format_table();
    FormatInfo f;
    if (!table.base || format >= kFormatCount) return f;
    const uint8_t* e = reinterpret_cast<const uint8_t*>(table.base + uint64_t(format) * table.stride);
    uint32_t bw = e[table.dims], bh = e[table.dims + 1], bytes = e[table.bytes];
    if (bw && bh && bytes) f = {bw, bh, bytes};
    return f;
}

uint32_t div_up(uint32_t a, uint32_t b) { return (a + b - 1) / b; }

// Block height in GOBs for a level `rows` block rows tall: the smallest power of two >= rows / 8, at most 16.
uint32_t block_height_gobs(uint32_t rows) {
    uint32_t gobs = div_up(rows, 8), h = 1;
    while (h < gobs && h < 16) h <<= 1;
    return h;
}

struct Layout {
    uint64_t size = 0, alignment = 512;
};

Layout compute(CPU& c, uint64_t builder) {
    uint32_t format = uint32_t(driver(c, "nvnTextureBuilderGetFormat", {builder}));
    uint32_t width = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetWidth", {builder})));
    uint32_t height = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetHeight", {builder})));
    uint32_t depth = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetDepth", {builder})));
    uint32_t levels = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetLevels", {builder})));
    uint32_t samples = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetSamples", {builder})));
    uint32_t stride = uint32_t(driver(c, "nvnTextureBuilderGetStride", {builder}));
    FormatInfo f = format_info(format);
    Layout l;
    if (stride) {  // linear (pitch) texture
        l.size = uint64_t(stride) * div_up(height, f.block_h) * depth;
        l.alignment = 0x100;
        return l;
    }
    uint64_t layer = 0;
    uint32_t bh0 = block_height_gobs(div_up(height, f.block_h));
    for (uint32_t level = 0; level < levels; level++) {
        uint32_t w = std::max(1u, width >> level), h = std::max(1u, height >> level);
        uint32_t cols = div_up(w, f.block_w), rows = div_up(h, f.block_h);
        uint32_t bh = std::min(bh0, block_height_gobs(rows));
        uint64_t pitch = (uint64_t(cols) * f.bytes + 63) & ~63ull;
        uint64_t tall = (uint64_t(rows) + 8 * bh - 1) / (8 * bh) * (8 * bh);
        layer += pitch * tall;
    }
    uint64_t block = 512ull * bh0;  // one block: 64 bytes x 8 rows x block height
    layer = (layer + block - 1) / block * block;
    l.size = layer * depth * samples;
    l.alignment = block;
    return l;
}

void GetStorageSize(CPU& c) { c.x[0] = compute(c, c.x[0]).size; }            // size_t (const NVNtextureBuilder*)
void GetStorageAlignment(CPU& c) { c.x[0] = compute(c, c.x[0]).alignment; }  // size_t (const NVNtextureBuilder*)
void GetStorageClass(CPU& c) { c.x[0] = 0; }  // NVNstorageClass: only matters for compression / sparse tiles

}  // namespace

uint64_t texture_storage_size(CPU& c, uint64_t builder) { return compute(c, builder).size; }

void format_block(uint32_t format, uint32_t& block_w, uint32_t& block_h, uint32_t& bytes) {
    FormatInfo f = format_info(format);
    block_w = f.block_w, block_h = f.block_h, bytes = f.bytes;
}

NX_HLE("nvnTextureBuilderGetStorageSize", GetStorageSize);
NX_HLE("nvnTextureBuilderGetStorageAlignment", GetStorageAlignment);
NX_HLE("nvnTextureBuilderGetStorageClass", GetStorageClass);
NX_HLE("nvnTextureBuilderGetRawStorageClass", GetStorageClass);

}  // namespace nx::nvn
