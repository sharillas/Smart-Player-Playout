#include "smartplayer/core/api_codec.h"

#include <algorithm>
#include <cctype>

namespace smartplayer::api {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percentDecode(const std::string& s) {
    std::string o;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && hexVal(s[i + 1]) >= 0 && hexVal(s[i + 2]) >= 0) {
            o.push_back(static_cast<char>(hexVal(s[i + 1]) * 16 + hexVal(s[i + 2])));
            i += 2;
        } else {
            o.push_back(s[i]);
        }
    }
    return o;
}

std::uint32_t rol(std::uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

// "host:porta", "[::1]:porta" ou "host" -> host sem porta (minusculas).
std::string hostOnly(const std::string& hostPort) {
    const std::string h = lower(hostPort);
    if (!h.empty() && h[0] == '[') {
        const auto e = h.find(']');
        return e == std::string::npos ? h : h.substr(0, e + 1);
    }
    const auto c = h.rfind(':');
    return c == std::string::npos ? h : h.substr(0, c);
}

bool isIpOrLocalhost(const std::string& host) {
    if (host == "localhost") return true;
    if (!host.empty() && host[0] == '[') return true; // IPv6 literal
    int dots = 0;
    if (host.empty()) return false;
    for (char c : host) {
        if (c == '.') ++dots;
        else if (c < '0' || c > '9') return false;
    }
    return dots == 3;
}

// "http://host:porta" -> host (minusculas); "" se nao for uma origem com host.
std::string originHost(const std::string& origin) {
    const auto s = origin.find("://");
    if (s == std::string::npos) return {};
    std::string rest = origin.substr(s + 3);
    const auto slash = rest.find('/');
    if (slash != std::string::npos) rest.resize(slash);
    return hostOnly(rest);
}

const char* statusText(int status) {
    switch (status) {
    case 101: return "Switching Protocols";
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 503: return "Service Unavailable";
    default: return "Error";
    }
}

} // namespace

std::string sha1(const std::string& data) {
    std::uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::string msg = data;
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8u;
    msg.push_back(static_cast<char>(0x80));
    while (msg.size() % 64 != 56) msg.push_back('\0');
    for (int i = 7; i >= 0; --i) msg.push_back(static_cast<char>((bits >> (8 * i)) & 0xFFu));

    for (std::size_t off = 0; off < msg.size(); off += 64) {
        std::uint32_t w[80];
        for (std::size_t i = 0; i < 16; ++i) {
            const auto b = [&](std::size_t k) { return static_cast<std::uint32_t>(static_cast<unsigned char>(msg[off + 4 * i + k])); };
            w[i] = (b(0) << 24) | (b(1) << 16) | (b(2) << 8) | b(3);
        }
        for (std::size_t i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
            const std::uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::string out;
    for (std::uint32_t v : h)
        for (int i = 3; i >= 0; --i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xFFu));
    return out;
}

std::string base64Encode(const std::string& in) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const std::uint32_t v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) |
                                static_cast<unsigned char>(in[i + 2]);
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(tbl[(v >> 6) & 63]);
        out.push_back(tbl[v & 63]);
    }
    if (i + 1 == in.size()) {
        const std::uint32_t v = static_cast<unsigned char>(in[i]) << 16;
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out += "==";
    } else if (i + 2 == in.size()) {
        const std::uint32_t v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8);
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(tbl[(v >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

std::string wsAcceptKey(const std::string& clientKey) {
    return base64Encode(sha1(clientKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
}

HttpParse parseHttpRequest(const std::string& buffer, HttpRequest& out) {
    const auto end = buffer.find("\r\n\r\n");
    if (end == std::string::npos) return buffer.size() > kMaxHttpHead ? HttpParse::Bad : HttpParse::Incomplete;
    if (end + 4 > kMaxHttpHead) return HttpParse::Bad;

    out = HttpRequest{};
    const std::string head = buffer.substr(0, end);
    const auto lineEnd = head.find("\r\n");
    const std::string first = head.substr(0, lineEnd);
    const auto sp1 = first.find(' ');
    const auto sp2 = first.rfind(' ');
    if (sp1 == std::string::npos || sp2 == sp1) return HttpParse::Bad;
    out.method = first.substr(0, sp1);
    const std::string target = first.substr(sp1 + 1, sp2 - sp1 - 1);
    const std::string version = first.substr(sp2 + 1);
    if (out.method != "GET" || target.empty() || target[0] != '/' || version.rfind("HTTP/1.", 0) != 0) return HttpParse::Bad;
    const auto q = target.find('?');
    out.path = target.substr(0, q);
    if (q != std::string::npos) out.query = target.substr(q + 1);

    std::size_t pos = lineEnd == std::string::npos ? head.size() : lineEnd + 2;
    int count = 0;
    while (pos < head.size()) {
        const auto e = head.find("\r\n", pos);
        const std::string line = head.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        pos = e == std::string::npos ? head.size() : e + 2;
        if (line.empty()) continue;
        const auto colon = line.find(':');
        if (colon == std::string::npos || colon == 0 || ++count > 64) return HttpParse::Bad;
        out.headers[lower(line.substr(0, colon))] = trim(line.substr(colon + 1));
    }
    return HttpParse::Ok;
}

std::string queryParam(const std::string& query, const std::string& name) {
    std::size_t pos = 0;
    while (pos <= query.size()) {
        const auto amp = query.find('&', pos);
        const std::string pair = query.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        const auto eq = pair.find('=');
        const std::string key = percentDecode(pair.substr(0, eq));
        if (key == name) return eq == std::string::npos ? std::string() : percentDecode(pair.substr(eq + 1));
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return {};
}

bool isWebSocketUpgrade(const HttpRequest& r) {
    const auto up = r.headers.find("upgrade");
    const auto conn = r.headers.find("connection");
    const auto key = r.headers.find("sec-websocket-key");
    if (up == r.headers.end() || conn == r.headers.end() || key == r.headers.end() || key->second.empty()) return false;
    return lower(up->second) == "websocket" && lower(conn->second).find("upgrade") != std::string::npos;
}

std::string extractToken(const HttpRequest& r) {
    const auto a = r.headers.find("authorization");
    if (a != r.headers.end() && a->second.size() > 7 && lower(a->second.substr(0, 7)) == "bearer ") return trim(a->second.substr(7));
    return queryParam(r.query, "token");
}

bool tokenMatches(const std::string& expected, const std::string& given) {
    if (expected.empty()) return true;
    unsigned diff = expected.size() == given.size() ? 0u : 1u;
    const std::size_t n = std::max(expected.size(), given.size());
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char a = i < expected.size() ? static_cast<unsigned char>(expected[i]) : 0;
        const unsigned char b = i < given.size() ? static_cast<unsigned char>(given[i]) : 0;
        diff |= static_cast<unsigned>(a ^ b);
    }
    return diff == 0;
}

bool requestTrusted(const HttpRequest& r) {
    const auto h = r.headers.find("host");
    const auto o = r.headers.find("origin");
    std::string host;
    if (h != r.headers.end()) {
        host = hostOnly(h->second);
        if (!isIpOrLocalhost(host)) return false;
    }
    if (o != r.headers.end()) {
        const std::string oh = originHost(o->second);
        if (oh.empty() || h == r.headers.end() || oh != host) return false;
    }
    return true;
}

std::string httpResponse(int status, const std::string& contentType, const std::string& body) {
    return "HTTP/1.1 " + std::to_string(status) + " " + statusText(status) + "\r\nContent-Type: " + contentType +
           "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body;
}

std::string wsHandshakeResponse(const std::string& clientKey) {
    return "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
           wsAcceptKey(clientKey) + "\r\n\r\n";
}

namespace {
std::string wsFrame(unsigned char opcode, const std::string& payload) {
    std::string f;
    f.push_back(static_cast<char>(0x80 | opcode));
    const std::size_t n = payload.size();
    if (n < 126) {
        f.push_back(static_cast<char>(n));
    } else if (n <= 65535) {
        f.push_back(126);
        f.push_back(static_cast<char>((n >> 8) & 0xFF));
        f.push_back(static_cast<char>(n & 0xFF));
    } else {
        f.push_back(127);
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<char>((static_cast<std::uint64_t>(n) >> (8 * i)) & 0xFF));
    }
    return f + payload;
}
} // namespace

std::string wsEncodeText(const std::string& payload) { return wsFrame(0x1, payload); }

std::string wsEncodeClose(std::uint16_t code) {
    std::string p;
    p.push_back(static_cast<char>((code >> 8) & 0xFF));
    p.push_back(static_cast<char>(code & 0xFF));
    return wsFrame(0x8, p);
}

std::string wsEncodePong(const std::string& payload) { return wsFrame(0xA, payload.substr(0, 125)); }

std::string wsEncodePing(const std::string& payload) { return wsFrame(0x9, payload.substr(0, 125)); }

void WsParser::feed(const char* data, std::size_t size) {
    if (!error_) buf_.append(data, size);
}

WsParser::Status WsParser::next(WsMessage& out) {
    if (error_) return Status::Error;
    const auto fail = [&] {
        error_ = true;
        buf_.clear();
        return Status::Error;
    };
    for (;;) {
        if (buf_.size() < 2) return Status::NeedMore;
        const auto b0 = static_cast<unsigned char>(buf_[0]);
        const auto b1 = static_cast<unsigned char>(buf_[1]);
        const bool fin = (b0 & 0x80) != 0;
        const unsigned opcode = b0 & 0x0Fu;
        if ((b0 & 0x70) != 0 || (b1 & 0x80) == 0) return fail(); // RSV ou sem mascara
        std::size_t off = 2;
        std::uint64_t len = b1 & 0x7Fu;
        if (len == 126) {
            if (buf_.size() < 4) return Status::NeedMore;
            len = (static_cast<std::uint64_t>(static_cast<unsigned char>(buf_[2])) << 8) | static_cast<unsigned char>(buf_[3]);
            off = 4;
        } else if (len == 127) {
            if (buf_.size() < 10) return Status::NeedMore;
            len = 0;
            for (int i = 0; i < 8; ++i) len = (len << 8) | static_cast<unsigned char>(buf_[2 + static_cast<std::size_t>(i)]);
            off = 10;
        }
        if (len > kMaxWsPayload) return fail();
        const bool control = opcode >= 0x8;
        if (control && (!fin || len > 125)) return fail();
        if (opcode != 0x0 && opcode != 0x1 && opcode != 0x8 && opcode != 0x9 && opcode != 0xA) return fail();
        const std::size_t total = off + 4 + static_cast<std::size_t>(len);
        if (buf_.size() < total) return Status::NeedMore;

        const unsigned char key[4] = {static_cast<unsigned char>(buf_[off]), static_cast<unsigned char>(buf_[off + 1]),
                                      static_cast<unsigned char>(buf_[off + 2]), static_cast<unsigned char>(buf_[off + 3])};
        std::string payload(static_cast<std::size_t>(len), '\0');
        for (std::size_t i = 0; i < payload.size(); ++i)
            payload[i] = static_cast<char>(static_cast<unsigned char>(buf_[off + 4 + i]) ^ key[i % 4]);
        buf_.erase(0, total);

        if (control) {
            out.payload = std::move(payload);
            out.type = opcode == 0x8 ? WsMessage::Close : opcode == 0x9 ? WsMessage::Ping : WsMessage::Pong;
            return Status::Message;
        }
        if (opcode == 0x1) {
            if (inFrag_) return fail();
            if (fin) {
                out.type = WsMessage::Text;
                out.payload = std::move(payload);
                return Status::Message;
            }
            inFrag_ = true;
            frag_ = std::move(payload);
            continue;
        }
        // continuacao
        if (!inFrag_) return fail();
        frag_ += payload;
        if (frag_.size() > kMaxWsPayload) return fail();
        if (fin) {
            inFrag_ = false;
            out.type = WsMessage::Text;
            out.payload = std::move(frag_);
            frag_.clear();
            return Status::Message;
        }
    }
}

} // namespace smartplayer::api
