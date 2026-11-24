#pragma once
// Protocolo de rede da API do motor: HTTP minimo, WebSocket (RFC 6455), SHA-1, base64 e token.
// Portatil (sem Windows nem Qt): o servidor do motor so move bytes, tudo o que decide vive aqui e e testado.

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace smartplayer::api {

constexpr std::size_t kMaxHttpHead = 8192;       // cabecalhos de um pedido
constexpr std::size_t kMaxWsPayload = 65536;     // uma mensagem WebSocket (64 KB)

std::string sha1(const std::string& data);       // 20 bytes em bruto
std::string base64Encode(const std::string& bytes);
std::string wsAcceptKey(const std::string& clientKey); // base64(sha1(key + GUID do RFC 6455))

struct HttpRequest {
    std::string method;
    std::string path;
    std::string query;                              // sem o '?'
    std::map<std::string, std::string> headers;     // nomes em minusculas, valores sem espacos nas pontas
};

enum class HttpParse { Incomplete, Bad, Ok };
// Ok quando ha "\r\n\r\n". Bad: cabecalhos > kMaxHttpHead, metodo != GET, linha inicial ou cabecalho invalidos.
HttpParse parseHttpRequest(const std::string& buffer, HttpRequest& out);

// Valor percent-decoded do parametro (o '+' fica '+': os tokens podem ser base64); "" se nao existir.
std::string queryParam(const std::string& query, const std::string& name);

bool isWebSocketUpgrade(const HttpRequest& r);     // Upgrade: websocket + Connection com "upgrade" + Sec-WebSocket-Key
std::string extractToken(const HttpRequest& r);    // "Authorization: Bearer X" (prioritario) ou ?token=X
bool tokenMatches(const std::string& expected, const std::string& given); // expected vazio => true; tempo constante

// Sem token a API fica aberta a quem a alcanca; para que uma pagina web aberta no browser do operador
// (ou DNS rebinding) nao a use: o Host tem de ser IP ou localhost e, se houver Origin, igual ao Host.
bool requestTrusted(const HttpRequest& r);

std::string httpResponse(int status, const std::string& contentType, const std::string& body); // Connection: close
std::string wsHandshakeResponse(const std::string& clientKey);
std::string wsEncodeText(const std::string& payload);  // frame de servidor (sem mascara), FIN=1
std::string wsEncodeClose(std::uint16_t code);
std::string wsEncodePong(const std::string& payload);  // payload cortado a 125 bytes
std::string wsEncodePing(const std::string& payload);  // idem; o servidor usa-o para detetar clientes parados

struct WsMessage {
    enum Type { Text, Close, Ping, Pong } type = Text;
    std::string payload;
};

// Frames de cliente (sempre com mascara). Junta fragmentos de texto. Erro e permanente.
class WsParser {
public:
    enum class Status { NeedMore, Message, Error };
    void feed(const char* data, std::size_t size);
    Status next(WsMessage& out);

private:
    std::string buf_;
    std::string frag_;
    bool inFrag_ = false;
    bool error_ = false;
};

} // namespace smartplayer::api
