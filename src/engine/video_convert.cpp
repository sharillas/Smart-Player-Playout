#include "video_convert.h"

#include "smartplayer/core/log.h"
#include "video_decoder.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>

namespace smartplayer {
namespace {

// Triângulo de ecrã inteiro. As amostras entram como código / (2^bits - 1) (R16 repõe-se com `restore`);
// depois aplica-se a matriz de cor calculada no núcleo (yuvToRgbParams). O croma usa o filtro linear da
// placa, com o deslocamento da posição do croma (esquerda/centro/topo) já em unidades de uv.
constexpr char kVideoConvertShader[] = R"(
cbuffer Conv : register(b0) {
    float4 row0;     // linha 0 da matriz (xyz) e offset (w)
    float4 row1;
    float4 row2;
    float4 scl;      // yScale, yBias, cScale, cBias
    float4 misc;     // restore, temAlpha, modo (0 yuv, 1 gbr, 2 cinzento, 3 HAP BC1/BC3, 4 HAP Q YCoCg), semi-planar (NV12/P010: croma em texU.rg)
    float4 chroma;   // deslocamento do croma em uv (x, y); planar: escala de uv do croma (z, w)
    float4 hwp;      // NV12/P010 e HAP: escala de uv (visível / textura); NV12/P010: limite do croma em uv (z, w)
};
Texture2D texY : register(t0);
Texture2D texU : register(t1);
Texture2D texV : register(t2);
Texture2D texA : register(t3);
SamplerState lin : register(s0);

struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = uv;
    return o;
}

float4 PSMain(VSOut i) : SV_Target {
    if (misc.z > 2.5) {
        // HAP: a textura BC ja vem como cor (modo 3) ou como YCoCg escalado (modo 4, HAP Q).
        float4 c = texY.SampleLevel(lin, i.uv * hwp.xy, 0);
        if (misc.z > 3.5) {
            c -= float4(0.50196078, 0.50196078, 0.0, 0.0);
            float s = c.z * (255.0 / 8.0) + 1.0;
            float co = c.x / s;
            float cg = c.y / s;
            return float4(saturate(float3(c.w + co - cg, c.w + cg, c.w - co - cg)), 1.0);
        }
        return float4(saturate(c.rgb), misc.y > 0.5 ? saturate(c.a) : 1.0);
    }
    float restore = misc.x;
    bool semi = misc.w > 0.5;
    float2 uvy = semi ? i.uv * hwp.xy : i.uv;
    float y = texY.SampleLevel(lin, uvy, 0).r * restore;
    float a = misc.y > 0.5 ? texA.SampleLevel(lin, i.uv, 0).r * restore : 1.0;
    float3 rgb;
    if (misc.z > 1.5) {
        float Y = y * scl.x + scl.y;
        rgb = float3(Y, Y, Y);
    } else if (misc.z > 0.5) {
        float b = texU.SampleLevel(lin, i.uv, 0).r * restore;
        float r = texV.SampleLevel(lin, i.uv, 0).r * restore;
        rgb = float3(r, y, b);
    } else {
        float2 cuv = (semi ? uvy : i.uv * chroma.zw) + chroma.xy;
        float cb, cr;
        if (semi) {
            float2 c = texU.SampleLevel(lin, min(cuv, hwp.zw), 0).rg * restore;
            cb = c.x;
            cr = c.y;
        } else {
            cb = texU.SampleLevel(lin, cuv, 0).r * restore;
            cr = texV.SampleLevel(lin, cuv, 0).r * restore;
        }
        float3 yuv = float3(y * scl.x + scl.y, cb * scl.z + scl.w, cr * scl.z + scl.w);
        rgb = float3(dot(row0.xyz, yuv) + row0.w, dot(row1.xyz, yuv) + row1.w, dot(row2.xyz, yuv) + row2.w);
    }
    return float4(saturate(rgb), saturate(a));
}
)";

struct alignas(16) ConvParams {
    float row[3][4];
    float scale[4];
    float misc[4];
    float chroma[4];
    float hwp[4];
};

void fillMatrix(const YuvToRgb& p, ConvParams& cp) {
    for (int r = 0; r < 3; ++r) {
        cp.row[r][0] = p.m[r][0];
        cp.row[r][1] = p.m[r][1];
        cp.row[r][2] = p.m[r][2];
        cp.row[r][3] = p.offset[r];
    }
    cp.scale[0] = p.yScale;
    cp.scale[1] = p.yBias;
    cp.scale[2] = p.cScale;
    cp.scale[3] = p.cBias;
}

bool compileShader(const char* entry, const char* target, ComPtr<ID3DBlob>& out, std::string* error) {
    ComPtr<ID3DBlob> err;
    const HRESULT hr = D3DCompile(kVideoConvertShader, sizeof(kVideoConvertShader) - 1, "video_convert", nullptr,
                                  nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &err);
    if (FAILED(hr)) {
        if (error)
            *error = std::string("shader de conversão: ") +
                     (err ? static_cast<const char*>(err->GetBufferPointer()) : "erro de compilação");
        return false;
    }
    return true;
}

} // namespace

bool VideoConvert::init(ID3D11Device* device, ID3D11DeviceContext* ctx, std::string* error) {
    device_ = device;
    ctx_ = ctx;
    sets_.clear();
    hapSets_.clear();
    ComPtr<ID3DBlob> vsb, psb;
    if (!compileShader("VSMain", "vs_4_0", vsb, error) || !compileShader("PSMain", "ps_4_0", psb, error)) return false;
    if (FAILED(device_->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs_)) ||
        FAILED(device_->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps_))) {
        if (error) *error = "falha a criar os shaders de conversão";
        return false;
    }
    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(ConvParams);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable = FALSE;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    if (FAILED(device_->CreateBuffer(&cbd, nullptr, &cbuffer_)) || FAILED(device_->CreateSamplerState(&sd, &sampler_)) ||
        FAILED(device_->CreateBlendState(&bd, &blend_)) || FAILED(device_->CreateRasterizerState(&rd, &raster_))) {
        if (error) *error = "falha a criar o estado de conversão";
        return false;
    }
    return true;
}

VideoConvert::PlaneSet* VideoConvert::planesFor(const VideoFrame& f) {
    const PixelFormatInfo& pf = f.format;
    const int wide = pf.bitDepth > 8 ? 1 : 0;
    const Key key{f.width, f.height, pf.planes, wide, pf.chromaShiftX, pf.chromaShiftY, pf.rgbPlanar ? 1 : 0};
    auto it = sets_.find(key);
    if (it != sets_.end()) return &it->second;
    if (sets_.size() >= 8) sets_.erase(sets_.begin()); // poucos tamanhos de cada vez

    PlaneSet set;
    const DXGI_FORMAT fmt = wide ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
    for (int i = 0; i < pf.planes; ++i) {
        const bool chroma = (i == 1 || i == 2) && !pf.rgbPlanar;
        set.w[i] = chroma ? (f.width + (1 << pf.chromaShiftX) - 1) >> pf.chromaShiftX : f.width;
        set.h[i] = chroma ? (f.height + (1 << pf.chromaShiftY) - 1) >> pf.chromaShiftY : f.height;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(set.w[i]);
        td.Height = static_cast<UINT>(set.h[i]);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = fmt;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DYNAMIC;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &set.tex[i])) ||
            FAILED(device_->CreateShaderResourceView(set.tex[i].Get(), nullptr, &set.srv[i]))) {
            log::error("falha a criar a textura do plano " + std::to_string(i) + " " + std::to_string(set.w[i]) + "x" +
                       std::to_string(set.h[i]));
            return nullptr;
        }
    }
    return &sets_.emplace(key, std::move(set)).first->second;
}

bool VideoConvert::convertPlanar(const VideoFrame& f, ID3D11RenderTargetView* target) {
    const PixelFormatInfo& pf = f.format;
    if (!device_ || !target || !pf.supported || pf.layout != PlaneLayout::Planar || pf.planes < 1 || pf.planes > 4 ||
        f.width <= 0 || f.height <= 0)
        return false;
    const int bytes = pf.bitDepth > 8 ? 2 : 1;
    // Validar tudo antes de tocar na GPU: um frame estragado nunca pode ler fora da memória.
    for (int i = 0; i < pf.planes; ++i) {
        const bool chroma = (i == 1 || i == 2) && !pf.rgbPlanar;
        const int pw = chroma ? (f.width + (1 << pf.chromaShiftX) - 1) >> pf.chromaShiftX : f.width;
        if (!f.plane[i] || f.stride[i] < pw * bytes) return false;
    }
    PlaneSet* set = planesFor(f);
    if (!set) return false;

    for (int i = 0; i < pf.planes; ++i) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(ctx_->Map(set->tex[i].Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
        const std::size_t rowBytes = static_cast<std::size_t>(set->w[i]) * bytes;
        auto* dst = static_cast<std::uint8_t*>(m.pData);
        const std::uint8_t* src = f.plane[i];
        for (int y = 0; y < set->h[i]; ++y)
            std::memcpy(dst + static_cast<std::size_t>(y) * m.RowPitch, src + static_cast<std::size_t>(y) * f.stride[i],
                        rowBytes);
        ctx_->Unmap(set->tex[i].Get(), 0);
    }

    const YuvToRgb p = yuvToRgbParams(f.color, pf.bitDepth);
    ConvParams cp{};
    fillMatrix(p, cp);
    cp.misc[0] = pf.bitDepth > 8 ? 65535.f / static_cast<float>((1 << pf.bitDepth) - 1) : 1.f;
    cp.misc[1] = pf.hasAlpha ? 1.f : 0.f;
    cp.misc[2] = pf.gray ? 2.f : (pf.rgbPlanar ? 1.f : 0.f);
    cp.chroma[2] = cp.chroma[3] = 1.f;
    if (set->w[1] > 0 && set->h[1] > 0) {
        cp.chroma[0] = f.chromaOffset[0] / static_cast<float>(set->w[1]);
        cp.chroma[1] = f.chromaOffset[1] / static_cast<float>(set->h[1]);
        // Largura/altura ímpares: o último píxel de croma cobre só um de luma; sem esta escala o croma
        // ficava esticado (uv do luma ≠ uv do plano de croma).
        if (!pf.rgbPlanar && !pf.gray) {
            cp.chroma[2] = static_cast<float>(f.width) / static_cast<float>(set->w[1] << pf.chromaShiftX);
            cp.chroma[3] = static_cast<float>(f.height) / static_cast<float>(set->h[1] << pf.chromaShiftY);
        }
    }
    cp.hwp[0] = cp.hwp[1] = 1.f;
    cp.hwp[2] = cp.hwp[3] = 2.f;
    ID3D11ShaderResourceView* srvs[4] = {};
    for (int i = 0; i < pf.planes; ++i) srvs[i] = set->srv[i].Get();
    return draw(&cp, srvs, f.width, f.height, target);
}

VideoConvert::HwSet* VideoConvert::hwSetFor(unsigned width, unsigned height, bool wide) {
    const HwKey key{width, height, wide ? 1 : 0};
    auto it = hwSets_.find(key);
    if (it != hwSets_.end()) return &it->second;
    if (hwSets_.size() >= 8) hwSets_.erase(hwSets_.begin());

    HwSet set;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = wide ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    // Um plano de cada vez: Y como R8/R16, UV como R8G8/R16G16.
    vd.Format = wide ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
    bool ok = SUCCEEDED(device_->CreateTexture2D(&td, nullptr, &set.tex)) &&
              SUCCEEDED(device_->CreateShaderResourceView(set.tex.Get(), &vd, &set.y));
    vd.Format = wide ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
    ok = ok && SUCCEEDED(device_->CreateShaderResourceView(set.tex.Get(), &vd, &set.uv));
    if (!ok) {
        log::warn(std::string("textura ") + (wide ? "P010 " : "NV12 ") + std::to_string(width) + "x" +
                  std::to_string(height) + " sem vistas por plano nesta placa gráfica");
        return nullptr;
    }
    return &hwSets_.emplace(key, std::move(set)).first->second;
}

bool VideoConvert::probeHardwareFormats() {
    const bool ok = device_ && hwSetFor(64, 64, false) && hwSetFor(64, 64, true);
    hwSets_.clear();
    return ok;
}

bool VideoConvert::convertD3d11(const VideoFrame& f, ID3D11RenderTargetView* target) {
    auto* src = static_cast<ID3D11Texture2D*>(f.d3dTexture);
    if (!device_ || !target || !src || f.kind != VideoFrame::Kind::D3d11 || f.width <= 0 || f.height <= 0) return false;
    const bool wide = f.format.bitDepth > 8;
    D3D11_TEXTURE2D_DESC sd{};
    src->GetDesc(&sd);
    if (sd.Format != (wide ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12) || sd.MipLevels != 1 || f.d3dIndex >= sd.ArraySize ||
        static_cast<UINT>(f.width) > sd.Width || static_cast<UINT>(f.height) > sd.Height)
        return false;
    HwSet* set = hwSetFor(sd.Width, sd.Height, wide);
    if (!set) return false;
    // Só este código lê a fatia; o descodificador não a volta a usar enquanto o frame a segura.
    ctx_->CopySubresourceRegion(set->tex.Get(), 0, 0, 0, 0, src, f.d3dIndex, nullptr);

    const YuvToRgb p = yuvToRgbParams(f.color, f.format.bitDepth);
    ConvParams cp{};
    fillMatrix(p, cp);
    // P010 guarda os 10 bits nos bits altos de 16: o código máximo é 1023 << 6.
    cp.misc[0] = wide ? 65535.f / static_cast<float>(1023 << 6) : 1.f;
    cp.misc[3] = 1.f;
    const float cw = static_cast<float>(sd.Width) * 0.5f;
    const float ch = static_cast<float>(sd.Height) * 0.5f;
    cp.chroma[0] = f.chromaOffset[0] / cw;
    cp.chroma[1] = f.chromaOffset[1] / ch;
    cp.chroma[2] = cp.chroma[3] = 1.f;
    cp.hwp[0] = static_cast<float>(f.width) / static_cast<float>(sd.Width);
    cp.hwp[1] = static_cast<float>(f.height) / static_cast<float>(sd.Height);
    cp.hwp[2] = (static_cast<float>((f.width + 1) / 2) - 0.5f) / cw;  // como o limite de uma textura só visível
    cp.hwp[3] = (static_cast<float>((f.height + 1) / 2) - 0.5f) / ch;
    ID3D11ShaderResourceView* srvs[4] = {set->y.Get(), set->uv.Get(), nullptr, nullptr};
    return draw(&cp, srvs, f.width, f.height, target);
}

VideoConvert::HapSet* VideoConvert::hapSetFor(unsigned width, unsigned height, bool bc3) {
    const HwKey key{width, height, bc3 ? 1 : 0};
    auto it = hapSets_.find(key);
    if (it != hapSets_.end()) return &it->second;
    if (hapSets_.size() >= 8) hapSets_.erase(hapSets_.begin());

    HapSet set;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = bc3 ? DXGI_FORMAT_BC3_UNORM : DXGI_FORMAT_BC1_UNORM; // nunca SRGB: o HAP guarda os valores tal e qual
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = td.Format;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    vd.Texture2D.MipLevels = 1;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &set.tex)) ||
        FAILED(device_->CreateShaderResourceView(set.tex.Get(), &vd, &set.srv))) {
        log::warn(std::string("textura ") + (bc3 ? "BC3 " : "BC1 ") + std::to_string(width) + "x" + std::to_string(height) +
                  " nao criada nesta placa grafica");
        return nullptr;
    }
    return &hapSets_.emplace(key, std::move(set)).first->second;
}

bool VideoConvert::probeHapFormats() {
    const bool ok = device_ && hapSetFor(64, 64, false) && hapSetFor(64, 64, true);
    hapSets_.clear();
    return ok;
}

bool VideoConvert::convertHap(const VideoFrame& f, ID3D11RenderTargetView* target) {
    if (!device_ || !target || f.kind != VideoFrame::Kind::Hap || f.width <= 0 || f.height <= 0 ||
        f.width > kHapMaxDimension || f.height > kHapMaxDimension)
        return false;
    const bool bc3 = f.hapFormat != HapTexFormat::Dxt1;
    // Validar antes de tocar na GPU: um buffer curto nunca pode ler fora da memoria.
    if (f.hap.size() < hapTextureBytes(f.hapFormat, f.width, f.height)) return false;
    const unsigned w4 = static_cast<unsigned>((f.width + 3) / 4 * 4);
    const unsigned h4 = static_cast<unsigned>((f.height + 3) / 4 * 4);
    HapSet* set = hapSetFor(w4, h4, bc3);
    if (!set) return false;
    ctx_->UpdateSubresource(set->tex.Get(), 0, nullptr, f.hap.data(), (w4 / 4) * (bc3 ? 16u : 8u), 0);

    ConvParams cp{};
    cp.misc[0] = 1.f;
    cp.misc[1] = f.hapFormat == HapTexFormat::Dxt5 ? 1.f : 0.f; // BC1 e HAP Q: sem alpha
    cp.misc[2] = f.hapFormat == HapTexFormat::YcocgDxt5 ? 4.f : 3.f;
    cp.chroma[2] = cp.chroma[3] = 1.f;
    // Textura arredondada a multiplos de 4: so a parte visivel se mostra (sem esticar).
    cp.hwp[0] = static_cast<float>(f.width) / static_cast<float>(w4);
    cp.hwp[1] = static_cast<float>(f.height) / static_cast<float>(h4);
    cp.hwp[2] = cp.hwp[3] = 2.f;
    ID3D11ShaderResourceView* srvs[4] = {set->srv.Get(), nullptr, nullptr, nullptr};
    return draw(&cp, srvs, f.width, f.height, target);
}

bool VideoConvert::draw(const void* params, ID3D11ShaderResourceView* const* srvs, int width, int height,
                        ID3D11RenderTargetView* target) {
    D3D11_MAPPED_SUBRESOURCE cm{};
    if (FAILED(ctx_->Map(cbuffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &cm))) return false;
    std::memcpy(cm.pData, params, sizeof(ConvParams));
    ctx_->Unmap(cbuffer_.Get(), 0);

    ID3D11ShaderResourceView* bound[4] = {srvs[0], srvs[1], srvs[2], srvs[3]};
    ID3D11RenderTargetView* rtv = target;
    ID3D11Buffer* cb = cbuffer_.Get();
    ID3D11SamplerState* smp = sampler_.Get();
    const float factor[4] = {0, 0, 0, 0};
    ctx_->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp{0.f, 0.f, static_cast<float>(width), static_cast<float>(height), 0.f, 1.f};
    ctx_->RSSetViewports(1, &vp);
    ctx_->OMSetBlendState(blend_.Get(), factor, 0xffffffff);
    ctx_->RSSetState(raster_.Get());
    ctx_->IASetInputLayout(nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->VSSetShader(vs_.Get(), nullptr, 0);
    ctx_->PSSetShader(ps_.Get(), nullptr, 0);
    ctx_->PSSetConstantBuffers(0, 1, &cb);
    ctx_->PSSetShaderResources(0, 4, bound);
    ctx_->PSSetSamplers(0, 1, &smp);
    ctx_->Draw(3, 0);
    ID3D11ShaderResourceView* none[4] = {};
    ctx_->PSSetShaderResources(0, 4, none);
    return true;
}

} // namespace smartplayer
