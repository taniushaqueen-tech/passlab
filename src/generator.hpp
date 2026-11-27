#pragma once
// Algoritm 1: GENERAREA parolei
//   - CSPRNG (OpenSSL RAND_bytes) + eșantionare uniformă prin respingere (fără bias modulo)
//   - Metoda GREEDY: întâi se satisfac constrângerile obligatorii (câte un caracter din fiecare
//     clasă aleasă, plasat pe poziții aleatorii), apoi fiecare poziție rămasă primește local
//     un caracter admisibil (diferit de vecini) fără a mai reveni asupra alegerilor făcute.
#include <cstdint>
#include <string>

constexpr int kMinPasswordLength = 8;
constexpr int kMaxPasswordLength = 128;

struct GeneratorOptions {
    int length = 16;
    bool lower = true;
    bool upper = true;
    bool digits = true;
    bool symbols = true;
    bool excludeAmbiguous = false;  // exclude 0 O 1 l I |
};

struct GeneratedPassword {
    std::string password;
    int poolSize = 0;
    double entropyBits = 0;  // ~ lungime * log2(mărimea alfabetului)
};

// Număr aleator uniform în [0, n), din CSPRNG.
uint32_t secureRandomBelow(uint32_t n);

// Returnează false și completează `error` dacă opțiunile sunt invalide.
bool generatePassword(const GeneratorOptions& options, GeneratedPassword& out, std::string& error);
