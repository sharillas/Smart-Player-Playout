#pragma once
// JSON da API do motor: estado (com o tempo restante), playlist, comandos permitidos e respostas.
// Portatil; o ApiServer do motor so empurra estas strings para a rede.

#include "smartplayer/core/project.h"
#include "smartplayer/core/protocol.h"

#include <string>

namespace smartplayer {

// {"type":"state","serverTimeMs":..,"engine":{..},"project":"..","cue":{..},"countdown":{..},"outputs":[..]}
// `serverTimeMs` = relogio do motor (epoch, ms): o cliente interpola o tempo restante a partir dele.
std::string apiStateJson(const protocol::EngineStatus& s, const Project& p, long long serverTimeMs);

// {"type":"playlist","project":"..","cues":[{index,id,label,name,duration,loops}]}; duration 0 = desconhecida.
std::string apiPlaylistJson(const Project& p);

// Valor de "cmd" de uma linha JSON; "" se nao for um objeto com "cmd" de texto.
std::string apiCommandName(const std::string& jsonLine);

// Lista branca do que a rede pode mandar ao motor (nunca shutdown/restart/load_project/set_settings/reload_api).
bool apiCommandAllowed(const std::string& name);

// {"type":"reply","id":<do pedido, se numero ou texto curto>, ...campos da resposta do motor}
std::string apiReply(const std::string& requestLine, const std::string& engineResponseLine);

} // namespace smartplayer
