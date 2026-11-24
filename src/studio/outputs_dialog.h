#pragma once
// Saídas (Ctrl+;): resolução de trabalho e para onde vai a imagem — ecrãs em
// ecrã inteiro (com o nome do monitor e a placa gráfica), janelas e NDI.
// As alterações são aplicadas ao vivo (liveChanged); Cancelar repõe o original.

#include "engine_client.h"
#include "smartplayer/core/project.h"
#include "smartplayer/core/protocol.h"

#include <QDialog>

#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QStackedWidget;

class OutputsDialog : public QDialog {
    Q_OBJECT
public:
    OutputsDialog(int width, int height, const std::vector<smartplayer::Output>& outputs, EngineClient* engine,
                  QWidget* parent = nullptr);

    int canvasWidth() const;
    int canvasHeight() const;
    std::vector<smartplayer::Output> outputs() const { return outputs_; }

signals:
    void liveChanged(); // aplicar já ao motor (o MainWindow lê outputs()/canvasWidth())

private:
    void refreshDisplays();
    void setDisplays(std::vector<smartplayer::protocol::DisplayInfo> displays, bool fromEngine);
    void rebuildList();
    void showOutput(int index);
    void commitForm();
    void changed();
    void addOutput(smartplayer::OutputType type);
    void removeOutput();
    void identify();
    void updateStatus();
    void updateDisplaysInfo(); // lista de ecras ligados com ON/OFF
    QString displayLabel(const smartplayer::protocol::DisplayInfo& d) const;

    EngineClient* engine_;
    std::vector<smartplayer::Output> outputs_;
    std::vector<smartplayer::protocol::DisplayInfo> displays_;
    int current_ = -1;
    bool loading_ = false;

    QComboBox* preset_ = nullptr;
    QSpinBox* width_ = nullptr;
    QSpinBox* height_ = nullptr;
    QListWidget* list_ = nullptr;
    QWidget* form_ = nullptr;
    QLineEdit* name_ = nullptr;
    QCheckBox* enabled_ = nullptr;
    QComboBox* type_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QComboBox* display_ = nullptr;
    QSpinBox* winW_ = nullptr;
    QSpinBox* winH_ = nullptr;
    QLineEdit* ndiName_ = nullptr;
    QCheckBox* ndiAlpha_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* source_ = nullptr;
    QLabel* displaysInfo_ = nullptr; // ecras externos: ID, resolucao, placa grafica, ON/OFF
    QLabel* singleScreenNote_ = nullptr; // "so ha um ecra": a saida abre em janela pequena
    QLabel* primaryScreenNote_ = nullptr; // o ecra escolhido e o principal (o do operador)
    void updateScreenNotes();
};
