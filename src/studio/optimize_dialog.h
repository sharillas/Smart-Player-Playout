#pragma once
// "Optimize video": converte os ficheiros da playlist que esta maquina (ou outra, por perfil importado) nao toca
// bem para um formato que toque (HAP ou H.264 so com frames chave). A analise corre em segundo plano
// (smartplayer::checkFile); a conversao corre noutro processo (smartplayer-optimizer), um ficheiro de cada vez,
// com progresso e cancelamento. Nunca altera os originais: o resultado vai para a pasta "optimized" do projeto.

#include "smartplayer/core/media_model.h"
#include "smartplayer/core/optimize_plan.h"
#include "smartplayer/core/verdict.h"
#include "smartplayer/media/check_service.h"

#include <QByteArray>
#include <QDialog>
#include <QObject>
#include <QString>
#include <QVector>

class QCloseEvent;
class QComboBox;
class QLabel;
class QProcess;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QTimer;

struct OptimizeCueInput {
    QString cueId;
    QString name;
    QString path;
    QString optimizedPath;
};

// Ponte unica e permanente entre a tarefa em segundo plano e a janela (a tarefa nunca fala com uma janela
// que pode ja ter sido fechada: a janela filtra pelo numero da geracao).
class OptimizeBridge : public QObject {
    Q_OBJECT
public:
    static OptimizeBridge& instance();
signals:
    void checked(quint64 generation, int row, const smartplayer::CheckResult& result);
};

class OptimizeDialog : public QDialog {
    Q_OBJECT
public:
    OptimizeDialog(const QString& projectFile, int canvasWidth, int canvasHeight, const QVector<OptimizeCueInput>& cues,
                   QWidget* parent = nullptr);
    ~OptimizeDialog() override;

signals:
    // Uma conversao terminou bem: a cue passa a ter esta versao otimizada.
    void optimizedReady(const QString& cueId, const QString& optimizedPath);

public slots:
    void reject() override;

private:
    enum class State { Pending, Checking, Ready, CannotOpen, NothingToDo, Converting, Done, Failed };
    enum class Existing { None, Valid, OtherMachine, Stale };
    struct Row {
        OptimizeCueInput in;
        State state = State::Pending;
        smartplayer::MediaFileInfo info;
        smartplayer::Verdict verdict;
        smartplayer::OptimizeProposal proposal; // para esta maquina (do checkFile)
        double speed = 0;                       // x tempo real medido nesta maquina (0 = desconhecida)
        smartplayer::OptTarget target = smartplayer::OptTarget::None;
        bool checked = false;
        QString message; // erro/ resultado da conversao
    };

    void buildUi();
    void startNextCheck();
    void onChecked(quint64 generation, int rowIndex, const smartplayer::CheckResult& result);
    void chooseDefaults(Row& row) const;
    Existing existingOf(const Row& row) const;
    const smartplayer::MachineProfile* targetMachine() const; // nullptr se ainda nao se sabe
    void refreshRow(int index);
    void refreshAll();
    void updateTotals();
    void onTargetChosen(int index, int comboIndex);
    void onItemChanged(int index);
    void onMachineChoice(int comboIndex);
    void importProfile();
    void exportProfile();

    void startConversion();
    void startNextConversion();
    void onProcessOutput();
    void handleEvent(const QByteArray& line);
    void onProcessFinished(int exitCode);
    void finishConversion();
    void requestCancel();
    void setBusy(bool converting);

    QString formatNow(const smartplayer::MediaFileInfo& info) const;
    QString targetLabel(smartplayer::OptTarget target) const;
    QString lossText(const smartplayer::MediaFileInfo& info, smartplayer::OptTarget target) const;
    QString bytesText(double bytes) const;
    QString secondsText(double seconds) const;
    QString statusText(const Row& row) const;
    QString outDir() const;

    QString projectFile_;
    int canvasWidth_, canvasHeight_;
    QVector<Row> rows_;
    quint64 generation_ = 0;
    bool checksDone_ = false;
    bool updating_ = false;

    smartplayer::MachineProfile thisMachine_;
    bool thisMachineKnown_ = false;
    smartplayer::MachineProfile imported_;
    bool useImported_ = false;
    QString importedName_;

    // conversao
    QProcess* proc_ = nullptr;
    QVector<int> queue_;
    int queuePos_ = -1;
    int doneCount_ = 0, failedCount_ = 0;
    bool converting_ = false;
    bool cancelRequested_ = false;
    bool closeWhenIdle_ = false;
    bool gotTerminalEvent_ = false;
    bool stopQueue_ = false;
    QByteArray outBuf_;
    QString lastError_;
    QString lastOutput_;
    double fraction_ = 0;

    QTableWidget* table_ = nullptr;
    QComboBox* machineCombo_ = nullptr;
    QPushButton* exportBtn_ = nullptr;
    QLabel* totals_ = nullptr;
    QLabel* status_ = nullptr;
    QProgressBar* bar_ = nullptr;
    QPushButton* convertBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
    QPushButton* closeBtn_ = nullptr;
};
