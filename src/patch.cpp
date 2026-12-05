#include "patch.h"

#include "json.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace {

struct BytePattern {
    std::vector<int>     bytes;       // -1 == any byte
    std::vector<int>     lookBehind;  // checked immediately before the match
    std::vector<int>     lookAhead;   // checked immediately after the match
    std::vector<uint8_t> patch;
};

const BytePattern kPatterns[] = {
    // 1. id_check
    {{0x56, 0x57, 0x48, 0x83, 0xEC, -1, 0x48, 0x83, 0x79, 0x10, 0x40},
     {},
     {},
     {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3}},

    // 2. json_sig
    {{0x55, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, -1,
      0x48, 0x8D, 0x6C, 0x24, -1,
      0x48, 0xC7, 0x45, -1, -1, -1, -1, -1, -1, -1, -1, -1,
      0x0F, 0x84, -1, -1, -1, -1,
      0x4C, 0x89, 0xC7},
     {},
     {},
     {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3}},

    // 3. key_bypass  (?<=.\x10\x00\x00\x00)\xE8....(?=\x48\x83\x7F)
    {{0xE8, -1, -1, -1, -1},
     {-1, 0x10, 0x00, 0x00, 0x00},
     {0x48, 0x83, 0x7F},
     {0xB8, 0x00, 0x00, 0x00, 0x00}},

    // 4. verify_bypass
    {{0x55, 0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53,
      0x48, 0x81, 0xEC, -1, -1, -1, -1,
      0x48, 0x8D, 0xAC, 0x24, -1, -1, -1, -1,
      0x48, 0xC7, 0x85, -1, -1, -1, -1, -1, -1, -1, -1,
      0x48, 0x89, 0xD7, 0x48, 0x89, 0xCB},
     {},
     {},
     {0xC3}},
};

bool MatchAt(const uint8_t* data, size_t size, size_t pos, const std::vector<int>& pat) {
    if (pos > size || pat.size() > size - pos) return false;
    for (size_t i = 0; i < pat.size(); i++) {
        int want = pat[i];
        if (want >= 0 && data[pos + i] != (uint8_t)want) return false;
    }
    return true;
}

bool ApplyOne(std::vector<uint8_t>& data, const BytePattern& p) {
    if (p.bytes.empty()) return false;
    for (size_t i = 0; i + p.bytes.size() <= data.size(); i++) {
        if (!p.lookBehind.empty()) {
            if (i < p.lookBehind.size()) continue;
            if (!MatchAt(data.data(), data.size(), i - p.lookBehind.size(), p.lookBehind))
                continue;
        }
        if (!MatchAt(data.data(), data.size(), i, p.bytes)) continue;

        size_t end = i + p.bytes.size();
        if (!p.lookAhead.empty() && !MatchAt(data.data(), data.size(), end, p.lookAhead))
            continue;

        // Python: patch + match[len(patch):]  (preserve any bytes past the patch)
        std::vector<uint8_t> repl = p.patch;
        if (repl.size() < p.bytes.size()) {
            repl.insert(repl.end(), data.begin() + i + (ptrdiff_t)repl.size(),
                        data.begin() + (ptrdiff_t)end);
        }
        data.erase(data.begin() + (ptrdiff_t)i, data.begin() + (ptrdiff_t)end);
        data.insert(data.begin() + (ptrdiff_t)i, repl.begin(), repl.end());
        return true;
    }
    return false;
}

}  // namespace

int ApplyDllPatches(std::vector<uint8_t>& data) {
    int applied = 0;
    for (const auto& p : kPatterns)
        if (ApplyOne(data, p)) applied++;
    return applied;
}

int DllPatchCount() {
    return (int)(sizeof(kPatterns) / sizeof(kPatterns[0]));
}

void PatchModJson(std::vector<uint8_t>& data) {
    std::string text(data.begin(), data.end());
    JsonValue root;
    std::string err;
    if (!ParseJson(text, root, err) || root.type != JsonValue::Object) return;

    JsonValue* id = root.find("id");
    if (id) {
        id->type = JsonValue::String;
        id->str = "absolllute.megahack";
        id->b = false;
        id->num.clear();
        id->arr.clear();
        id->obj.clear();
    } else {
        JsonValue v;
        v.type = JsonValue::String;
        v.str = "absolllute.megahack";
        root.obj.emplace_back("id", std::move(v));
    }

    std::string out = DumpJson(root, true);
    data.assign(out.begin(), out.end());
}
