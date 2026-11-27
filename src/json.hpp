#pragma once
// Mini-bibliotecă JSON: scriere de șiruri/numere și parsare de obiecte "plate"
// (valori de tip string / număr / bool / null), suficientă pentru API-ul nostru.
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>

#include "utf8.hpp"

namespace json {

inline std::string escape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 2);
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", c);
                    o += b;
                } else {
                    o += static_cast<char>(c);
                }
        }
    }
    return o;
}

inline std::string str(const std::string& s) { return "\"" + escape(s) + "\""; }

inline std::string num(double v, int decimals = 2) {
    if (!(v == v) || v > 1e300 || v < -1e300) v = 0;  // NaN / inf -> 0
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", decimals, v);
    return b;
}

inline std::string boolean(bool v) { return v ? "true" : "false"; }

struct Value {
    enum Type { Null, Bool, Number, String } type = Null;
    bool b = false;
    double n = 0;
    std::string s;
};
using Object = std::map<std::string, Value>;

inline bool parseFlat(const std::string& s, Object& out) {
    size_t i = 0;
    auto ws = [&] {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    };
    auto hex4 = [&](uint32_t& v) -> bool {
        if (i + 4 > s.size()) return false;
        v = 0;
        for (int k = 0; k < 4; ++k) {
            const char h = s[i++];
            v <<= 4;
            if (h >= '0' && h <= '9') v |= static_cast<uint32_t>(h - '0');
            else if (h >= 'a' && h <= 'f') v |= static_cast<uint32_t>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') v |= static_cast<uint32_t>(h - 'A' + 10);
            else return false;
        }
        return true;
    };
    auto parseString = [&](std::string& r) -> bool {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        r.clear();
        while (i < s.size()) {
            const unsigned char c = static_cast<unsigned char>(s[i++]);
            if (c == '"') return true;
            if (c == '\\') {
                if (i >= s.size()) return false;
                const char e = s[i++];
                switch (e) {
                    case '"': r += '"'; break;
                    case '\\': r += '\\'; break;
                    case '/': r += '/'; break;
                    case 'b': r += '\b'; break;
                    case 'f': r += '\f'; break;
                    case 'n': r += '\n'; break;
                    case 'r': r += '\r'; break;
                    case 't': r += '\t'; break;
                    case 'u': {
                        uint32_t cp;
                        if (!hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {  // pereche surogat
                            if (i + 2 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                                i += 2;
                                uint32_t lo;
                                if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            } else {
                                return false;
                            }
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            return false;
                        }
                        utf8::append(r, cp);
                        break;
                    }
                    default: return false;
                }
            } else if (c < 0x20) {
                return false;
            } else {
                r += static_cast<char>(c);
            }
        }
        return false;
    };

    out.clear();
    ws();
    if (i >= s.size() || s[i] != '{') return false;
    ++i;
    ws();
    if (i < s.size() && s[i] == '}') {
        ++i;
        ws();
        return i == s.size();
    }
    while (true) {
        ws();
        std::string key;
        if (!parseString(key)) return false;
        ws();
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        ws();
        if (i >= s.size()) return false;
        Value v;
        if (s[i] == '"') {
            v.type = Value::String;
            if (!parseString(v.s)) return false;
        } else if (s.compare(i, 4, "true") == 0) {
            v.type = Value::Bool;
            v.b = true;
            i += 4;
        } else if (s.compare(i, 5, "false") == 0) {
            v.type = Value::Bool;
            v.b = false;
            i += 5;
        } else if (s.compare(i, 4, "null") == 0) {
            v.type = Value::Null;
            i += 4;
        } else {
            const size_t st = i;
            while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '-' ||
                                    s[i] == '+' || s[i] == '.' || s[i] == 'e' || s[i] == 'E'))
                ++i;
            if (st == i) return false;
            v.type = Value::Number;
            try {
                v.n = std::stod(s.substr(st, i - st));
            } catch (...) {
                return false;
            }
        }
        out[key] = v;
        ws();
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '}') {
            ++i;
            break;
        }
        return false;
    }
    ws();
    return i == s.size();
}

inline bool hasString(const Object& o, const std::string& k) {
    auto it = o.find(k);
    return it != o.end() && it->second.type == Value::String;
}
inline std::string getString(const Object& o, const std::string& k, const std::string& def = "") {
    auto it = o.find(k);
    return (it != o.end() && it->second.type == Value::String) ? it->second.s : def;
}
inline int getInt(const Object& o, const std::string& k, int def) {
    auto it = o.find(k);
    if (it == o.end() || it->second.type != Value::Number) return def;
    if (it->second.n > 1e9 || it->second.n < -1e9) return def;
    return static_cast<int>(it->second.n);
}
inline bool getBool(const Object& o, const std::string& k, bool def) {
    auto it = o.find(k);
    return (it != o.end() && it->second.type == Value::Bool) ? it->second.b : def;
}

}  // namespace json
