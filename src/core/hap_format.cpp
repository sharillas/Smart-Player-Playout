#include "smartplayer/core/hap_format.h"

#include "smartplayer/core/snappy.h"

#include <cstring>

namespace smartplayer {
namespace {

struct Section {
    std::size_t headerLen = 0; // 4 ou 8 bytes
    std::uint64_t size = 0;    // dados depois do cabecalho
    std::uint8_t type = 0;
};

std::uint32_t le32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// Cabecalho de seccao: 3 bytes de tamanho + tipo; se os 3 bytes forem zero, o tamanho vem em 4 bytes a seguir.
bool readSection(const std::uint8_t* d, std::size_t avail, Section& s) {
    if (avail < 4) return false;
    std::uint32_t size = static_cast<std::uint32_t>(d[0]) | (static_cast<std::uint32_t>(d[1]) << 8) |
                         (static_cast<std::uint32_t>(d[2]) << 16);
    s.type = d[3];
    s.headerLen = 4;
    if (size == 0) {
        if (avail < 8) return false;
        size = le32(d + 4);
        s.headerLen = 8;
    }
    s.size = size;
    return s.headerLen + s.size <= avail;
}

struct Table {
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;
    bool present = false;
};

HapParse fail(const char* message) {
    HapParse r;
    r.ok = false;
    r.error = message;
    return r;
}

} // namespace

std::size_t hapTextureBytes(HapTexFormat format, int width, int height) {
    if (width <= 0 || height <= 0) return 0;
    const std::uint64_t blocks = static_cast<std::uint64_t>((width + 3) / 4) * static_cast<std::uint64_t>((height + 3) / 4);
    return static_cast<std::size_t>(blocks * (format == HapTexFormat::Dxt1 ? 8u : 16u));
}

HapParse parseHapFrame(const std::uint8_t* packet, std::size_t size, int width, int height) {
    if (width < 1 || height < 1 || width > kHapMaxDimension || height > kHapMaxDimension)
        return fail("invalid dimensions");
    if (size > 0xFFFFFFFFu) return fail("packet too large");
    Section sec;
    if (packet == nullptr || !readSection(packet, size, sec)) return fail("truncated or invalid HAP section");

    const unsigned compressor = sec.type & 0xF0u;
    const unsigned formatNibble = sec.type & 0x0Fu;
    HapTexture tex;
    switch (formatNibble) {
    case 0x0B: tex.format = HapTexFormat::Dxt1; break;
    case 0x0E: tex.format = HapTexFormat::Dxt5; break;
    case 0x0F: tex.format = HapTexFormat::YcocgDxt5; break;
    case 0x0C: // BC7 (HAP R)
    case 0x02: // BC6 (HAP HDR)
    case 0x03:
    case 0x01: // so alpha (BC4)
    case 0x0D: // varias imagens (HAP Q Alpha)
        return fail("unsupported HAP variant");
    default: return fail("unknown HAP texture format");
    }
    tex.bytes = static_cast<std::uint32_t>(hapTextureBytes(tex.format, width, height));

    const std::uint8_t* data = packet + sec.headerLen;
    const std::size_t dataLen = static_cast<std::size_t>(sec.size);
    const std::uint64_t sectionEnd = sec.headerLen + sec.size;

    if (compressor == 0xA0) {
        if (dataLen != tex.bytes) return fail("raw texture size mismatch");
        tex.chunks.push_back({HapCompressor::None, static_cast<std::uint32_t>(sec.headerLen), static_cast<std::uint32_t>(dataLen), 0, tex.bytes});
    } else if (compressor == 0xB0) {
        std::size_t len = 0;
        if (!snappyUncompressedLength(data, dataLen, len) || len != tex.bytes) return fail("snappy length mismatch");
        tex.chunks.push_back({HapCompressor::Snappy, static_cast<std::uint32_t>(sec.headerLen), static_cast<std::uint32_t>(dataLen), 0, tex.bytes});
    } else if (compressor == 0xC0) {
        Section ins;
        if (!readSection(data, dataLen, ins) || ins.type != 0x01) return fail("missing decode instructions");
        const std::uint8_t* ip = data + ins.headerLen;
        const std::size_t ilen = static_cast<std::size_t>(ins.size);
        const std::uint64_t frameDataStart = sec.headerLen + ins.headerLen + ins.size;

        Table comp, sizes, offsets;
        std::size_t pos = 0;
        while (pos < ilen) {
            Section s;
            if (!readSection(ip + pos, ilen - pos, s)) return fail("bad decode instruction");
            Table* t = s.type == 0x02 ? &comp : s.type == 0x03 ? &sizes : s.type == 0x04 ? &offsets : nullptr;
            if (t != nullptr) {
                if (t->present) return fail("duplicate decode instruction");
                t->present = true;
                t->data = ip + pos + s.headerLen;
                t->size = static_cast<std::size_t>(s.size);
            }
            pos += s.headerLen + static_cast<std::size_t>(s.size);
        }
        if (!comp.present || !sizes.present) return fail("incomplete decode instructions");
        const std::size_t count = comp.size;
        if (count == 0 || count > static_cast<std::size_t>(kHapMaxChunks)) return fail("bad chunk count");
        if (sizes.size != 4 * count || (offsets.present && offsets.size != 4 * count)) return fail("chunk table size mismatch");

        std::uint64_t cumulative = 0; // offset do chunk quando nao ha tabela de offsets
        std::uint64_t dstSum = 0;
        for (std::size_t i = 0; i < count; ++i) {
            HapChunk c;
            if (comp.data[i] == 0x0A) c.compressor = HapCompressor::None;
            else if (comp.data[i] == 0x0B) c.compressor = HapCompressor::Snappy;
            else return fail("unknown chunk compressor");
            const std::uint64_t srcSize = le32(sizes.data + 4 * i);
            const std::uint64_t rel = offsets.present ? le32(offsets.data + 4 * i) : cumulative;
            cumulative += srcSize;
            const std::uint64_t srcOffset = frameDataStart + rel;
            if (srcOffset + srcSize > sectionEnd) return fail("chunk outside the packet");
            c.srcOffset = static_cast<std::uint32_t>(srcOffset);
            c.srcSize = static_cast<std::uint32_t>(srcSize);
            std::uint64_t dstSize = srcSize;
            if (c.compressor == HapCompressor::Snappy) {
                std::size_t len = 0;
                if (!snappyUncompressedLength(packet + c.srcOffset, c.srcSize, len)) return fail("bad snappy chunk");
                dstSize = len;
            }
            if (dstSum + dstSize > tex.bytes) return fail("chunks larger than the texture");
            c.dstOffset = static_cast<std::uint32_t>(dstSum);
            c.dstSize = static_cast<std::uint32_t>(dstSize);
            dstSum += dstSize;
            tex.chunks.push_back(c);
        }
        if (dstSum != tex.bytes) return fail("chunks do not fill the texture");
    } else {
        return fail("unknown HAP compressor");
    }

    HapParse r;
    r.ok = true;
    r.frame.texture = std::move(tex);
    return r;
}

bool hapDecodeChunk(const std::uint8_t* packet, std::size_t size, const HapTexture& tex, std::size_t chunk,
                    std::uint8_t* dst, std::size_t dstBytes) {
    if (packet == nullptr || dst == nullptr || chunk >= tex.chunks.size()) return false;
    const HapChunk& c = tex.chunks[chunk];
    if (static_cast<std::uint64_t>(c.srcOffset) + c.srcSize > size) return false;
    if (static_cast<std::uint64_t>(c.dstOffset) + c.dstSize > dstBytes) return false;
    if (c.compressor == HapCompressor::None) {
        if (c.srcSize != c.dstSize) return false;
        std::memcpy(dst + c.dstOffset, packet + c.srcOffset, c.dstSize);
        return true;
    }
    std::size_t written = 0;
    return snappyDecompress(packet + c.srcOffset, c.srcSize, dst + c.dstOffset, c.dstSize, written) && written == c.dstSize;
}

} // namespace smartplayer
