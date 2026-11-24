#pragma once
// Identidade da aplicação e origem das atualizações.

#include <QString>

namespace appinfo {

inline const QString kName = QStringLiteral("Smart Player");
inline const QString kVersion = QStringLiteral(SMARTPLAYER_VERSION);
inline const QString kCopyright = QStringLiteral("Copyright (c) 2026 Smartchoice. MIT License.");
inline const QString kOrganization = QStringLiteral("SmartChoice");

// Repositório de onde vêm as atualizações (GitHub Releases), no formato "dono/repo".
// VAZIO = atualizações automáticas desligadas: ainda não existe um repositório de
// releases do Smart Player. Preencher quando existir (ver docs/ROADMAP.md).
inline const QString kUpdateRepo = QString();
inline const QString kLegacyRepo = QString(); // este projeto não tem nome antigo
inline const QString kRepoUrl = QString();
// Lista das últimas releases (para mostrar as novidades de todas as versões que faltam).
inline QString releasesApi(const QString& repo) {
    return QStringLiteral("https://api.github.com/repos/") + repo + QStringLiteral("/releases?per_page=30");
}

// Nome do instalador publicado em cada release: Smart-Player-Setup-<versão>.exe
inline const QString kInstallerPrefix = QStringLiteral("Smart-Player-Setup-");
inline const QString kLegacyInstallerPrefix = kInstallerPrefix;

} // namespace appinfo
