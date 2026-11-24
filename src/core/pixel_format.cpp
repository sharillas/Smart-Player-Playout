#include "smartplayer/core/pixel_format.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace smartplayer {
namespace {

// "" => 8 bit; "10le" => 10; só little-endian e profundidades que o FFmpeg realmente usa.
bool parseDepth(std::string_view s, int& bits) {
    if (s.empty()) {
        bits = 8;
        return true;
    }
    if (s.size() < 3 || s.substr(s.size() - 2) != "le") return false;
    int v = 0;
    for (const char c : s.substr(0, s.size() - 2)) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
        if (v > 99) return false;
    }
    if (v != 9 && v != 10 && v != 12 && v != 14 && v != 16) return false;
    bits = v;
    return true;
}

bool startsWith(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

PixelFormatInfo planar(int planes, int bits, int sx, int sy) {
    PixelFormatInfo f;
    f.supported = true;
    f.layout = PlaneLayout::Planar;
    f.planes = planes;
    f.bitDepth = bits;
    f.chromaShiftX = sx;
    f.chromaShiftY = sy;
    return f;
}

} // namespace

PixelFormatInfo classifyPixelFormat(const std::string& name) {
    const std::string_view n = name;
    int bits = 8;

    // gray, gray10le, ...
    if (startsWith(n, "gray")) {
        if (!parseDepth(n.substr(4), bits)) return {};
        PixelFormatInfo f = planar(1, bits, 0, 0);
        f.gray = true;
        return f;
    }
    // gbrp, gbrap (planos G, B, R [, A]): sem matriz de cor.
    if (startsWith(n, "gbrap") || startsWith(n, "gbrp")) {
        const bool alpha = startsWith(n, "gbrap");
        if (!parseDepth(n.substr(alpha ? 5 : 4), bits)) return {};
        PixelFormatInfo f = planar(alpha ? 4 : 3, bits, 0, 0);
        f.hasAlpha = alpha;
        f.rgbPlanar = true;
        return f;
    }
    // yuv420p, yuvj422p, yuva444p10le, ...
    bool jpeg = false, alpha = false;
    std::string_view rest;
    if (startsWith(n, "yuvj")) {
        jpeg = true;
        rest = n.substr(4);
    } else if (startsWith(n, "yuva")) {
        alpha = true;
        rest = n.substr(4);
    } else if (startsWith(n, "yuv")) {
        rest = n.substr(3);
    } else {
        return {};
    }
    if (rest.size() < 4 || rest[3] != 'p') return {};
    int sx = 0, sy = 0;
    const std::string_view chroma = rest.substr(0, 3);
    if (chroma == "420") sx = sy = 1;
    else if (chroma == "422") sx = 1;
    else if (chroma != "444") return {};
    if (!parseDepth(rest.substr(4), bits)) return {};
    if (jpeg && bits != 8) return {}; // yuvj só existe a 8 bit
    PixelFormatInfo f = planar(alpha ? 4 : 3, bits, sx, sy);
    f.hasAlpha = alpha;
    f.jpegRange = jpeg;
    return f;
}

ColorParams resolveColor(const std::string& space, const std::string& range, int height, bool jpegRange) {
    ColorParams c;
    if (space == "bt709") c.matrix = YuvMatrix::Bt709;
    else if (space == "smpte170m" || space == "bt470bg") c.matrix = YuvMatrix::Bt601;
    else if (space == "bt2020nc" || space == "bt2020_ncl") c.matrix = YuvMatrix::Bt2020;
    else c.matrix = height >= 720 ? YuvMatrix::Bt709 : YuvMatrix::Bt601;
    c.fullRange = jpegRange || range == "pc" || range == "full";
    return c;
}

ChromaOffset resolveChromaOffset(const std::string& location, const PixelFormatInfo& f) {
    ChromaOffset o;
    const bool unspecified = location.empty() || location == "unspecified" || location == "unknown";
    const bool leftSited = location == "left" || location == "topleft" || location == "bottomleft" ||
                           (unspecified && !f.jpegRange);
    if (f.chromaShiftX > 0 && leftSited) o.x = 0.25f;
    if (f.chromaShiftY > 0) {
        if (location == "topleft" || location == "top") o.y = 0.25f;
        else if (location == "bottomleft" || location == "bottom") o.y = -0.25f;
    }
    return o;
}

YuvToRgb yuvToRgbParams(const ColorParams& color, int bitDepth) {
    const int bits = bitDepth < 8 ? 8 : (bitDepth > 16 ? 16 : bitDepth);
    const double top = std::ldexp(1.0, bits) - 1.0; // 2^bits - 1
    const double sh = std::ldexp(1.0, bits - 8);    // 2^(bits-8)

    double kr = 0.2126, kb = 0.0722;
    if (color.matrix == YuvMatrix::Bt601) {
        kr = 0.299;
        kb = 0.114;
    } else if (color.matrix == YuvMatrix::Bt2020) {
        kr = 0.2627;
        kb = 0.0593;
    }
    const double kg = 1.0 - kr - kb;

    YuvToRgb p;
    // R = Y + 2(1-Kr) V;  B = Y + 2(1-Kb) U;  G = Y - 2Kb(1-Kb)/Kg U - 2Kr(1-Kr)/Kg V
    p.m[0][0] = 1.f;
    p.m[0][1] = 0.f;
    p.m[0][2] = static_cast<float>(2.0 * (1.0 - kr));
    p.m[1][0] = 1.f;
    p.m[1][1] = static_cast<float>(-2.0 * kb * (1.0 - kb) / kg);
    p.m[1][2] = static_cast<float>(-2.0 * kr * (1.0 - kr) / kg);
    p.m[2][0] = 1.f;
    p.m[2][1] = static_cast<float>(2.0 * (1.0 - kb));
    p.m[2][2] = 0.f;

    if (color.fullRange) {
        p.yScale = 1.f;
        p.yBias = 0.f;
        p.cScale = 1.f;
        p.cBias = static_cast<float>(-128.0 * sh / top);
    } else {
        p.yScale = static_cast<float>(top / (219.0 * sh));
        p.yBias = static_cast<float>(-16.0 / 219.0);
        p.cScale = static_cast<float>(top / (224.0 * sh));
        p.cBias = static_cast<float>(-128.0 / 224.0);
    }
    return p;
}

} // namespace smartplayer
