#include "smartplayer/core/snappy.h"

#include <cstring>

namespace smartplayer {
namespace {

// Varint do comprimento: ate 5 bytes. `consumed` = bytes lidos.
bool readVarint(const std::uint8_t* src, std::size_t size, std::size_t& length, std::size_t& consumed) {
    std::uint64_t result = 0;
    for (std::size_t i = 0; i < 5; ++i) {
        if (i >= size) return false;
        const std::uint8_t b = src[i];
        result |= static_cast<std::uint64_t>(b & 0x7F) << (7 * i);
        if ((b & 0x80) == 0) {
            if (result > kSnappyMaxLength) return false;
            length = static_cast<std::size_t>(result);
            consumed = i + 1;
            return true;
        }
    }
    return false;
}

} // namespace

bool snappyUncompressedLength(const std::uint8_t* src, std::size_t size, std::size_t& length) {
    std::size_t consumed = 0;
    return readVarint(src, size, length, consumed);
}

bool snappyDecompress(const std::uint8_t* src, std::size_t size, std::uint8_t* dst, std::size_t dstCapacity,
                      std::size_t& written) {
    written = 0;
    std::size_t expected = 0;
    std::size_t pos = 0;
    if (!readVarint(src, size, expected, pos)) return false;
    if (expected > dstCapacity) return false;

    std::size_t out = 0;
    while (pos < size) {
        const std::uint8_t tag = src[pos++];
        const unsigned type = tag & 3u;
        if (type == 0) {
            // Literal: comprimento em (tag >> 2) + 1, ou em 1 a 4 bytes a seguir quando (tag >> 2) >= 60.
            std::uint64_t len = static_cast<std::uint64_t>(tag >> 2) + 1;
            if ((tag >> 2) >= 60) {
                const std::size_t n = static_cast<std::size_t>(tag >> 2) - 59; // 1..4
                if (n > size - pos) return false;
                std::uint64_t v = 0;
                for (std::size_t i = 0; i < n; ++i) v |= static_cast<std::uint64_t>(src[pos + i]) << (8 * i);
                pos += n;
                len = v + 1;
            }
            if (len > size - pos) return false;      // o literal passa o fim do fluxo
            if (len > expected - out) return false;  // ou o comprimento declarado
            std::memcpy(dst + out, src + pos, static_cast<std::size_t>(len));
            pos += static_cast<std::size_t>(len);
            out += static_cast<std::size_t>(len);
        } else {
            std::uint64_t len = 0;
            std::uint64_t offset = 0;
            if (type == 1) {
                if (pos >= size) return false;
                len = 4 + ((tag >> 2) & 7u);
                offset = (static_cast<std::uint64_t>(tag >> 5) << 8) | src[pos++];
            } else {
                const std::size_t n = type == 2 ? 2 : 4;
                if (n > size - pos) return false;
                len = static_cast<std::uint64_t>(tag >> 2) + 1;
                for (std::size_t i = 0; i < n; ++i) offset |= static_cast<std::uint64_t>(src[pos + i]) << (8 * i);
                pos += n;
            }
            if (offset == 0 || offset > out) return false; // copia para tras do inicio do que ja foi escrito
            if (len > expected - out) return false;
            // Byte a byte: origem e destino podem sobrepor-se (corridas).
            const std::size_t from = out - static_cast<std::size_t>(offset);
            for (std::size_t i = 0; i < static_cast<std::size_t>(len); ++i) dst[out + i] = dst[from + i];
            out += static_cast<std::size_t>(len);
        }
    }
    if (out != expected) {
        return false;
    }
    written = out;
    return true;
}

} // namespace smartplayer
