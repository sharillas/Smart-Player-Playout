#pragma once
// Formatos de píxel de vídeo e cor (spec codecs, secção 3: cor no shader). Lógica pura e portátil:
// diz que formatos do FFmpeg o motor converte na placa gráfica (planos YUV/GBR/cinzento), que matriz
// e intervalo de cor usar, e os números que o shader aplica. Sem FFmpeg nem Windows.
#include <string>

namespace smartplayer {

enum class PlaneLayout { Packed, Planar }; // Packed = BGRA de reserva (sws_scale)

struct PixelFormatInfo {
    bool supported = false; // false = usar o caminho de reserva (sws_scale -> BGRA)
    PlaneLayout layout = PlaneLayout::Packed;
    int planes = 0;   // 1 (Y) .. 4 (YUVA)
    int bitDepth = 8; // 8, 9, 10, 12, 14 ou 16 (valores nos bits baixos de 16)
    int chromaShiftX = 0, chromaShiftY = 0; // 4:2:0 = 1,1; 4:2:2 = 1,0; 4:4:4 = 0,0
    bool hasAlpha = false;
    bool rgbPlanar = false; // gbrp / gbrap: sem matriz de cor
    bool gray = false;
    bool jpegRange = false; // yuvj*: intervalo completo mesmo sem etiqueta
};

// `ffmpegName` é o nome de av_get_pix_fmt_name (ex.: "yuv420p10le"). Desconhecido => !supported.
PixelFormatInfo classifyPixelFormat(const std::string& ffmpegName);

enum class YuvMatrix { Bt601, Bt709, Bt2020 };
struct ColorParams {
    YuvMatrix matrix = YuvMatrix::Bt709;
    bool fullRange = false;
};

// Etiqueta do ficheiro (nomes do FFmpeg: av_color_space_name / av_color_range_name; vazio ou
// "unknown" = sem etiqueta). Sem etiqueta de matriz: 709 a partir de 720 linhas, 601 abaixo.
// `jpegRange` (yuvj*) força o intervalo completo.
ColorParams resolveColor(const std::string& colorSpace, const std::string& colorRange, int height, bool jpegRange);

// Posição do croma nos formatos subamostrados: deslocamento, em píxeis de croma, a somar à coordenada de
// amostragem (0 = centrado entre os píxeis de luma). `location` = av_chroma_location_name ("left", "center",
// "topleft", "top", "bottomleft", "bottom"); vazio ou "unspecified": centro nos yuvj*, esquerda nos
// restantes (o que os codecs MPEG assumem, e o que o swscale fazia).
struct ChromaOffset {
    float x = 0.f, y = 0.f;
};
ChromaOffset resolveChromaOffset(const std::string& location, const PixelFormatInfo& format);

// Constantes do shader. As amostras entram normalizadas pelo valor máximo da profundidade
// (código / (2^bits - 1)); depois:
//   Y = y * yScale + yBias;  U = cb * cScale + cBias;  V = cr * cScale + cBias;
//   rgb = m * (Y, U, V) + offset
struct YuvToRgb {
    float m[3][3] = {};
    float offset[3] = {};
    float yScale = 1.f, yBias = 0.f, cScale = 1.f, cBias = 0.f;
};
YuvToRgb yuvToRgbParams(const ColorParams& color, int bitDepth);

} // namespace smartplayer
