#pragma once
// Descodificação por hardware (D3D11VA) sobre o dispositivo Direct3D do renderer: o FFmpeg descodifica
// para texturas da placa gráfica (NV12 / P010) e o renderer copia e converte cada frame para a textura
// BGRA da cue (video_convert). Nada aqui toca no contexto de imediato do renderer; a protecção contra
// threads (ID3D11Multithread) é ligada pelo Renderer.

#include <d3d11.h>

#include <string>

struct AVBufferRef;
struct AVCodec;
struct AVCodecContext;

namespace smartplayer {

// O que o get_format decidiu (lido pelo descodificador, na mesma thread).
struct HwOpenState {
    bool refuse = false;      // só testes: SMARTPLAYER_TEST_FORCE_HW_FAIL=1 recusa o hardware
    bool decided = false;     // o get_format já foi chamado
    bool gotHardware = false; // escolheu AV_PIX_FMT_D3D11
    std::string reason;       // porque ficou em software (quando decided && !gotHardware)
};

// AVHWDeviceContext D3D11VA criado sobre o dispositivo do renderer (que fica referenciado).
class HwDevice {
public:
    HwDevice() = default;
    ~HwDevice() { reset(); }
    HwDevice(const HwDevice&) = delete;
    HwDevice& operator=(const HwDevice&) = delete;

    bool create(ID3D11Device* device, std::string* error);
    void reset();
    bool valid() const { return ref_ != nullptr; }
    AVBufferRef* ref() const { return ref_; }

private:
    AVBufferRef* ref_ = nullptr;
};

// O codec tem descodificação D3D11VA nesta build do FFmpeg?
bool codecSupportsD3d11(const AVCodec* codec);

// Prepara um contexto ainda por abrir: dispositivo, get_format (que só aceita D3D11 em 4:2:0 de 8/10 bits)
// e `extraFrames` frames de reserva no reservatório (a fila do descodificador nunca o pode esgotar).
void configureHardware(AVCodecContext* cc, const HwDevice& device, HwOpenState* state, int extraFrames);

} // namespace smartplayer
