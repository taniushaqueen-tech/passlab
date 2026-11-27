#include "improver.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <semaphore>

#include "generator.hpp"
#include "utf8.hpp"
#include "validator.hpp"

namespace {

constexpr int kMaxInputChars = 64;       // peste această lungime nu mai căutăm variante
constexpr int kMaxAddedChars = 16;       // câte caractere se pot adăuga cel mult
constexpr int kMaxLength = 128;
constexpr int kCandidatesPerStep = 24;   // mutări încercate la fiecare pas
constexpr int kMaxSteps = 14;

// Cel mult 2 căutări simultane, ca să nu blocăm serverul.
std::counting_semaphore<2> gSlots(2);
struct Slot {
    Slot() { gSlots.acquire(); }
    ~Slot() { gSlots.release(); }
};

const std::string kSymbols = "!@#$%^&*()-_=+[]{};:,.?/";
const std::string kLower = "abcdefghijklmnopqrstuvwxyz";
const std::string kUpper = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const std::string kDigits = "0123456789";

enum Kind { InsSymbol = 0, InsDigit, InsUpper, InsLower, FlipCase, Replace, KindCount };

struct Work {
    std::vector<uint32_t> cps;
    std::vector<char> changed;  // paralel cu cps: 1 = caracter inserat/modificat de algoritm
};

struct Move {
    Kind kind = InsSymbol;
    size_t pos = 0;
    uint32_t ch = 0;
};

using Range = std::pair<size_t, size_t>;  // [început, sfârșit) în puncte de cod

uint32_t pick(const std::string& s) {
    return static_cast<unsigned char>(s[secureRandomBelow(static_cast<uint32_t>(s.size()))]);
}
size_t below(size_t n) { return n == 0 ? 0 : secureRandomBelow(static_cast<uint32_t>(n)); }
bool isLetter(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isInsert(Kind k) { return k == InsSymbol || k == InsDigit || k == InsUpper || k == InsLower; }

std::string text(const Work& w) { return utf8::encode(w.cps, 0, w.cps.size()); }

bool satisfied(const Analysis& a, double target) {
    if (a.guessBits < target) return false;
    for (const auto& c : a.criteria)
        if (!c.passed) return false;
    return true;
}

// Intervalele din parolă recunoscute ca tipare previzibile (tot ce nu e "bruteforce").
std::vector<Range> patternRanges(const Analysis& a) {
    std::vector<Range> r;
    size_t off = 0;
    for (const auto& s : a.path) {
        const size_t len = utf8::decode(s.token).size();
        if (s.type != "bruteforce") r.push_back({off, off + len});
        off += len;
    }
    return r;
}

Move randomMove(const Work& w, const std::vector<Range>& patterns) {
    const size_t n = w.cps.size();
    Move m;
    m.kind = static_cast<Kind>(below(KindCount));

    // Unde: 60% în interiorul unui tipar previzibil (ca să-l spargem), altfel oriunde.
    size_t lo = 0, hi = n;
    const bool inPattern = !patterns.empty() && below(10) < 6;
    if (inPattern) {
        const Range& r = patterns[below(patterns.size())];
        lo = r.first;
        hi = r.second;
    }

    if (isInsert(m.kind)) {
        if (inPattern && hi - lo >= 2) m.pos = lo + 1 + below(hi - lo - 1);  // strict în interior
        else if (inPattern) m.pos = hi;
        else m.pos = (n >= 2) ? 1 + below(n - 1) : n;  // evităm începutul și, de regulă, sfârșitul
        switch (m.kind) {
            case InsSymbol: m.ch = pick(kSymbols); break;
            case InsDigit: m.ch = pick(kDigits); break;
            case InsUpper: m.ch = pick(kUpper); break;
            default: m.ch = pick(kLower); break;
        }
        return m;
    }

    m.pos = lo + below(hi - lo);
    if (m.kind == FlipCase && !isLetter(w.cps[m.pos])) m.kind = Replace;
    if (m.kind == Replace) m.ch = pick(kSymbols + kDigits + kUpper + kLower);
    return m;
}

Work apply(const Work& w, const Move& m) {
    Work r = w;
    switch (m.kind) {
        case InsSymbol:
        case InsDigit:
        case InsUpper:
        case InsLower:
            r.cps.insert(r.cps.begin() + static_cast<std::ptrdiff_t>(m.pos), m.ch);
            r.changed.insert(r.changed.begin() + static_cast<std::ptrdiff_t>(m.pos), 1);
            break;
        case FlipCase: {
            const uint32_t c = r.cps[m.pos];
            r.cps[m.pos] = (c >= 'a' && c <= 'z') ? c - 32 : c + 32;
            r.changed[m.pos] = 1;
            break;
        }
        case Replace:
            r.cps[m.pos] = m.ch;
            r.changed[m.pos] = 1;
            break;
        default: break;
    }
    return r;
}

// Căutarea greedy: la fiecare pas se păstrează cea mai bună dintre mutările candidate.
Work greedy(const Work& start, double target, size_t maxLen, std::map<int, int>& counts) {
    Work cur = start;
    Analysis a = analyzePassword(text(cur));
    for (int step = 0; step < kMaxSteps && !satisfied(a, target); ++step) {
        const auto patterns = patternRanges(a);
        double bestBits = -1;
        Work bestWork;
        Move bestMove;
        bool have = false;
        for (int c = 0; c < kCandidatesPerStep; ++c) {
            const Move m = randomMove(cur, patterns);
            if (isInsert(m.kind) && cur.cps.size() >= maxLen) continue;
            Work cand = apply(cur, m);
            const double bits = analyzePassword(text(cand)).guessBits;
            if (bits > bestBits) {
                bestBits = bits;
                bestWork = std::move(cand);
                bestMove = m;
                have = true;
            }
        }
        if (!have) break;
        cur = std::move(bestWork);
        ++counts[bestMove.kind];
        a = analyzePassword(text(cur));
    }
    return cur;
}

std::string count(int n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

const char* patternName(const std::string& type) {
    if (type == "dictionary") return "cuvânt/parolă uzuală";
    if (type == "sequence") return "secvență";
    if (type == "repeat") return "repetiție";
    if (type == "keyboard") return "taste vecine";
    if (type == "year") return "an";
    if (type == "fibonacci") return "șir Fibonacci";
    return "tipar";
}

}  // namespace

ImproveResult improvePassword(const std::string& pw) {
    ImproveResult res;
    const std::vector<uint32_t> cps = utf8::decode(pw);
    if (cps.empty()) return res;
    if (static_cast<int>(cps.size()) > kMaxInputChars) {
        res.message = "Parola are deja peste 64 de caractere. Urmărește recomandările de mai sus.";
        return res;
    }

    Slot guard;
    const Analysis orig = analyzePassword(pw);
    if (satisfied(orig, 80)) {
        res.message = "Parola ta este deja foarte puternică. Nu e nevoie de modificări.";
        return res;
    }

    struct Spec {
        const char* label;
        double target;
    };
    static const Spec specs[] = {{"Ajustare minimă", 60}, {"Recomandată", 80}, {"Maximă", 100}};

    std::vector<std::string> seen;
    for (const Spec& spec : specs) {
        if (satisfied(orig, spec.target)) continue;

        Work start;
        start.cps = cps;
        start.changed.assign(cps.size(), 0);
        std::map<int, int> counts;
        const size_t maxLen = std::min<size_t>(kMaxLength, cps.size() + kMaxAddedChars);
        const Work out = greedy(start, spec.target, maxLen, counts);

        const std::string pass = text(out);
        if (pass == pw || std::find(seen.begin(), seen.end(), pass) != seen.end()) continue;
        const Analysis a = analyzePassword(pass);
        if (a.guessBits < orig.guessBits + 5) continue;
        seen.push_back(pass);

        ImproveVariant v;
        v.label = spec.label;
        v.password = pass;
        v.score = a.score;
        v.scoreLabel = a.label;
        v.bits = a.guessBits;

        // grupează caracterele consecutive cu aceeași stare (modificat / nemodificat)
        size_t i = 0;
        while (i < out.cps.size()) {
            size_t j = i;
            while (j < out.cps.size() && out.changed[j] == out.changed[i]) ++j;
            v.parts.push_back({utf8::encode(out.cps, i, j), out.changed[i] != 0});
            i = j;
        }

        auto get = [&](Kind k) { return counts.count(k) ? counts[k] : 0; };
        if (get(InsSymbol)) v.changes.push_back("Ai adăugat " + count(get(InsSymbol), "simbol", "simboluri") + " în interiorul parolei.");
        if (get(InsDigit)) v.changes.push_back("Ai adăugat " + count(get(InsDigit), "cifră", "cifre") + ".");
        if (get(InsUpper)) v.changes.push_back("Ai adăugat " + count(get(InsUpper), "literă mare", "litere mari") + ".");
        if (get(InsLower)) v.changes.push_back("Ai adăugat " + count(get(InsLower), "literă mică", "litere mici") + ".");
        if (get(FlipCase)) v.changes.push_back("Ai schimbat între mare și mică " + count(get(FlipCase), "literă", "litere") + ".");
        if (get(Replace)) v.changes.push_back("Ai înlocuit " + count(get(Replace), "caracter", "caractere") + ".");

        // ce tipare previzibile din parola inițială au dispărut
        int listed = 0;
        for (const auto& s : orig.path) {
            if (s.type == "bruteforce" || listed >= 3) continue;
            bool still = false;
            for (const auto& t : a.path)
                if (t.type == s.type && t.token == s.token) still = true;
            if (!still) {
                v.changes.push_back("Ai spart tiparul «" + s.token + "» (" + patternName(s.type) + ").");
                ++listed;
            }
        }
        res.variants.push_back(std::move(v));
    }

    if (res.variants.empty())
        res.message = "Nu am găsit o ajustare simplă. Încearcă o frază-parolă din 4–5 cuvinte aleatoare, sau generează una în secțiunea de mai sus.";
    return res;
}
