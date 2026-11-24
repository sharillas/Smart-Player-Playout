#pragma once
// Conversão de cor na placa gráfica: planos YUV / GBR / cinzento (de qualquer profundidade) para a
// textura BGRA de uma cue. É o único código novo de GPU da reprodução: camadas, efeitos, crossfades,
// saídas e NDI continuam a ler a textura BGRA como sempre.

#include "smartplayer/core/pixel_format.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <map>
#include <string>
#include <tuple>

namespace smartplayer {

using Microsoft::WRL::ComPtr;

struct VideoFrame;

class VideoConvert {
public:
    bool init(ID3D11Device* device, ID3D11DeviceContext* ctx, std::string* error);

    // Carrega os planos de um frame `Kind::Planar` e converte-os para `target` (B8G8R8A8, render
    // target do tamanho do frame). Muda o render target e o viewport do contexto: quem chama repõe-nos.
    // false = frame inválido (sem planos, stride curto, formato sem suporte) ou erro de GPU.
    bool convertPlanar(const VideoFrame& frame, ID3D11RenderTargetView* target);

    // Frame de hardware (`Kind::D3d11`, NV12 ou P010): copia a fatia da textura do descodificador para uma
    // textura própria e converte-a para `target`, com o mesmo shader. Mesmas regras de estado que acima.
    bool convertD3d11(const VideoFrame& frame, ID3D11RenderTargetView* target);
    // A placa gráfica cria e amostra texturas NV12 e P010 (necessário para o caminho de hardware).
    bool probeHardwareFormats();

    // Frame `Kind::Hap`: carrega os blocos BC (BC1 ou BC3) para uma textura propria e converte-os para `target`
    // (HAP Q: YCoCg para RGB). Mesmas regras de estado que acima. false = frame invalido ou erro de GPU.
    bool convertHap(const VideoFrame& frame, ID3D11RenderTargetView* target);
    // A placa grafica cria e amostra texturas BC1 e BC3 (necessario para o HAP direto).
    bool probeHapFormats();

private:
    struct HwSet {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> y, uv;
    };
    using HwKey = std::tuple<unsigned, unsigned, int>;
    struct HapSet {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
    };
    HapSet* hapSetFor(unsigned width, unsigned height, bool bc3);
    HwSet* hwSetFor(unsigned width, unsigned height, bool wide);
    bool draw(const void* params, ID3D11ShaderResourceView* const* srvs, int width, int height,
              ID3D11RenderTargetView* target);

    struct PlaneSet {
        ComPtr<ID3D11Texture2D> tex[4];
        ComPtr<ID3D11ShaderResourceView> srv[4];
        int w[4] = {};
        int h[4] = {};
    };
    using Key = std::tuple<int, int, int, int, int, int, int>;
    PlaneSet* planesFor(const VideoFrame& frame);

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11Buffer> cbuffer_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11BlendState> blend_;
    ComPtr<ID3D11RasterizerState> raster_;
    std::map<Key, PlaneSet> sets_; // poucos tamanhos em simultâneo (cue no ar, anterior, pré-carregadas)
    std::map<HwKey, HwSet> hwSets_;
    std::map<HwKey, HapSet> hapSets_; // largura, altura (multiplos de 4), BC3?
};

} // namespace smartplayer
