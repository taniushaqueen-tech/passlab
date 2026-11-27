#pragma once
// Algoritm 3: HASHING securizat al parolei
//   scrypt (memory-hard, familia Argon2) prin OpenSSL, cu salt aleator de 16 octeți (CSPRNG).
//   Format de stocare (stil PHC):  $scrypt$ln=15,r=8,p=3$<salt_base64>$<hash_base64>
//   Verificarea folosește comparare în timp constant.
#include <string>

struct HashResult {
    std::string encoded;
    int logN = 0;
    int r = 0;
    int p = 0;
    int saltBytes = 0;
    int hashBytes = 0;
    double millis = 0;
};

// Aruncă std::runtime_error dacă hashing-ul eșuează.
HashResult hashPassword(const std::string& password);

// true = parola corespunde. Dacă hash-ul e invalid, returnează false și completează `error`.
bool verifyPassword(const std::string& password, const std::string& encoded, std::string& error);
