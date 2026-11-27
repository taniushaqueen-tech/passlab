#include "generator.hpp"

#include <openssl/rand.h>

#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

uint32_t randomU32() {
    uint32_t v = 0;
    if (RAND_bytes(reinterpret_cast<unsigned char*>(&v), sizeof v) != 1)
        throw std::runtime_error("CSPRNG indisponibil");
    return v;
}

std::string withoutAmbiguous(const std::string& s) {
    static const std::string ambiguous = "0O1lI|";
    std::string r;
    for (char c : s)
        if (ambiguous.find(c) == std::string::npos) r += c;
    return r;
}

}  // namespace

uint32_t secureRandomBelow(uint32_t n) {
    if (n <= 1) return 0;
    // Respingere: se aruncă primele (2^32 mod n) valori, deci restul este uniform.
    const uint32_t threshold = (0u - n) % n;
    for (;;) {
        const uint32_t r = randomU32();
        if (r >= threshold) return r % n;
    }
}

bool generatePassword(const GeneratorOptions& opt, GeneratedPassword& out, std::string& error) {
    if (opt.length < kMinPasswordLength || opt.length > kMaxPasswordLength) {
        error = "Lungimea trebuie să fie între 8 și 128 de caractere.";
        return false;
    }

    std::vector<std::string> classes;
    auto add = [&](bool enabled, const std::string& chars) {
        if (enabled) classes.push_back(opt.excludeAmbiguous ? withoutAmbiguous(chars) : chars);
    };
    add(opt.lower, "abcdefghijklmnopqrstuvwxyz");
    add(opt.upper, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    add(opt.digits, "0123456789");
    add(opt.symbols, "!@#$%^&*()-_=+[]{};:,.?/");

    if (classes.empty()) {
        error = "Selectează cel puțin un tip de caractere.";
        return false;
    }

    std::string pool;
    for (const auto& c : classes) pool += c;

    const int L = opt.length;
    std::string pw(static_cast<size_t>(L), '\0');

    // Pasul 1 (greedy): câte un caracter din fiecare clasă, pe poziții distincte aleatorii
    // (Fisher–Yates parțial pe indicii pozițiilor).
    std::vector<int> idx(static_cast<size_t>(L));
    std::iota(idx.begin(), idx.end(), 0);
    for (size_t k = 0; k < classes.size(); ++k) {
        const size_t j = k + secureRandomBelow(static_cast<uint32_t>(L - static_cast<int>(k)));
        std::swap(idx[k], idx[j]);
        const std::string& cls = classes[k];
        pw[static_cast<size_t>(idx[k])] = cls[secureRandomBelow(static_cast<uint32_t>(cls.size()))];
    }

    // Pasul 2 (greedy): fiecare poziție liberă primește un caracter admisibil local
    // (diferit de vecinul stâng și drept, dacă acesta e deja fixat).
    for (int i = 0; i < L; ++i) {
        if (pw[static_cast<size_t>(i)] != '\0') continue;
        char c = 0;
        for (int attempt = 0; attempt < 1000; ++attempt) {
            c = pool[secureRandomBelow(static_cast<uint32_t>(pool.size()))];
            const bool leftOk = (i == 0) || pw[static_cast<size_t>(i - 1)] != c;
            const bool rightOk = (i == L - 1) || pw[static_cast<size_t>(i + 1)] != c;
            if (leftOk && rightOk) break;
        }
        pw[static_cast<size_t>(i)] = c;
    }

    out.password = pw;
    out.poolSize = static_cast<int>(pool.size());
    out.entropyBits = L * std::log2(static_cast<double>(pool.size()));
    return true;
}
