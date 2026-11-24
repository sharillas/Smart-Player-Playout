#pragma once
// Janela de output: sem bordas, ocupa um monitor inteiro, sem cursor, não fecha
// com Alt+F4 e não deixa o Windows ligar o protector de ecrã.
// Se o monitor configurado não existir, abre uma janela de pré-visualização no
// monitor principal e reporta o problema - e volta ao sítio certo quando o
// monitor for ligado.
// Regra de segurança: o ecrã do operador nunca é a saída. Com um só ecrã (ou nenhum),
// uma saída Display abre numa janela pequena e normal, sem erro (ver output_placement.h),
// e passa a ecrã inteiro sozinha quando um segundo ecrã for ligado.

#include "renderer.h"
#include "smartplayer/core/project.h"

#include <windows.h>

#include <string>

namespace smartplayer {

class OutputWindow {
public:
    // Tipos Display (ecrã inteiro num ecrã) e Window (janela normal).
    OutputWindow(Renderer& renderer, const Output& config);
    ~OutputWindow();
    OutputWindow(const OutputWindow&) = delete;
    OutputWindow& operator=(const OutputWindow&) = delete;

    bool create();
    void present(bool vsync, bool testCard); // desenha o canvas (com barras pretas se o formato diferir)
    // Canvas a mostrar e o seu tamanho (para manter a proporção, sem esticar).
    void setCanvas(const std::string& canvasId, int canvasW, int canvasH);
    void placeOnMonitor();    // reposiciona (ex.: após mudança de monitores)

    const std::string& id() const { return config_.id; }
    int monitor() const { return config_.monitor; }
    bool smallWindowMode() const { return smallWindow_; } // Display sem ecrã externo: janela pequena
    const Output& config() const { return config_; }
    const std::string& detail() const { return detail_; }
    bool ok() const { return ok_; }
    const std::string& error() const { return error_; }
    bool swapChainLost() const { return lost_; }

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    bool createSwapChain();
    void resize(int w, int h);

    Renderer& renderer_;
    Output config_;
    void updateLetterbox();

    std::string canvasId_ = "C1";
    int canvasW_ = 1920;
    int canvasH_ = 1080;
    OutputMapping mapping_; // canvas inteiro, centrado e com a proporção certa
    WarpMesh mesh_;
    std::string detail_;
    HWND hwnd_ = nullptr;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID3D11RenderTargetView> rtv_;
    int width_ = 0;
    int height_ = 0;
    bool ok_ = false;
    bool lost_ = false;
    bool onRightMonitor_ = false;
    bool smallWindow_ = false;
    std::string error_;
};

} // namespace smartplayer
