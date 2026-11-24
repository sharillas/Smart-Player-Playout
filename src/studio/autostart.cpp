#include "autostart.h"

#include "smartplayer/core/autostart_task.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>

namespace {
struct Tr {
    Q_DECLARE_TR_FUNCTIONS(Autostart)
};
const QString kLogonTask = QStringLiteral("Smart Player Logon");
const QString kGuardTask = QStringLiteral("Smart Player Guard");

// Corre o schtasks sem shell (argumentos separados). Devolve true se terminou com código 0.
bool schtasks(const QStringList& args, QString* output) {
#ifdef Q_OS_WIN
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(QStringLiteral("schtasks"), args);
    if (!p.waitForFinished(20000)) {
        p.kill();
        if (output) *output = Tr::tr("schtasks did not answer.");
        return false;
    }
    if (output) *output = QString::fromLocal8Bit(p.readAll()).trimmed();
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
#else
    Q_UNUSED(args);
    if (output) *output = Tr::tr("Only available on Windows.");
    return false;
#endif
}

bool createTask(const QString& name, const std::string& xml, QString* error) {
    const QString file = QDir::temp().filePath(QStringLiteral("smartplayer-task-%1.xml").arg(name.right(5).trimmed()));
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = f.errorString();
        return false;
    }
    // O schtasks só aceita o XML em UTF-16 LE com BOM.
    const QString text = QString::fromUtf8(xml.data(), static_cast<qsizetype>(xml.size()));
    f.write("\xFF\xFE", 2);
    f.write(reinterpret_cast<const char*>(text.utf16()), static_cast<qint64>(text.size()) * 2);
    f.close();
    QString out;
    const bool ok = schtasks({QStringLiteral("/Create"), QStringLiteral("/TN"), name, QStringLiteral("/XML"),
                              QDir::toNativeSeparators(file), QStringLiteral("/F")},
                             &out);
    QFile::remove(file);
    if (!ok && error) *error = out;
    return ok;
}

bool deleteTask(const QString& name, QString* error) {
    QString out;
    if (schtasks({QStringLiteral("/Delete"), QStringLiteral("/TN"), name, QStringLiteral("/F")}, &out)) return true;
    if (error) *error = out;
    return false;
}

bool taskExists(const QString& name) {
    return schtasks({QStringLiteral("/Query"), QStringLiteral("/TN"), name}, nullptr);
}
} // namespace

bool installAutostartTask(const QString& watchdogExe, QString* error) {
    const std::string exe = QDir::toNativeSeparators(watchdogExe).toStdString();
    const QString domain = qEnvironmentVariable("USERDOMAIN");
    const QString user = qEnvironmentVariable("USERNAME");
    const std::string userId = user.isEmpty() ? std::string() : (domain.isEmpty() ? user : domain + QLatin1Char('\\') + user).toStdString();

    if (!createTask(kLogonTask,
                    smartplayer::buildAutostartTaskXml(exe, "--startup --logon", smartplayer::AutostartTaskKind::Logon, userId),
                    error))
        return false;
    if (!createTask(kGuardTask, smartplayer::buildAutostartTaskXml(exe, "--startup", smartplayer::AutostartTaskKind::Guard), error)) {
        deleteTask(kLogonTask, nullptr); // ou as duas, ou nenhuma
        return false;
    }
    return true;
}

bool removeAutostartTask(QString* error) {
    // Apaga as duas mesmo que uma já não exista; só falha se alguma que existe não saiu.
    bool ok = true;
    for (const QString& name : {kLogonTask, kGuardTask}) {
        if (taskExists(name) && !deleteTask(name, error)) ok = false;
    }
    return ok;
}

bool isAutostartTaskInstalled() { return taskExists(kLogonTask) && taskExists(kGuardTask); }
