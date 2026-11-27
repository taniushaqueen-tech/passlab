#pragma once
// Algoritm 2: VALIDAREA (evaluarea puterii) parolei
//   - Entropie Shannon și entropie de alfabet (lungime * log2(alfabet))
//   - Detectare de tipare: dicționar (+ majuscule, înlocuiri leet), secvențe, repetiții,
//     mers pe tastatură (graf al tastelor + FLOYD–WARSHALL pentru distanțe), ani,
//     secvențe FIBONACCI
//   - PROGRAMARE DINAMICĂ: descompunerea optimă a parolei în segmente cu număr minim de
//     încercări (estimare tip zxcvbn), în spațiul log2 pentru a evita depășirea numerică
#include <string>
#include <vector>

struct Segment {
    std::string token;   // porțiunea din parolă
    std::string type;    // dictionary | sequence | repeat | keyboard | year | fibonacci | bruteforce
    std::string detail;  // explicație în română
    double bits = 0;     // log2(număr de încercări) pentru acest segment
};

struct Criterion {
    std::string id;
    std::string label;
    bool passed = false;
};

struct Analysis {
    int length = 0;          // număr de caractere (puncte de cod Unicode)
    int poolSize = 0;        // mărimea estimată a alfabetului
    int score = 0;           // 0..4
    std::string label;       // etichetă în română
    double entropyPool = 0;     // lungime * log2(alfabet)
    double entropyShannon = 0;  // H(parolă) * lungime
    double guessBits = 0;       // log2(încercări) pe descompunerea optimă (DP)
    std::string crackOnline;    // atac online limitat (~10 încercări/s)
    std::string crackSlowHash;  // hash lent offline (~10^4 încercări/s)
    std::string crackFastHash;  // hash rapid offline, GPU (~10^10 încercări/s)
    std::vector<Criterion> criteria;
    std::vector<std::string> suggestions;
    std::vector<Segment> path;  // descompunerea optimă
};

Analysis analyzePassword(const std::string& utf8Password);
