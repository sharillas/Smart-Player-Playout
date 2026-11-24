#pragma once
// XML das tarefas agendadas do Windows que arrancam o Smart Player com o PC.
// Portátil: só gera texto (as chamadas ao `schtasks` vivem no Studio).

#include <string>

namespace smartplayer {

enum class AutostartTaskKind {
    Logon, // ao iniciar sessão (atraso de 15 s)
    Guard  // de minuto a minuto: levanta o motor/watchdog se tiverem desaparecido
};

// `userId` (opcional, "DOMÍNIO\\utilizador"): sem administrador o Windows só aceita criar o
// gatilho de início de sessão se ele disser de que utilizador é.
// O resultado é texto UTF-8 que escapa & < > " ' nos textos e NÃO leva declaração de codificação: o
// schtasks recusa XML em UTF-8 ("impossível alternar a codificação"), por isso quem o grava em
// ficheiro tem de o escrever em UTF-16 LE com BOM.
std::string buildAutostartTaskXml(const std::string& watchdogExeUtf8, const std::string& arguments,
                                  AutostartTaskKind kind, const std::string& userId = {});

} // namespace smartplayer
