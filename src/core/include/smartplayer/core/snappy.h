#pragma once
// Descompressao Snappy (so descodificar), usada pelos frames HAP. Codigo proprio, sem dependencias:
// nunca le fora de [src, src+size) nem escreve fora de [dst, dst+dstCapacity), e recusa qualquer
// fluxo que nao produza exactamente o comprimento que declara.

#include <cstddef>
#include <cstdint>

namespace smartplayer {

// Maior comprimento descomprimido aceite (a validar): protege de "bombas" de descompressao.
inline constexpr std::size_t kSnappyMaxLength = 1u << 30;

// Le o comprimento descomprimido (varint no inicio do fluxo). false se o fluxo estiver truncado, o
// varint tiver mais de 5 bytes ou o valor passar kSnappyMaxLength.
bool snappyUncompressedLength(const std::uint8_t* src, std::size_t size, std::size_t& length);

// Descomprime para dst. false se o fluxo for invalido, o comprimento declarado nao couber em
// dstCapacity ou o fluxo nao produzir exactamente o comprimento declarado; `written` fica a 0.
bool snappyDecompress(const std::uint8_t* src, std::size_t size, std::uint8_t* dst, std::size_t dstCapacity,
                      std::size_t& written);

} // namespace smartplayer
