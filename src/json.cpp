#include "json.h"

#include <cstdint>

const JsonValue* JsonValue::find(const std::string& key) const {
    if (type != Object) return nullptr;
    for (const auto& kv : obj)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

JsonValue* JsonValue::find(const std::string& key) {
    if (type != Object) return nullptr;
    for (auto& kv : obj)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

namespace {

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out += (char)cp;
    } else if (cp <= 0x7FF) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

bool IsHex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}

    bool Parse(JsonValue& out) {
        SkipWs();
        if (!ParseValue(out)) return false;
        SkipWs();
        if (pos_ != s_.size()) { err_ = "trailing data"; return false; }
        return true;
    }
    const std::string& error() const { return err_; }

private:
    const std::string& s_;
    size_t pos_ = 0;
    std::string err_;

    bool Fail(const char* msg) {
        if (err_.empty()) err_ = msg;
        return false;
    }
    void SkipWs() {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') pos_++;
            else break;
        }
    }
    bool Literal(const char* lit) {
        size_t n = std::char_traits<char>::length(lit);
        if (s_.compare(pos_, n, lit) != 0) return false;
        pos_ += n;
        return true;
    }
    bool ParseValue(JsonValue& v) {
        if (pos_ >= s_.size()) return Fail("unexpected end");
        char c = s_[pos_];
        if (c == '{') return ParseObject(v);
        if (c == '[') return ParseArray(v);
        if (c == '"') { v.type = JsonValue::String; return ParseString(v.str); }
        if (c == 't') { if (!Literal("true")) return Fail("bad literal"); v.type = JsonValue::Bool; v.b = true; return true; }
        if (c == 'f') { if (!Literal("false")) return Fail("bad literal"); v.type = JsonValue::Bool; v.b = false; return true; }
        if (c == 'n') { if (!Literal("null")) return Fail("bad literal"); v.type = JsonValue::Null; return true; }
        return ParseNumber(v);
    }
    bool ParseObject(JsonValue& v) {
        v.type = JsonValue::Object;
        pos_++;  // {
        SkipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') { pos_++; return true; }
        for (;;) {
            SkipWs();
            if (pos_ >= s_.size() || s_[pos_] != '"') return Fail("expected key");
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return Fail("expected ':'");
            pos_++;
            SkipWs();
            JsonValue child;
            if (!ParseValue(child)) return false;
            v.obj.emplace_back(std::move(key), std::move(child));
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') { pos_++; continue; }
            if (pos_ < s_.size() && s_[pos_] == '}') { pos_++; return true; }
            return Fail("expected ',' or '}'");
        }
    }
    bool ParseArray(JsonValue& v) {
        v.type = JsonValue::Array;
        pos_++;  // [
        SkipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') { pos_++; return true; }
        for (;;) {
            SkipWs();
            JsonValue child;
            if (!ParseValue(child)) return false;
            v.arr.push_back(std::move(child));
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') { pos_++; continue; }
            if (pos_ < s_.size() && s_[pos_] == ']') { pos_++; return true; }
            return Fail("expected ',' or ']'");
        }
    }
    bool ParseString(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return Fail("expected string");
        pos_++;
        out.clear();
        while (pos_ < s_.size()) {
            unsigned char c = (unsigned char)s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return Fail("bad escape");
                char e = s_[pos_++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!ReadHex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (pos_ + 1 < s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                                pos_ += 2;
                                uint32_t lo = 0;
                                if (!ReadHex4(lo)) return false;
                                if (lo >= 0xDC00 && lo <= 0xDFFF)
                                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                                else
                                    return Fail("bad surrogate");
                            }
                        }
                        AppendUtf8(out, cp);
                        break;
                    }
                    default: return Fail("bad escape");
                }
            } else if (c < 0x20) {
                return Fail("control character in string");
            } else {
                out += (char)c;
            }
        }
        return Fail("unterminated string");
    }
    bool ReadHex4(uint32_t& v) {
        if (pos_ + 4 > s_.size()) return Fail("short \\u escape");
        for (int i = 0; i < 4; i++) {
            char c = s_[pos_ + i];
            if (!IsHex(c)) return Fail("bad \\u escape");
        }
        v = ((uint32_t)HexVal(s_[pos_]) << 12) | ((uint32_t)HexVal(s_[pos_ + 1]) << 8) |
            ((uint32_t)HexVal(s_[pos_ + 2]) << 4) | (uint32_t)HexVal(s_[pos_ + 3]);
        pos_ += 4;
        return true;
    }
    bool ParseNumber(JsonValue& v) {
        size_t start = pos_;
        if (pos_ < s_.size() && (s_[pos_] == '-' || s_[pos_] == '+')) pos_++;
        bool any = false;
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                any = true;
                pos_++;
            } else break;
        }
        if (!any) return Fail("invalid value");
        v.type = JsonValue::Number;
        v.num = s_.substr(start, pos_ - start);
        return true;
    }
};

void DumpString(std::string& out, const std::string& s) {
    static const char* hex = "0123456789abcdef";
    out += '"';
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            i++;
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20 || c > 0x7E) {
                        out += "\\u00";
                        out += hex[(c >> 4) & 15];
                        out += hex[c & 15];
                    } else {
                        out += (char)c;
                    }
                    break;
            }
            continue;
        }
        // Decode one UTF-8 sequence into a code point (fallback: treat byte as-is).
        uint32_t cp = c;
        size_t len = 1;
        if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) { cp = ((uint32_t)(c & 0x1F) << 6) | ((uint8_t)s[i + 1] & 0x3F); len = 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) { cp = ((uint32_t)(c & 0x0F) << 12) | (((uint8_t)s[i + 1] & 0x3F) << 6) | ((uint8_t)s[i + 2] & 0x3F); len = 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) { cp = ((uint32_t)(c & 0x07) << 18) | (((uint8_t)s[i + 1] & 0x3F) << 12) | (((uint8_t)s[i + 2] & 0x3F) << 6) | ((uint8_t)s[i + 3] & 0x3F); len = 4; }
        i += len;
        auto emit = [&](uint32_t v) {
            out += "\\u";
            out += hex[(v >> 12) & 15];
            out += hex[(v >> 8) & 15];
            out += hex[(v >> 4) & 15];
            out += hex[v & 15];
        };
        if (cp <= 0xFFFF) {
            emit(cp);
        } else {
            cp -= 0x10000;
            emit(0xD800 + (cp >> 10));
            emit(0xDC00 + (cp & 0x3FF));
        }
    }
    out += '"';
}

void DumpValue(std::string& out, const JsonValue& v, int level, bool pretty) {
    switch (v.type) {
        case JsonValue::Null: out += "null"; break;
        case JsonValue::Bool: out += v.b ? "true" : "false"; break;
        case JsonValue::Number: out += v.num; break;
        case JsonValue::String: DumpString(out, v.str); break;
        case JsonValue::Array: {
            if (v.arr.empty()) { out += "[]"; break; }
            out += '[';
            for (size_t i = 0; i < v.arr.size(); i++) {
                if (pretty) { out += '\n'; out.append((size_t)(level + 1), '\t'); }
                DumpValue(out, v.arr[i], level + 1, pretty);
                if (i + 1 < v.arr.size()) out += ',';
            }
            if (pretty) { out += '\n'; out.append((size_t)level, '\t'); }
            out += ']';
            break;
        }
        case JsonValue::Object: {
            if (v.obj.empty()) { out += "{}"; break; }
            out += '{';
            for (size_t i = 0; i < v.obj.size(); i++) {
                if (pretty) { out += '\n'; out.append((size_t)(level + 1), '\t'); }
                DumpString(out, v.obj[i].first);
                out += pretty ? ": " : ":";
                DumpValue(out, v.obj[i].second, level + 1, pretty);
                if (i + 1 < v.obj.size()) out += ',';
            }
            if (pretty) { out += '\n'; out.append((size_t)level, '\t'); }
            out += '}';
            break;
        }
    }
}

}  // namespace

bool ParseJson(const std::string& text, JsonValue& out, std::string& err) {
    Parser p(text);
    if (p.Parse(out)) return true;
    err = p.error();
    return false;
}

std::string DumpJson(const JsonValue& v, bool pretty) {
    std::string out;
    DumpValue(out, v, 0, pretty);
    return out;
}
