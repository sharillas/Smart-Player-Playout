#pragma once
// Descodificador de vídeo/imagem com FFmpeg, numa thread própria.
//
// Regras de robustez:
//  - Nada aqui lança para fora: erros passam a State::Error com mensagem.
//  - Ficheiros corrompidos/pacotes partidos são saltados; só muitos erros
//    seguidos dão erro definitivo.
//  - A fila de frames é limitada (memória constante).
//  - O destrutor pára a thread mesmo que o FFmpeg esteja bloqueado a ler
//    (interrupt callback).

#include "decode_range.h"
#include "smartplayer/core/hap_format.h"
#include "smartplayer/core/pixel_format.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace smartplayer {

struct VideoFrame {
    // Bgra: caminho de reserva (sws_scale), `bgra` com linhas contíguas. Planar: o AVFrame do FFmpeg
    // (em `holder`, sem cópia) com planos YUV/GBR/cinzento que a placa gráfica converte. D3d11: textura
    // de hardware (D3D11VA). Hap: blocos BC (DXT1/DXT5) ja descomprimidos do Snappy, que a placa grafica
    // descodifica (HAP, HAP Alpha e HAP Q).
    enum class Kind { Bgra, Planar, D3d11, Hap };
    Kind kind = Kind::Bgra;
    std::vector<std::uint8_t> bgra; // Kind::Bgra: width*height*4
    std::shared_ptr<void> holder;   // segura o AVFrame (Planar/D3d11); largar liberta o buffer ao descodificador
    const std::uint8_t* plane[4] = {}; // Planar: início de cada plano
    int stride[4] = {};
    PixelFormatInfo format;            // Planar
    ColorParams color;                 // matriz e intervalo (etiqueta do ficheiro ou regra do spec)
    float chromaOffset[2] = {0.f, 0.f}; // posição do croma (ver resolveChromaOffset)
    void* d3dTexture = nullptr;        // D3d11: ID3D11Texture2D* (matriz de texturas do descodificador)
    unsigned d3dIndex = 0;             // D3d11: fatia da matriz
    HapTexFormat hapFormat = HapTexFormat::Dxt1; // Hap: formato da textura
    std::vector<std::uint8_t> hap;     // Hap: blocos BC com as dimensoes arredondadas a multiplos de 4
    int width = 0;
    int height = 0;
    double time = 0.0; // tempo de media acumulado (tempo no ficheiro + passagem * duração da passagem)
};

// Auto: hardware (D3D11VA) quando há dispositivo e o codec o permite, senão software; qualquer falha do
// hardware passa a software (plano B). SoftwareOnly: nunca tenta o hardware.
// Quem decide é o CuePlayer (política em core/playback_policy.h), que conta as sessões de hardware.
enum class DecodeMode { Auto, SoftwareOnly };
// Gpu: HAP descomprimido (so o Snappy) pelo CPU e descodificado pela placa grafica (blocos BC).
enum class DecodePath { Software, Hardware, Gpu };

// Medições do descodificador (para o estado da API e para ver porque é que um ficheiro custa).
struct DecoderStats {
    double decodeMsAvg = 0.0;    // média do tempo de descodificação por frame (últimos 100)
    double decodeMsWorst = 0.0;  // o pior desses 100
    long long framesDecoded = 0; // frames entregues à fila
    int samples = 0;             // amostras de tempo na janela (o 1.º frame depois de abrir não conta: é custo de abrir)
    long long framesDropped = 0; // saltados porque o relógio já ia à frente (takeFrameFor)
    long long framesLate = 0;    // mostrados com mais de 2 frames de atraso
};

class VideoDecoder {
public:
    // NoVideo: ficheiro só de áudio (não é erro: a imagem fica preta).
    enum class State { Opening, Playing, Ended, Error, NoVideo };

    // Começa em `startTime` (tempo acumulado; recuperação/saltos) e toca a zona
    // In..Out `range.passes` vezes. `device` = dispositivo Direct3D do renderer (o descodificador fica
    // com uma referência); sem ele, ou com SoftwareOnly, descodifica em software.
    // `gpuDirect`: HAP, HAP Alpha e HAP Q entregam blocos BC para a placa (so em modo Auto); qualquer falha
    // passa o pacote ao FFmpeg e, depois de varias seguidas, o resto do ficheiro.
    VideoDecoder(std::string utf8Path, DecodeRange range, double startTime, DecodeMode mode = DecodeMode::Auto,
                 ID3D11Device* device = nullptr, bool gpuDirect = false);
    ~VideoDecoder();
    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;

    // Devolve o frame mais recente com time <= mediaTime (descarta os mais antigos).
    // nullptr se ainda não houver nenhum novo: quem chama mantém o anterior (frame hold).
    std::shared_ptr<VideoFrame> takeFrameFor(double mediaTime);
    // Devolve o frame mais antigo da fila (usado para arrancar o relógio).
    std::shared_ptr<VideoFrame> takeOldest();

    // Devolve um frame já usado para reaproveitar a memória.
    void recycle(std::shared_ptr<VideoFrame> frame);

    State state() const { return state_.load(); }
    // Acabou (todas as passagens) e já não há frames por mostrar.
    bool drained() const;
    std::string error() const;
    double duration() const { return duration_.load(); } // do ficheiro; 0 se desconhecida
    bool opened() const { return opened_.load(); }       // duração já conhecida (ou desistiu)
    bool isStill() const { return still_.load(); }

    // Caminho que produziu o último frame (Software até haver frames ou se o hardware não se aplica).
    DecodePath path() const { return decodePath_.load(); }
    // O hardware foi pedido e falhou (ao abrir, na escolha de formato ou a meio): continua em software.
    bool fellBackToSoftware() const { return fellBack_.load(); }
    // O hardware está a ser usado por este descodificador (contexto aberto e ainda sem plano B).
    bool hardwareSession() const { return hwSession_.load(); }
    double frameDuration() const { return frameDur_.load(); } // 1/fps; 1/30 se desconhecida
    DecoderStats stats() const;
    // Formato dos frames que a placa recebe (ex.: "yuv420p10le", ou "nv12" em hardware); vazio antes do 1.º.
    std::string pixelFormatName() const;

    // Destrói um descodificador numa thread à parte: parar uma thread a meio de
    // descodificar um frame 4K pode demorar milissegundos, e isso não pode
    // causar um soluço no output.
    static void retireAsync(std::unique_ptr<VideoDecoder> decoder);

private:
    void run();
    void fail(const std::string& message);
    std::shared_ptr<VideoFrame> allocFrame();

    const std::string path_;
    const DecodeRange range_;
    const double startTime_;
    const DecodeMode mode_;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    const bool gpuDirect_;

    std::atomic<bool> stop_{false};
    std::atomic<State> state_{State::Opening};
    std::atomic<double> duration_{0.0};
    std::atomic<bool> still_{false};
    std::atomic<bool> opened_{false};
    std::atomic<DecodePath> decodePath_{DecodePath::Software};
    std::atomic<bool> fellBack_{false};
    std::atomic<bool> hwSession_{false};
    std::atomic<double> frameDur_{1.0 / 30.0};
    std::atomic<long long> framesDropped_{0};
    std::atomic<long long> framesLate_{0};
    static constexpr int kStatSamples = 100;
    float decodeMs_[kStatSamples] = {}; // anel (protegido por mutex_)
    int decodeCount_ = 0;
    int decodeNext_ = 0;
    long long framesDecoded_ = 0;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::shared_ptr<VideoFrame>> queue_;
    std::vector<std::shared_ptr<VideoFrame>> pool_;
    std::string error_;
    std::string pixelFormat_;

    std::thread thread_;
};

} // namespace smartplayer
