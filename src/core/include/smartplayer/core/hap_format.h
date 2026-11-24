#pragma once
// Formato dos frames HAP (HAP, HAP Alpha e HAP Q): seccoes, instrucoes de descodificacao e chunks.
// So le e valida; a descompressao de cada chunk e feita por hapDecodeChunk (um chunk de cada vez, para
// o motor os repartir por threads). Nunca lanca, nunca le fora do pacote. Especificacao:
// https://github.com/Vidvox/hap/blob/master/documentation/HapVideoDRAFT.md
//
// Fora de ambito (devolvem ok=false com "unsupported HAP variant"): HAP Q Alpha (varias imagens),
// HAP R (BC7), HAP HDR (BC6) e HAP so com alpha (BC4).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace smartplayer {

// Limites (a validar): protegem de pacotes mentirosos.
inline constexpr int kHapMaxChunks = 1024;
inline constexpr int kHapMaxDimension = 16384;

enum class HapTexFormat { Dxt1, Dxt5, YcocgDxt5 }; // BC1, BC3, BC3 com cor em YCoCg escalado (HAP Q)
enum class HapCompressor { None, Snappy };

struct HapChunk {
    HapCompressor compressor = HapCompressor::None;
    std::uint32_t srcOffset = 0; // desde o inicio do pacote
    std::uint32_t srcSize = 0;
    std::uint32_t dstOffset = 0; // na textura descomprimida
    std::uint32_t dstSize = 0;
};

struct HapTexture {
    HapTexFormat format = HapTexFormat::Dxt1;
    std::uint32_t bytes = 0; // tamanho da textura BC descomprimida
    std::vector<HapChunk> chunks;
};

struct HapFrame {
    HapTexture texture; // uma so textura (HAP Q Alpha, com duas, esta fora de ambito)
};

struct HapParse {
    bool ok = false;
    std::string error; // frase curta em ingles; vazia quando ok
    HapFrame frame;
};

// Bytes de uma textura BC com as dimensoes arredondadas para cima a multiplos de 4: BC1 a 8 bytes por
// bloco de 4x4, BC3 a 16. 0 se as dimensoes forem invalidas.
std::size_t hapTextureBytes(HapTexFormat format, int width, int height);

// `width`/`height` sao as dimensoes visiveis do video. Nunca lanca.
HapParse parseHapFrame(const std::uint8_t* packet, std::size_t size, int width, int height);

// Descomprime o chunk `chunk` de `tex` para dst + chunk.dstOffset. false se o chunk estiver fora do
// pacote ou do destino, ou se a descompressao falhar.
bool hapDecodeChunk(const std::uint8_t* packet, std::size_t size, const HapTexture& tex, std::size_t chunk,
                    std::uint8_t* dst, std::size_t dstBytes);

} // namespace smartplayer
