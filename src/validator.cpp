#include "validator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "utf8.hpp"

namespace {

// ---------------------------------------------------------------------------
// Utilitare
// ---------------------------------------------------------------------------
bool isLower(uint32_t c) { return c >= 'a' && c <= 'z'; }
bool isUpper(uint32_t c) { return c >= 'A' && c <= 'Z'; }
bool isDigit(uint32_t c) { return c >= '0' && c <= '9'; }

double cardinalityOf(uint32_t c) {
    if (isLower(c) || isUpper(c)) return 26;
    if (isDigit(c)) return 10;
    return c < 128 ? 33 : 60;
}

double binom(int n, int k) {
    double r = 1;
    for (int i = 1; i <= k; ++i) r = r * (n - k + i) / i;
    return r;
}

// Un "candidat" = un tipar găsit în parolă, pe intervalul [i, j] (inclusiv).
struct Cand {
    int i;
    int j;
    const char* type;
    double guesses;
    std::string detail;
};

// ---------------------------------------------------------------------------
// Dicționar de parole / cuvinte uzuale (rang = poziția în listă)
// ---------------------------------------------------------------------------
const std::unordered_map<std::string, int>& dictionary() {
    static const std::unordered_map<std::string, int> d = [] {
        static const char* const words[] = {
            "password", "123456", "123456789", "12345678", "12345", "1234567", "qwerty", "abc123",
            "football", "monkey", "letmein", "dragon", "111111", "baseball", "iloveyou", "trustno1",
            "sunshine", "master", "welcome", "shadow", "ashley", "password1", "admin", "login",
            "princess", "qwerty123", "starwars", "hello", "freedom", "whatever", "qazwsx", "654321",
            "superman", "1qaz2wsx", "batman", "access", "flower", "696969", "loveme", "hunter",
            "ranger", "buster", "thomas", "tigger", "robert", "soccer", "jordan", "harley",
            "charlie", "andrew", "matthew", "daniel", "jennifer", "hockey", "killer", "george",
            "123123", "cheese", "pepper", "summer", "winter", "spring", "autumn", "michael",
            "jessica", "nicole", "taylor", "hannah", "joshua", "maggie", "chocolate", "computer",
            "internet", "google", "facebook", "secret", "administrator", "guest", "welcome1",
            "test1234", "testing", "iloveu", "lovely", "angel", "mario", "samsung", "iphone",
            "naruto", "pokemon", "liverpool", "barcelona", "chelsea", "arsenal", "madrid",
            "parola", "parola123", "romania", "moldova", "chisinau", "bucuresti", "cluj", "iasi",
            "mama", "tata", "alexandru", "andrei", "maria", "elena", "ioana", "vasile", "ionut",
            "mihai", "gabriela", "cristina", "stefan", "dumitru", "iubesc", "iubire", "fotbal",
            "calculator", "student", "universitate", "securitate", "000000", "121212", "112233",
            "123321", "987654321", "1q2w3e4r", "1q2w3e", "zxcvbnm", "asdfghjkl", "qwertyuiop",
            "asdfgh", "zaq12wsx", "q1w2e3r4", "password123", "admin123", "letmein1", "abcd1234",
            "abc12345", "qwerty1", "iloveyou1", "monkey1", "dragon1", "test", "user", "root",
            "love", "pass", "welcome123", "changeme", "default", "master123", "qwertyui",
        };
        std::unordered_map<std::string, int> m;
        int rank = 1;
        for (const char* w : words) m.emplace(w, rank++);
        return m;
    }();
    return d;
}

// Normalizează un caracter pentru căutarea în dicționar.
// variant 0: doar litere mici + diacritice românești -> ASCII
// variant 1/2: în plus înlocuiri "leet" (@->a, 0->o, 3->e, $->s, 1->i sau l, ...)
char normalize(uint32_t c, int variant, bool& substituted) {
    substituted = false;
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
    if (c >= 'a' && c <= 'z') return static_cast<char>(c);
    switch (c) {
        case 0x103: case 0x102: case 0xE2: case 0xC2: return 'a';   // ă Ă â Â
        case 0xEE: case 0xCE: return 'i';                           // î Î
        case 0x219: case 0x218: case 0x15F: case 0x15E: return 's';  // ș Ș ş Ş
        case 0x21B: case 0x21A: case 0x163: case 0x162: return 't';  // ț Ț ţ Ţ
        default: break;
    }
    if (variant > 0) {
        char r = 0;
        switch (c) {
            case '@': case '4': r = 'a'; break;
            case '3': r = 'e'; break;
            case '0': r = 'o'; break;
            case '$': case '5': r = 's'; break;
            case '7': case '+': r = 't'; break;
            case '1': case '!': r = (variant == 1) ? 'i' : 'l'; break;
            default: break;
        }
        if (r) {
            substituted = true;
            return r;
        }
    }
    if (isDigit(c)) return static_cast<char>(c);
    return 0;
}

// Câte variante de majuscule/minuscule există pentru acest token (ca în zxcvbn).
double caseMultiplier(const std::vector<uint32_t>& cp, int i, int j) {
    int U = 0, L = 0;
    for (int k = i; k <= j; ++k) {
        if (isUpper(cp[static_cast<size_t>(k)])) ++U;
        else if (isLower(cp[static_cast<size_t>(k)])) ++L;
    }
    if (U == 0) return 1;
    if (L == 0) return 2;                                   // TOT CU MAJUSCULE
    if (U == 1 && isUpper(cp[static_cast<size_t>(i)])) return 2;  // Prima literă mare
    double sum = 0;
    const int m = std::min(U, L);
    for (int k = 0; k <= m; ++k) sum += binom(U + L, k);
    return sum;
}

void findDictionary(const std::vector<uint32_t>& cp, std::vector<Cand>& out) {
    const auto& dict = dictionary();
    const int n = static_cast<int>(cp.size());
    bool hasOneOrBang = false;
    for (uint32_t c : cp)
        if (c == '1' || c == '!') hasOneOrBang = true;

    for (int variant = 0; variant < 3; ++variant) {
        if (variant == 2 && !hasOneOrBang) continue;
        std::vector<char> norm(static_cast<size_t>(n));
        std::vector<char> subst(static_cast<size_t>(n));
        for (int k = 0; k < n; ++k) {
            bool s = false;
            norm[static_cast<size_t>(k)] = normalize(cp[static_cast<size_t>(k)], variant, s);
            subst[static_cast<size_t>(k)] = s ? 1 : 0;
        }
        for (int i = 0; i < n; ++i) {
            std::string w;
            int subs = 0;
            for (int j = i; j < n && j - i < 20; ++j) {
                if (norm[static_cast<size_t>(j)] == 0) break;
                w.push_back(norm[static_cast<size_t>(j)]);
                subs += subst[static_cast<size_t>(j)];
                if (w.size() < 4) continue;
                auto it = dict.find(w);
                if (it == dict.end()) continue;
                if (variant > 0 && subs == 0) continue;  // deja găsit la varianta 0
                const double cm = caseMultiplier(cp, i, j);
                const double g = it->second * cm * std::pow(2.0, subs);
                std::string d = "parolă/cuvânt uzual (#" + std::to_string(it->second) + ")";
                if (cm > 1) d += ", majuscule previzibile";
                if (subs) d += ", înlocuiri de tip leet";
                out.push_back({i, j, "dictionary", g, d});
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Secvențe (abc, 987, 2468) - pas constant, același tip de caracter
// ---------------------------------------------------------------------------
void findSequences(const std::vector<uint32_t>& cp, std::vector<Cand>& out) {
    const int n = static_cast<int>(cp.size());
    auto cls = [](uint32_t c) { return isLower(c) ? 1 : isUpper(c) ? 2 : isDigit(c) ? 3 : 0; };
    auto at = [&](int k) { return static_cast<int>(cp[static_cast<size_t>(k)]); };
    for (int i = 0; i + 2 < n; ++i) {
        const int c0 = cls(cp[static_cast<size_t>(i)]);
        if (!c0 || cls(cp[static_cast<size_t>(i + 1)]) != c0) continue;
        const int d = at(i + 1) - at(i);
        if (d == 0 || std::abs(d) > 5) continue;
        if (i > 0 && cls(cp[static_cast<size_t>(i - 1)]) == c0 && at(i) - at(i - 1) == d) continue;
        int j = i + 1;
        while (j + 1 < n && cls(cp[static_cast<size_t>(j + 1)]) == c0 && at(j + 1) - at(j) == d) ++j;
        const int len = j - i + 1;
        if (len < 3) continue;
        const uint32_t first = cp[static_cast<size_t>(i)];
        double base = (first == 'a' || first == 'A' || first == 'z' || first == 'Z' || first == '0' ||
                       first == '1' || first == '9')
                          ? 4
                          : (c0 == 3 ? 10 : 26);
        const double g = base * len * (d < 0 ? 2 : 1);
        out.push_back({i, j, "sequence", g,
                       std::string("secvență ") + (d > 0 ? "crescătoare" : "descrescătoare")});
    }
}

// ---------------------------------------------------------------------------
// Repetiții: "aaaa" sau blocuri "abcabc"
// ---------------------------------------------------------------------------
void findRepeats(const std::vector<uint32_t>& cp, std::vector<Cand>& out) {
    const int n = static_cast<int>(cp.size());
    for (int i = 0; i < n; ++i) {
        for (int k = 1; i + 2 * k <= n; ++k) {
            int r = 1;
            while (i + (r + 1) * k <= n &&
                   std::equal(cp.begin() + i, cp.begin() + i + k, cp.begin() + i + r * k))
                ++r;
            if (r < 2) continue;
            if (k == 1 && r < 3) continue;
            double unit = 1;
            for (int q = 0; q < k; ++q) unit *= cardinalityOf(cp[static_cast<size_t>(i + q)]);
            const double g = unit * r;
            std::string d = (k == 1) ? "caracter repetat de " + std::to_string(r) + " ori"
                                     : "bloc de " + std::to_string(k) + " caractere repetat de " +
                                           std::to_string(r) + " ori";
            out.push_back({i, i + k * r - 1, "repeat", g, d});
        }
    }
}

// ---------------------------------------------------------------------------
// Tastatură QWERTY: graf al tastelor + FLOYD–WARSHALL (toate perechile de distanțe)
// ---------------------------------------------------------------------------
struct Keyboard {
    static constexpr int kKeys = 36;  // 1234567890 / qwertyuiop / asdfghjkl / zxcvbnm
    std::array<std::array<int, kKeys>, kKeys> dist{};
    std::array<int, 128> index{};
    double avgDegree = 0;

    Keyboard() {
        static const char* const rows[4] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
        struct Key { int r, c; };
        std::vector<Key> keys;
        index.fill(-1);
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; rows[r][c]; ++c) {
                index[static_cast<size_t>(rows[r][c])] = static_cast<int>(keys.size());
                keys.push_back({r, c});
            }
        }
        const int INF = 1000;
        for (int a = 0; a < kKeys; ++a)
            for (int b = 0; b < kKeys; ++b) dist[a][b] = (a == b) ? 0 : INF;

        auto adjacent = [&](const Key& a, const Key& b) {
            if (a.r == b.r) return std::abs(a.c - b.c) == 1;
            const Key& up = (a.r < b.r) ? a : b;
            const Key& lo = (a.r < b.r) ? b : a;
            if (lo.r - up.r != 1) return false;
            return up.c == lo.c || up.c == lo.c + 1;  // rândurile sunt decalate cu o jumătate de tastă
        };
        int degreeSum = 0;
        for (int a = 0; a < kKeys; ++a)
            for (int b = 0; b < kKeys; ++b)
                if (a != b && adjacent(keys[a], keys[b])) {
                    dist[a][b] = 1;
                    ++degreeSum;
                }
        avgDegree = static_cast<double>(degreeSum) / kKeys;

        // Floyd–Warshall: dist[a][b] = numărul minim de "pași" între taste
        for (int k = 0; k < kKeys; ++k)
            for (int a = 0; a < kKeys; ++a)
                for (int b = 0; b < kKeys; ++b)
                    if (dist[a][k] + dist[k][b] < dist[a][b]) dist[a][b] = dist[a][k] + dist[k][b];
    }
};

const Keyboard& keyboard() {
    static const Keyboard kb;
    return kb;
}

void findKeyboardWalks(const std::vector<uint32_t>& cp, std::vector<Cand>& out) {
    const Keyboard& kb = keyboard();
    const int n = static_cast<int>(cp.size());
    auto keyIdx = [&](uint32_t c) -> int {
        if (c >= 'A' && c <= 'Z') c += 32;
        return c < 128 ? kb.index[c] : -1;
    };
    for (int i = 0; i + 2 < n; ++i) {
        const int a = keyIdx(cp[static_cast<size_t>(i)]);
        if (a < 0) continue;
        if (i > 0) {
            const int p = keyIdx(cp[static_cast<size_t>(i - 1)]);
            if (p >= 0 && kb.dist[p][a] == 1) continue;  // nu e început maxim
        }
        int j = i, cur = a;
        while (j + 1 < n) {
            const int b = keyIdx(cp[static_cast<size_t>(j + 1)]);
            if (b < 0 || kb.dist[cur][b] != 1) break;  // taste vecine <=> distanță Floyd = 1
            cur = b;
            ++j;
        }
        const int len = j - i + 1;
        if (len < 3) continue;
        const double g = Keyboard::kKeys * std::pow(kb.avgDegree, len - 1);
        out.push_back({i, j, "keyboard", g, "mers pe taste vecine (tastatură QWERTY)"});
    }
}

// ---------------------------------------------------------------------------
// Ani (1900–2099)
// ---------------------------------------------------------------------------
void findYears(const std::vector<uint32_t>& cp, std::vector<Cand>& out) {
    const int n = static_cast<int>(cp.size());
    for (int i = 0; i + 3 < n; ++i) {
        bool digits = true;
        for (int q = 0; q < 4; ++q) digits = digits && isDigit(cp[static_cast<size_t>(i + q)]);
        if (!digits) continue;
        const uint32_t a = cp[static_cast<size_t>(i)], b = cp[static_cast<size_t>(i + 1)];
        if ((a == '1' && b == '9') || (a == '2' && b == '0'))
            out.push_back({i, i + 3, "year", 130, "an calendaristic (1900–2099)"});
    }
}

// ---------------------------------------------------------------------------
// Fibonacci: cifre care concatenează termeni consecutivi (ex. 11235813)
// ---------------------------------------------------------------------------
const std::vector<std::string>& fibStrings() {
    static const std::vector<std::string> v = [] {
        std::vector<std::string> r;
        unsigned long long a = 1, b = 1;
        for (int k = 0; k < 40; ++k) {
            r.push_back(std::to_string(a));
            const unsigned long long c = a + b;
            a = b;
            b = c;
        }
        return r;
    }();
    return v;
}

void findFibonacci(const std::vector<uint32_t>& cp, std::vector<Cand>& out) {
    const auto& fib = fibStrings();
    const int n = static_cast<int>(cp.size());
    for (int i = 0; i < n; ++i) {
        if (!isDigit(cp[static_cast<size_t>(i)]) || cp[static_cast<size_t>(i)] == '0') continue;
        int bestLen = 0, bestTerms = 0;
        for (size_t k = 0; k < fib.size(); ++k) {
            int pos = i, terms = 0;
            size_t t = k;
            while (t < fib.size()) {
                const std::string& f = fib[t];
                if (pos + static_cast<int>(f.size()) > n) break;
                bool match = true;
                for (size_t q = 0; q < f.size(); ++q)
                    if (cp[static_cast<size_t>(pos) + q] != static_cast<uint32_t>(f[q])) {
                        match = false;
                        break;
                    }
                if (!match) break;
                pos += static_cast<int>(f.size());
                ++t;
                ++terms;
            }
            const int len = pos - i;
            if (terms >= 4 && len >= 5 && len > bestLen) {
                bestLen = len;
                bestTerms = terms;
            }
        }
        if (bestLen > 0)
            out.push_back({i, i + bestLen - 1, "fibonacci", 50.0 * bestTerms,
                           "secvență Fibonacci (" + std::to_string(bestTerms) + " termeni)"});
    }
}

// ---------------------------------------------------------------------------
// Formatare durate în română
// ---------------------------------------------------------------------------
std::string plural(long long n, const char* one, const char* many) {
    std::string r = std::to_string(n) + " ";
    if (n == 1) return r + one;
    const long long m = n % 100;
    if (n >= 20 && (m == 0 || m >= 20)) r += "de ";
    return r + many;
}

std::string formatDuration(double s) {
    if (s < 1) return "instantaneu";
    if (s < 59.5) return plural(std::llround(s), "secundă", "secunde");
    const double m = s / 60;
    if (m < 59.5) return plural(std::llround(m), "minut", "minute");
    const double h = m / 60;
    if (h < 23.5) return plural(std::llround(h), "oră", "ore");
    const double d = h / 24;
    if (d < 30.5) return plural(std::llround(d), "zi", "zile");
    const double mo = d / 30.44;
    if (mo < 11.5) return plural(std::llround(mo), "lună", "luni");
    const double y = d / 365.25;
    if (y < 999.5) return plural(std::llround(y), "an", "ani");
    if (y < 9.995e5) return "aprox. " + plural(std::llround(y / 1e3), "mie", "mii") + " de ani";
    if (y < 9.995e8) return "aprox. " + plural(std::llround(y / 1e6), "milion", "milioane") + " de ani";
    if (y < 1.38e10) return "aprox. " + plural(std::llround(y / 1e9), "miliard", "miliarde") + " de ani";
    return "mai mult decât vârsta universului";
}

// Timp MEDIU: un atacator găsește parola, în medie, după jumătate din încercări (deci -1 bit).
double secondsFor(double bits, double rate) {
    return std::exp2(std::min(std::max(bits - 1.0, 0.0), 1000.0)) / rate;
}

int scoreFromBits(double bits) {
    if (bits < 28) return 0;
    if (bits < 36) return 1;
    if (bits < 60) return 2;
    if (bits < 80) return 3;
    return 4;
}

}  // namespace

// ===========================================================================
// Funcția principală
// ===========================================================================
Analysis analyzePassword(const std::string& pwUtf8) {
    static const char* const kLabels[5] = {"Foarte slabă", "Slabă", "Medie", "Puternică", "Foarte puternică"};

    Analysis a;
    const std::vector<uint32_t> cp = utf8::decode(pwUtf8);
    const int n = static_cast<int>(cp.size());
    a.length = n;

    bool lo = false, up = false, di = false, sy = false, ot = false;
    for (uint32_t c : cp) {
        if (isLower(c)) lo = true;
        else if (isUpper(c)) up = true;
        else if (isDigit(c)) di = true;
        else if (c < 128) sy = true;
        else ot = true;
    }
    a.poolSize = (lo ? 26 : 0) + (up ? 26 : 0) + (di ? 10 : 0) + (sy ? 33 : 0) + (ot ? 60 : 0);

    if (n == 0) {
        a.label = "Introdu o parolă";
        for (auto [id, label] : std::vector<std::pair<const char*, const char*>>{
                 {"length", "Cel puțin 12 caractere"}, {"lower", "Litere mici"}, {"upper", "Litere mari"},
                 {"digit", "Cifre"}, {"symbol", "Simboluri"}, {"common", "Nu conține cuvinte/parole uzuale"},
                 {"patterns", "Fără secvențe, repetiții sau taste vecine"}, {"entropy", "Cel puțin 60 de biți de complexitate"}})
            a.criteria.push_back({id, label, false});
        return a;
    }

    // --- entropii simple -----------------------------------------------------
    a.entropyPool = n * std::log2(static_cast<double>(a.poolSize));
    {
        std::map<uint32_t, int> freq;
        for (uint32_t c : cp) ++freq[c];
        double h = 0;
        for (const auto& kv : freq) {
            const double p = static_cast<double>(kv.second) / n;
            h -= p * std::log2(p);
        }
        a.entropyShannon = h * n;
    }

    // --- detectarea tiparelor --------------------------------------------------
    std::vector<Cand> cands;
    findDictionary(cp, cands);
    findSequences(cp, cands);
    findRepeats(cp, cands);
    findKeyboardWalks(cp, cands);
    findYears(cp, cands);
    findFibonacci(cp, cands);

    // --- programare dinamică: acoperire optimă a parolei -------------------------
    // best[k] = minimul de log2(încercări) necesar pentru a acoperi primele k caractere,
    // fie cu un singur caracter "brute-force", fie cu un tipar care se termină la k-1.
    const double bf = std::log2(static_cast<double>(a.poolSize));
    std::vector<std::vector<int>> endingAt(static_cast<size_t>(n));
    for (size_t idx = 0; idx < cands.size(); ++idx) endingAt[static_cast<size_t>(cands[idx].j)].push_back(static_cast<int>(idx));

    std::vector<double> best(static_cast<size_t>(n) + 1, std::numeric_limits<double>::infinity());
    std::vector<int> via(static_cast<size_t>(n) + 1, -1);
    best[0] = 0;
    for (int k = 1; k <= n; ++k) {
        best[static_cast<size_t>(k)] = best[static_cast<size_t>(k - 1)] + bf;
        via[static_cast<size_t>(k)] = -1;
        for (int idx : endingAt[static_cast<size_t>(k - 1)]) {
            const Cand& c = cands[static_cast<size_t>(idx)];
            const double cost = best[static_cast<size_t>(c.i)] + std::log2(std::max(1.0, c.guesses));
            if (cost < best[static_cast<size_t>(k)]) {
                best[static_cast<size_t>(k)] = cost;
                via[static_cast<size_t>(k)] = idx;
            }
        }
    }
    a.guessBits = best[static_cast<size_t>(n)];

    // reconstruiește segmentele (de la coadă la cap)
    std::vector<Segment> segs;
    for (int k = n; k > 0;) {
        const int v = via[static_cast<size_t>(k)];
        if (v >= 0) {
            const Cand& c = cands[static_cast<size_t>(v)];
            segs.push_back({utf8::encode(cp, static_cast<size_t>(c.i), static_cast<size_t>(c.j) + 1), c.type,
                            c.detail, std::log2(std::max(1.0, c.guesses))});
            k = c.i;
        } else {
            const std::string ch = utf8::encode(cp, static_cast<size_t>(k - 1), static_cast<size_t>(k));
            if (!segs.empty() && segs.back().type == "bruteforce") {
                segs.back().token = ch + segs.back().token;
                segs.back().bits += bf;
            } else {
                segs.push_back({ch, "bruteforce", "", bf});
            }
            --k;
        }
    }
    std::reverse(segs.begin(), segs.end());
    for (auto& s : segs)
        if (s.type == "bruteforce") s.detail = "caractere fără tipar recunoscut (aleatoare)";
    a.path = segs;

    bool hasDict = false, hasSeq = false, hasRep = false, hasKb = false, hasYear = false, hasFib = false;
    for (const auto& s : segs) {
        if (s.type == "dictionary") hasDict = true;
        else if (s.type == "sequence") hasSeq = true;
        else if (s.type == "repeat") hasRep = true;
        else if (s.type == "keyboard") hasKb = true;
        else if (s.type == "year") hasYear = true;
        else if (s.type == "fibonacci") hasFib = true;
    }
    const bool hasPattern = hasSeq || hasRep || hasKb || hasYear || hasFib;

    // --- scor, etichetă, timpi de spargere -----------------------------------------
    a.score = scoreFromBits(a.guessBits);
    if (n < 8) a.score = std::min(a.score, 1);
    a.label = kLabels[a.score];
    a.crackThrottled = formatDuration(secondsFor(a.guessBits, 100.0 / 3600.0));  // 100 încercări/oră
    a.crackOnline = formatDuration(secondsFor(a.guessBits, 10.0));
    a.crackSlowHash = formatDuration(secondsFor(a.guessBits, 1e4));
    a.crackFastHash = formatDuration(secondsFor(a.guessBits, 1e10));

    // --- criterii și recomandări ------------------------------------------------------
    a.criteria = {
        {"length", "Cel puțin 12 caractere", n >= 12},
        {"lower", "Litere mici", lo},
        {"upper", "Litere mari", up},
        {"digit", "Cifre", di},
        {"symbol", "Simboluri", sy || ot},
        {"common", "Nu conține cuvinte/parole uzuale", !hasDict},
        {"patterns", "Fără secvențe, repetiții sau taste vecine", !hasPattern},
        {"entropy", "Cel puțin 60 de biți de complexitate", a.guessBits >= 60},
    };

    auto& s = a.suggestions;
    if (n < 12) s.push_back("Folosește cel puțin 12 caractere (ideal 16 sau mai multe).");
    if (!up) s.push_back("Adaugă litere mari.");
    if (!lo) s.push_back("Adaugă litere mici.");
    if (!di) s.push_back("Adaugă cifre.");
    if (!sy && !ot) s.push_back("Adaugă simboluri (ex. ! @ # $ %).");
    if (hasDict) s.push_back("Evită cuvintele și parolele uzuale, chiar și cu majuscule sau înlocuiri (a→@, o→0).");
    if (hasSeq) s.push_back("Evită secvențele de tip abc, 123 sau 13579.");
    if (hasKb) s.push_back("Evită tastele vecine (qwerty, asdf, 1qaz).");
    if (hasRep) s.push_back("Evită caracterele sau blocurile repetate (aaaa, abcabc).");
    if (hasYear) s.push_back("Evită anii și datele (ex. 1998, 2024).");
    if (hasFib) s.push_back("Evită șirurile numerice cunoscute, precum Fibonacci (11235813).");
    if (a.score < 3 && s.empty())
        s.push_back("Alege o parolă mai lungă sau o frază-parolă din mai multe cuvinte aleatoare.");

    return a;
}
