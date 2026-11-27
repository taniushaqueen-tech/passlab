// PassLab - server HTTP minimal (POSIX sockets) pentru generarea, validarea și hashing-ul parolelor.
//
//   GET  /                  -> pagina web (web/index.html)
//   GET  /api/health        -> verificare stare
//   POST /api/generate      -> {length, lower, upper, digits, symbols, excludeAmbiguous}
//   POST /api/validate      -> {password}
//   POST /api/improve       -> {password}   (variante ajustate, mai puternice)
//   POST /api/hash          -> {password}
//   POST /api/verify        -> {password, hash}
//
// Parolele NU sunt stocate și NU sunt scrise în loguri.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <thread>

#include "generator.hpp"
#include "hasher.hpp"
#include "improver.hpp"
#include "json.hpp"
#include "utf8.hpp"
#include "validator.hpp"

namespace {

constexpr size_t kMaxHeaderBytes = 16 * 1024;
constexpr size_t kMaxBodyBytes = 16 * 1024;
constexpr int kMaxConnections = 64;
constexpr size_t kMaxPasswordChars = 256;

std::atomic<int> gActive{0};
std::string gWebDir = "web";

struct Request {
    std::string method;
    std::string path;
    std::string body;
};

const char* statusText(int s) {
    switch (s) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 413: return "Payload Too Large";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default: return "OK";
    }
}

bool sendAll(int fd, const std::string& data) {
    size_t off = 0;
    while (off < data.size()) {
        const ssize_t w = send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
        if (w <= 0) return false;
        off += static_cast<size_t>(w);
    }
    return true;
}

void respond(int fd, int status, const std::string& type, const std::string& body, bool noStore) {
    std::string h = "HTTP/1.1 " + std::to_string(status) + " " + statusText(status) + "\r\n";
    h += "Content-Type: " + type + "\r\n";
    h += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    h += "Connection: close\r\n";
    h += "X-Content-Type-Options: nosniff\r\n";
    h += "X-Frame-Options: DENY\r\n";
    h += "Referrer-Policy: no-referrer\r\n";
    // Dacă mai târziu adaugi fonturi/CDN la design, extinde această politică.
    h += "Content-Security-Policy: default-src 'self'; style-src 'self' 'unsafe-inline'; "
         "img-src 'self' data:; frame-ancestors 'none'\r\n";
    h += noStore ? "Cache-Control: no-store\r\n" : "Cache-Control: no-cache\r\n";
    h += "\r\n";
    sendAll(fd, h + body);
}

void respondJson(int fd, int status, const std::string& body) {
    respond(fd, status, "application/json; charset=utf-8", body, true);
}

void respondError(int fd, int status, const std::string& message) {
    respondJson(fd, status, "{\"error\":" + json::str(message) + "}");
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Returnează 0 la succes sau codul HTTP al erorii.
int readRequest(int fd, Request& req) {
    std::string buf;
    char tmp[4096];
    size_t headerEnd = std::string::npos;
    while (headerEnd == std::string::npos) {
        if (buf.size() > kMaxHeaderBytes) return 413;
        const ssize_t r = recv(fd, tmp, sizeof tmp, 0);
        if (r <= 0) return 408;
        buf.append(tmp, static_cast<size_t>(r));
        headerEnd = buf.find("\r\n\r\n");
    }
    const std::string head = buf.substr(0, headerEnd);
    std::string body = buf.substr(headerEnd + 4);

    const size_t lineEnd = head.find("\r\n");
    const std::string line = head.substr(0, lineEnd == std::string::npos ? head.size() : lineEnd);
    const size_t s1 = line.find(' ');
    const size_t s2 = (s1 == std::string::npos) ? s1 : line.find(' ', s1 + 1);
    if (s1 == std::string::npos || s2 == std::string::npos) return 400;
    req.method = line.substr(0, s1);
    req.path = line.substr(s1 + 1, s2 - s1 - 1);
    const size_t q = req.path.find('?');
    if (q != std::string::npos) req.path.resize(q);

    size_t contentLength = 0;
    size_t pos = (lineEnd == std::string::npos) ? head.size() : lineEnd + 2;
    while (pos < head.size()) {
        size_t e = head.find("\r\n", pos);
        if (e == std::string::npos) e = head.size();
        const std::string h = head.substr(pos, e - pos);
        const size_t colon = h.find(':');
        if (colon != std::string::npos && toLower(h.substr(0, colon)) == "content-length")
            contentLength = static_cast<size_t>(std::strtoull(h.c_str() + colon + 1, nullptr, 10));
        pos = e + 2;
    }
    if (contentLength > kMaxBodyBytes) return 413;
    while (body.size() < contentLength) {
        const ssize_t r = recv(fd, tmp, sizeof tmp, 0);
        if (r <= 0) return 408;
        body.append(tmp, static_cast<size_t>(r));
        if (body.size() > kMaxBodyBytes) return 413;
    }
    body.resize(contentLength);
    req.body = std::move(body);
    return 0;
}

// ---------------------------------------------------------------------------
// Fișiere statice (doar din web/, cu validare strictă a căii)
// ---------------------------------------------------------------------------
bool safePath(const std::string& p) {
    if (p.empty() || p[0] != '/') return false;
    if (p.find("..") != std::string::npos || p.find("//") != std::string::npos) return false;
    for (char c : p) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '/' || c == '.' || c == '-' || c == '_')) return false;
    }
    return true;
}

std::string mimeFor(const std::string& p) {
    const size_t dot = p.rfind('.');
    const std::string ext = (dot == std::string::npos) ? "" : toLower(p.substr(dot + 1));
    if (ext == "html") return "text/html; charset=utf-8";
    if (ext == "css") return "text/css; charset=utf-8";
    if (ext == "js") return "text/javascript; charset=utf-8";
    if (ext == "json") return "application/json; charset=utf-8";
    if (ext == "svg") return "image/svg+xml";
    if (ext == "png") return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "ico") return "image/x-icon";
    if (ext == "woff2") return "font/woff2";
    return "application/octet-stream";
}

bool serveStatic(int fd, std::string path) {
    if (path == "/") path = "/index.html";
    if (!safePath(path)) return false;
    const std::filesystem::path full = std::filesystem::path(gWebDir) / path.substr(1);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(full, ec)) return false;
    std::ifstream f(full, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    respond(fd, 200, mimeFor(path), ss.str(), false);
    return true;
}

// ---------------------------------------------------------------------------
// API
// ---------------------------------------------------------------------------
bool passwordTooLong(const std::string& pw) { return utf8::decode(pw).size() > kMaxPasswordChars; }

std::string analysisToJson(const Analysis& a) {
    std::string j = "{";
    j += "\"length\":" + std::to_string(a.length);
    j += ",\"poolSize\":" + std::to_string(a.poolSize);
    j += ",\"score\":" + std::to_string(a.score);
    j += ",\"label\":" + json::str(a.label);
    j += ",\"entropyPool\":" + json::num(a.entropyPool, 1);
    j += ",\"entropyShannon\":" + json::num(a.entropyShannon, 1);
    j += ",\"guessBits\":" + json::num(a.guessBits, 1);
    j += ",\"crackTimes\":{\"throttled\":" + json::str(a.crackThrottled) + ",\"online\":" + json::str(a.crackOnline) +
         ",\"slowHash\":" + json::str(a.crackSlowHash) + ",\"fastHash\":" + json::str(a.crackFastHash) + "}";
    j += ",\"criteria\":[";
    for (size_t i = 0; i < a.criteria.size(); ++i) {
        if (i) j += ",";
        j += "{\"id\":" + json::str(a.criteria[i].id) + ",\"label\":" + json::str(a.criteria[i].label) +
             ",\"passed\":" + json::boolean(a.criteria[i].passed) + "}";
    }
    j += "],\"suggestions\":[";
    for (size_t i = 0; i < a.suggestions.size(); ++i) {
        if (i) j += ",";
        j += json::str(a.suggestions[i]);
    }
    j += "],\"path\":[";
    for (size_t i = 0; i < a.path.size(); ++i) {
        if (i) j += ",";
        j += "{\"token\":" + json::str(a.path[i].token) + ",\"type\":" + json::str(a.path[i].type) +
             ",\"detail\":" + json::str(a.path[i].detail) + ",\"bits\":" + json::num(a.path[i].bits, 1) + "}";
    }
    j += "]}";
    return j;
}

std::string improveToJson(const ImproveResult& r) {
    std::string j = "{\"message\":" + json::str(r.message) + ",\"variants\":[";
    for (size_t i = 0; i < r.variants.size(); ++i) {
        const ImproveVariant& v = r.variants[i];
        if (i) j += ",";
        j += "{\"label\":" + json::str(v.label) + ",\"password\":" + json::str(v.password) +
             ",\"score\":" + std::to_string(v.score) + ",\"scoreLabel\":" + json::str(v.scoreLabel) +
             ",\"bits\":" + json::num(v.bits, 1) + ",\"parts\":[";
        for (size_t k = 0; k < v.parts.size(); ++k) {
            if (k) j += ",";
            j += "{\"t\":" + json::str(v.parts[k].first) + ",\"c\":" + json::boolean(v.parts[k].second) + "}";
        }
        j += "],\"changes\":[";
        for (size_t k = 0; k < v.changes.size(); ++k) {
            if (k) j += ",";
            j += json::str(v.changes[k]);
        }
        j += "]}";
    }
    j += "]}";
    return j;
}

void handleApi(int fd, const Request& req) {
    if (req.path == "/api/health") {
        respondJson(fd, 200, "{\"status\":\"ok\"}");
        return;
    }
    const bool known = req.path == "/api/generate" || req.path == "/api/validate" || req.path == "/api/improve" ||
                       req.path == "/api/hash" || req.path == "/api/verify";
    if (!known) {
        respondError(fd, 404, "Endpoint inexistent.");
        return;
    }
    if (req.method != "POST") {
        respondError(fd, 405, "Folosește metoda POST.");
        return;
    }
    json::Object o;
    if (!json::parseFlat(req.body, o)) {
        respondError(fd, 400, "Corpul cererii nu este JSON valid.");
        return;
    }

    try {
        if (req.path == "/api/generate") {
            GeneratorOptions opt;
            opt.length = json::getInt(o, "length", 16);
            opt.lower = json::getBool(o, "lower", true);
            opt.upper = json::getBool(o, "upper", true);
            opt.digits = json::getBool(o, "digits", true);
            opt.symbols = json::getBool(o, "symbols", true);
            opt.excludeAmbiguous = json::getBool(o, "excludeAmbiguous", false);
            GeneratedPassword gp;
            std::string err;
            if (!generatePassword(opt, gp, err)) {
                respondError(fd, 400, err);
                return;
            }
            respondJson(fd, 200,
                        "{\"password\":" + json::str(gp.password) + ",\"poolSize\":" + std::to_string(gp.poolSize) +
                            ",\"entropyBits\":" + json::num(gp.entropyBits, 1) + "}");
            return;
        }

        if (!json::hasString(o, "password")) {
            respondError(fd, 400, "Câmpul «password» lipsește.");
            return;
        }
        const std::string password = json::getString(o, "password");
        if (passwordTooLong(password)) {
            respondError(fd, 400, "Parola este prea lungă (maximum 256 de caractere).");
            return;
        }

        if (req.path == "/api/validate") {
            respondJson(fd, 200, analysisToJson(analyzePassword(password)));
            return;
        }
        if (req.path == "/api/improve") {
            respondJson(fd, 200, improveToJson(improvePassword(password)));
            return;
        }
        if (password.empty()) {
            respondError(fd, 400, "Introdu o parolă.");
            return;
        }
        if (req.path == "/api/hash") {
            const HashResult h = hashPassword(password);
            respondJson(fd, 200,
                        "{\"hash\":" + json::str(h.encoded) + ",\"algorithm\":\"scrypt\",\"logN\":" +
                            std::to_string(h.logN) + ",\"r\":" + std::to_string(h.r) + ",\"p\":" + std::to_string(h.p) +
                            ",\"saltBytes\":" + std::to_string(h.saltBytes) +
                            ",\"hashBytes\":" + std::to_string(h.hashBytes) + ",\"millis\":" + json::num(h.millis, 1) + "}");
            return;
        }
        // /api/verify
        if (!json::hasString(o, "hash")) {
            respondError(fd, 400, "Câmpul «hash» lipsește.");
            return;
        }
        const std::string hash = json::getString(o, "hash");
        if (hash.size() > 512) {
            respondError(fd, 400, "Hash-ul este prea lung.");
            return;
        }
        std::string err;
        const bool match = verifyPassword(password, hash, err);
        if (!err.empty()) {
            respondError(fd, 400, err);
            return;
        }
        respondJson(fd, 200, std::string("{\"match\":") + json::boolean(match) + "}");
    } catch (const std::exception&) {
        respondError(fd, 500, "Eroare internă a serverului.");
    }
}

void handleClient(int fd) {
    timeval tv{};
    tv.tv_sec = 5;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    Request req;
    const int err = readRequest(fd, req);
    if (err != 0) {
        respondError(fd, err, statusText(err));
        return;
    }
    std::fprintf(stderr, "%s %s\n", req.method.c_str(), req.path.c_str());  // fără corpul cererii!

    if (req.path.rfind("/api/", 0) == 0) {
        handleApi(fd, req);
        return;
    }
    if (req.method != "GET") {
        respondError(fd, 405, "Metodă nepermisă.");
        return;
    }
    if (!serveStatic(fd, req.path)) respondError(fd, 404, "Pagina nu a fost găsită.");
}

}  // namespace

int main() {
    signal(SIGPIPE, SIG_IGN);

    if (const char* w = std::getenv("WEB_DIR")) gWebDir = w;
    int port = 8080;
    if (const char* p = std::getenv("PORT")) port = std::atoi(p);

    const int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) {
        std::perror("socket");
        return 1;
    }
    const int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0) {
        std::perror("bind");
        return 1;
    }
    if (listen(server, 128) < 0) {
        std::perror("listen");
        return 1;
    }
    std::fprintf(stderr, "PassLab rulează pe portul %d (pagini din \"%s\")\n", port, gWebDir.c_str());

    for (;;) {
        const int client = accept(server, nullptr, nullptr);
        if (client < 0) continue;
        if (gActive.load() >= kMaxConnections) {
            respondError(client, 503, "Server ocupat, încearcă din nou.");
            close(client);
            continue;
        }
        ++gActive;
        try {
            std::thread([client] {
                handleClient(client);
                close(client);
                --gActive;
            }).detach();
        } catch (...) {
            close(client);
            --gActive;
        }
    }
}
