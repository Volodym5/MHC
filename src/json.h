#pragma once
#include <string>
#include <utility>
#include <vector>

struct JsonValue {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;

    bool        b   = false;
    std::string num;   // raw number token, preserved verbatim
    std::string str;   // UTF-8 string contents
    std::vector<JsonValue> arr;
    std::vector<std::pair<std::string, JsonValue>> obj;

    const JsonValue* find(const std::string& key) const;
    JsonValue*       find(const std::string& key);
};

// Parses a complete UTF-8 JSON document. On failure returns false and sets err.
bool ParseJson(const std::string& text, JsonValue& out, std::string& err);

// Serializes. pretty == true mimics Python json.dumps(value, indent="\t"):
// tab indentation, ": " after keys, one item per line, ASCII-escaped strings.
std::string DumpJson(const JsonValue& v, bool pretty);
