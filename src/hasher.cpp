#include "hasher.hpp"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <semaphore>
#include <stdexcept>
#include <vector>

namespace {

// Parametri scrypt (echivalent cu recomandarea OWASP: N=2^15, r=8, p=3 ~ 32 MiB)
constexpr int kLogN = 15;
constexpr int kR = 8;
constexpr int kP = 3;
constexpr size_t kSaltLen = 16;
constexpr size_t kHashLen = 32;
constexpr uint64_t kMaxMem = 256ull * 1024 * 1024;

// Cel mult 4 calcule scrypt simultan, ca să nu consumăm toată memoria serverului.
std::counting_semaphore<4> gSlots(4);
struct Slot {
    Slot() { gSlots.acquire(); }
    ~Slot() { gSlots.release(); }
};

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64encode(const unsigned char* d, size_t n) {
    std::string o;
    o.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = static_cast<uint32_t>(d[i]) << 16;
        if (i + 1 < n) v |= static_cast<uint32_t>(d[i + 1]) << 8;
        if (i + 2 < n) v |= d[i + 2];
        o += kB64[(v >> 18) & 63];
        o += kB64[(v >> 12) & 63];
        if (i + 1 < n) o += kB64[(v >> 6) & 63];
        if (i + 2 < n) o += kB64[v & 63];
    }
    return o;
}

bool b64decode(const std::string& s, std::vector<unsigned char>& out) {
    out.clear();
    uint32_t acc = 0;
    int bits = 0;
    for (char c : s) {
        if (c == '\0') return false;
        const char* p = std::strchr(kB64, c);
        if (!p) return false;
        acc = (acc << 6) | static_cast<uint32_t>(p - kB64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<unsigned char>((acc >> bits) & 0xFF));
        }
    }
    return true;
}

std::vector<std::string> split(const std::string& s, char delim) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const size_t pos = s.find(delim, start);
        if (pos == std::string::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

}  // namespace

HashResult hashPassword(const std::string& password) {
    unsigned char salt[kSaltLen];
    unsigned char key[kHashLen];
    if (RAND_bytes(salt, static_cast<int>(kSaltLen)) != 1) throw std::runtime_error("CSPRNG indisponibil");

    const auto t0 = std::chrono::steady_clock::now();
    {
        Slot guard;
        if (EVP_PBE_scrypt(password.data(), password.size(), salt, kSaltLen, 1ull << kLogN, kR, kP, kMaxMem,
                           key, kHashLen) != 1)
            throw std::runtime_error("scrypt a eșuat");
    }
    const auto t1 = std::chrono::steady_clock::now();

    HashResult res;
    char params[64];
    std::snprintf(params, sizeof params, "ln=%d,r=%d,p=%d", kLogN, kR, kP);
    res.encoded = std::string("$scrypt$") + params + "$" + b64encode(salt, kSaltLen) + "$" +
                  b64encode(key, kHashLen);
    res.logN = kLogN;
    res.r = kR;
    res.p = kP;
    res.saltBytes = static_cast<int>(kSaltLen);
    res.hashBytes = static_cast<int>(kHashLen);
    res.millis = std::chrono::duration<double, std::milli>(t1 - t0).count();
    OPENSSL_cleanse(key, sizeof key);
    return res;
}

bool verifyPassword(const std::string& password, const std::string& encoded, std::string& error) {
    error.clear();
    const auto parts = split(encoded, '$');
    if (parts.size() != 5 || !parts[0].empty() || parts[1] != "scrypt") {
        error = "Format de hash necunoscut. Se așteaptă $scrypt$ln=..,r=..,p=..$salt$hash";
        return false;
    }
    int ln = 0, r = 0, p = 0;
    char extra = 0;
    if (std::sscanf(parts[2].c_str(), "ln=%d,r=%d,p=%d%c", &ln, &r, &p, &extra) != 3) {
        error = "Parametrii scrypt din hash sunt invalizi.";
        return false;
    }
    // Limite stricte: hash-ul vine de la utilizator, deci nu acceptăm costuri arbitrare.
    if (ln < 10 || ln > kLogN || r < 1 || r > 8 || p < 1 || p > 4) {
        error = "Parametrii scrypt din hash sunt în afara limitelor acceptate.";
        return false;
    }
    std::vector<unsigned char> salt, expected;
    if (!b64decode(parts[3], salt) || !b64decode(parts[4], expected) || salt.size() < 8 || salt.size() > 64 ||
        expected.size() < 16 || expected.size() > 64) {
        error = "Salt-ul sau hash-ul nu sunt valide (base64).";
        return false;
    }

    std::vector<unsigned char> key(expected.size());
    {
        Slot guard;
        if (EVP_PBE_scrypt(password.data(), password.size(), salt.data(), salt.size(), 1ull << ln,
                           static_cast<uint64_t>(r), static_cast<uint64_t>(p), kMaxMem, key.data(),
                           key.size()) != 1) {
            error = "Calculul scrypt a eșuat.";
            return false;
        }
    }
    const bool ok = CRYPTO_memcmp(key.data(), expected.data(), key.size()) == 0;
    OPENSSL_cleanse(key.data(), key.size());
    return ok;
}
