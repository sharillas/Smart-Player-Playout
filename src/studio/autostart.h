#pragma once
// Tarefas agendadas do Windows que arrancam o Smart Player com o PC ("Smart Player Logon" ao iniciar
// sessão e "Smart Player Guard" de minuto a minuto). Criam-se sem administrador, para o utilizador atual.

#include <QString>

// Instala as duas tarefas para o `smartplayer-watchdog.exe` indicado. Em falha, desfaz o que fez e
// devolve false com o motivo em *error.
bool installAutostartTask(const QString& watchdogExe, QString* error);
bool removeAutostartTask(QString* error);
// As duas tarefas existem.
bool isAutostartTaskInstalled();
