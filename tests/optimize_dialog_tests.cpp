// Janela "Otimizar video" do Studio, a sério (plataforma offscreen): analisa ficheiros de verdade, converte um
// com o smartplayer-optimizer real e confirma que a identidade e a fonte ficam como o motor espera.
// Clips minusculos de tests/fixtures; nada de benchmarks.
#include "optimize_dialog.h"

#include "smartplayer/core/optimized_media.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QPixmap>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <functional>

using namespace smartplayer;

namespace {
int g_checks = 0, g_failures = 0;
#define CHECK(cond)                                                                       \
    do {                                                                                  \
        ++g_checks;                                                                       \
        if (!(cond)) {                                                                    \
            ++g_failures;                                                                 \
            std::fprintf(stderr, "FALHOU %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                                 \
    } while (0)

bool waitFor(const std::function<bool()>& done, int ms) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    return true;
}

bool anyLabelContains(QWidget& w, const QString& text) {
    for (const QLabel* l : w.findChildren<QLabel*>())
        if (l->text().contains(text)) return true;
    return false;
}

QPushButton* buttonNamed(QWidget& w, const QString& text) {
    for (QPushButton* b : w.findChildren<QPushButton*>())
        if (b->text() == text) return b;
    return nullptr;
}

QString notes(QTableWidget* t, int row) { return t->item(row, 6)->text(); }

// SMARTPLAYER_TEST_SHOT=<prefixo>: grava imagens da janela (offscreen) para a rever a olho.
void shot(QWidget& w, const char* what) {
    const QByteArray prefix = qgetenv("SMARTPLAYER_TEST_SHOT");
    if (prefix.isEmpty()) return;
    w.resize(1020, 560);
    w.grab().save(QString::fromLocal8Bit(prefix) + QString::fromLatin1(what) + QStringLiteral(".png"));
}

QString fixture(const char* name) { return QStringLiteral(SMARTPLAYER_FIXTURES_DIR "/") + QString::fromUtf8(name); }

QVector<OptimizeCueInput> cuesFor(const QString& optimizedForFirst = QString()) {
    return {{QStringLiteral("Q1"), QStringLiteral("Clip"), fixture("h264_hd.mp4"), optimizedForFirst},
            {QStringLiteral("Q2"), QString(), fixture("hap.mov"), QString()},
            {QStringLiteral("Q3"), QString(), fixture("does_not_exist.mp4"), QString()}};
}

void testOptimizeDialog(const QString& projectFile) {
    const QString source = fixture("h264_hd.mp4");
    const qint64 sourceSize = QFileInfo(source).size();
    QString readyId, readyPath;
    {
        OptimizeDialog dlg(projectFile, 1920, 1080, cuesFor());
        QObject::connect(&dlg, &OptimizeDialog::optimizedReady, [&](const QString& id, const QString& path) {
            readyId = id;
            readyPath = path;
        });
        auto* table = dlg.findChild<QTableWidget*>();
        CHECK(table && table->rowCount() == 3);
        if (!table) return;
        // A analise acaba para as tres linhas (a terceira nao existe).
        CHECK(waitFor([&] { return anyLabelContains(dlg, QStringLiteral("Choose what to optimize.")); }, 120000));
        CHECK(table->item(0, 2)->text().contains(QStringLiteral("H264")));
        CHECK(table->item(1, 2)->text().contains(QStringLiteral("HAP")));
        CHECK(notes(table, 2).contains(QStringLiteral("Cannot open")));
        CHECK(table->item(2, 0)->checkState() == Qt::Unchecked);
        // Escolher HAP para a primeira: marca-se sozinha e o botao fica ativo.
        auto* combo = qobject_cast<QComboBox*>(table->cellWidget(0, 3));
        CHECK(combo != nullptr);
        if (!combo) return;
        const int hapAt = combo->findData(static_cast<int>(OptTarget::Hap));
        CHECK(hapAt >= 0);
        combo->setCurrentIndex(hapAt);
        emit combo->activated(hapAt);
        CHECK(table->item(0, 0)->checkState() == Qt::Checked);
        CHECK(!table->item(0, 4)->text().isEmpty() && !table->item(0, 5)->text().isEmpty()); // estimativa de tamanho e tempo
        shot(dlg, "1_before");
        QPushButton* convert = buttonNamed(dlg, QStringLiteral("Optimize selected"));
        CHECK(convert && convert->isEnabled());
        if (!convert) return;
        convert->click();
        CHECK(dlg.findChild<QPushButton*>() != nullptr);
        // A conversao real acaba e a janela avisa o projeto.
        CHECK(waitFor([&] { return !readyId.isEmpty(); }, 120000));
        CHECK(waitFor([&] { return !convert->isHidden(); }, 20000)); // voltou ao estado de espera
        CHECK(readyId == QStringLiteral("Q1"));
        CHECK(QFileInfo::exists(readyPath) && readyPath.endsWith(QStringLiteral(".hap.mov")));
        CHECK(notes(table, 0) == QStringLiteral("Optimized."));
        CHECK(anyLabelContains(dlg, QStringLiteral("1 file(s) optimized.")));
        shot(dlg, "2_after");
    }
    // A fonte nao mudou e o motor reconhece a copia otimizada; nao sobram .part.
    CHECK(QFileInfo(source).size() == sourceSize);
    CHECK(resolveOptimized(source.toUtf8().toStdString(), readyPath.toUtf8().toStdString()) == OptimizedUse::Use);
    int parts = 0;
    for (const QFileInfo& f : QDir(QFileInfo(readyPath).absolutePath()).entryInfoList(QDir::Files))
        if (f.suffix() == QStringLiteral("part")) ++parts;
    CHECK(parts == 0);

    // Reabrir com a copia ligada: "Already optimized" e nada marcado. Com a copia em falta: aviso.
    {
        OptimizeDialog dlg(projectFile, 1920, 1080, cuesFor(readyPath));
        auto* table = dlg.findChild<QTableWidget*>();
        CHECK(table != nullptr);
        if (!table) return;
        CHECK(waitFor([&] { return anyLabelContains(dlg, QStringLiteral("Choose what to optimize.")); }, 120000));
        CHECK(notes(table, 0).contains(QStringLiteral("Already optimized.")));
        CHECK(table->item(0, 0)->checkState() == Qt::Unchecked);
    }
    {
        OptimizeDialog dlg(projectFile, 1920, 1080, cuesFor(readyPath + QStringLiteral(".missing")));
        auto* table = dlg.findChild<QTableWidget*>();
        CHECK(table != nullptr);
        if (!table) return;
        CHECK(waitFor([&] { return anyLabelContains(dlg, QStringLiteral("Choose what to optimize.")); }, 120000));
        CHECK(notes(table, 0).contains(QStringLiteral("out of date or missing")));
    }
}
} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        std::fprintf(stderr, "sem pasta temporaria\n");
        return 2;
    }
    // Perfil da maquina, logs e estado do show vao para a pasta temporaria: nada toca nos dados reais.
    qputenv("LOCALAPPDATA", QDir::toNativeSeparators(tmp.path()).toLocal8Bit());
    testOptimizeDialog(tmp.filePath(QStringLiteral("project.smartplayer")));
    std::printf("%d verificacoes, %d falhas\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
