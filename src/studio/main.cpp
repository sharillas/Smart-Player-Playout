#include "main_window.h"

#include <QApplication>
#include <QIcon>
#include <QLocale>
#include <QProcess>
#include "app_info.h"
#include "smartplayer/core/paths.h"
#include "smartplayer/core/startup.h"
#include "ui/theme.h"

#include <QSettings>
#include <QTranslator>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName(appinfo::kOrganization);
    // As definições guardadas ficam em "Smart Player Studio".
    QApplication::setApplicationName(QStringLiteral("Smart Player Studio"));
    QApplication::setApplicationDisplayName(QStringLiteral("Smart Player"));
    QApplication::setApplicationVersion(QStringLiteral(SMARTPLAYER_VERSION));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/branding/smartplayer-icon-256.png")));

    // O Studio abriu: a "saida intencional" anterior ja nao vale (o operador esta de volta).
    smartplayer::clearStopMarker(smartplayer::paths::stopMarkerFile());

    // Tema do Studio (cores, botoes de palco): tudo em ui/theme.
    theme::apply(app);

    // Idioma: escolha guardada, senão o do sistema (português -> pt_PT, resto -> inglês).
    QString lang = QSettings().value(QStringLiteral("language")).toString();
    if (lang.isEmpty())
        lang = QLocale::system().language() == QLocale::Portuguese ? QStringLiteral("pt_PT") : QStringLiteral("en");
    QTranslator translator;
    if (lang == QStringLiteral("pt_PT") && translator.load(QStringLiteral(":/i18n/smartplayer_studio_pt_PT.qm")))
        QApplication::installTranslator(&translator);

    int rc = 0;
    {
        MainWindow w;
        w.show();
        rc = QApplication::exec();
    }
    // Definições → língua → "reabrir já": abre outra vez (o motor nunca parou).
    if (qApp->property("smartplayerRestart").toBool()) QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
    return rc;
}
