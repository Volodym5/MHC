#include "gdfinder.h"

#include "common.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace {

std::wstring NormalizeName(const std::wstring& name) {
    std::wstring out;
    out.reserve(name.size());
    for (wchar_t c : name) {
        if (c == L' ' || c == L'-' || c == L'_') continue;
        out.push_back((wchar_t)towlower(c));
    }
    return out;
}

bool IsGdName(const std::wstring& name) {
    std::wstring n = NormalizeName(name);
    return n == L"geometrydash" || n == L"gd";
}

bool IsScanDir(const std::wstring& name) {
    std::wstring n;
    n.reserve(name.size());
    for (wchar_t c : name) n.push_back((wchar_t)towlower(c));
    return n == L"program files" || n == L"program files (x86)" || n == L"games" ||
           n == L"steamlibrary" || n == L"steam" || n == L"steamgames" ||
           n == L"steamapps";
}

// Mirrors the Python _check(): prefer geode/mods, otherwise the folder itself.
fs::path CheckGd(const fs::path& p) {
    std::error_code ec;
    if (!fs::is_directory(p, ec) || ec) return {};
    fs::path mods = p / L"geode" / L"mods";
    if (fs::is_directory(mods, ec) && !ec) return mods;
    return p;
}

void AddSteamRootsFromVdf(const fs::path& base, std::vector<fs::path>& roots) {
    fs::path vdf = base / L"steamapps" / L"libraryfolders.vdf";
    std::error_code ec;
    if (!fs::is_regular_file(vdf, ec) || ec) return;

    std::vector<uint8_t> raw;
    if (ReadFileBytes(vdf, raw)) {
        std::string text((const char*)raw.data(), raw.size());
        const std::string key = "\"path\"";
        size_t i = 0;
        while ((i = text.find(key, i)) != std::string::npos) {
            size_t j = i + key.size();
            while (j < text.size() && (unsigned char)text[j] <= 0x20) j++;
            if (j < text.size() && text[j] == '"') {
                size_t k = text.find('"', j + 1);
                if (k != std::string::npos) {
                    std::string val = text.substr(j + 1, k - j - 1);
                    std::string un;
                    un.reserve(val.size());
                    for (size_t x = 0; x < val.size(); x++) {
                        if (val[x] == '\\' && x + 1 < val.size() && val[x + 1] == '\\') {
                            un += '\\';
                            x++;
                        } else {
                            un += val[x];
                        }
                    }
                    roots.push_back(fs::path(Utf8ToWide(un)));
                    i = k + 1;
                    continue;
                }
            }
            i = j;
        }
    }
    roots.push_back(base);
}

bool WalkForGd(const fs::path& root, int depth, fs::path& result) {
    if (depth == 0) return false;
    std::error_code ec;
    fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    if (ec) return false;
    fs::directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            break;
        }
        std::error_code ec2;
        if (!it->is_directory(ec2) || ec2) continue;

        fs::path child = it->path();
        std::wstring name = child.filename().wstring();
        if (IsGdName(name)) {
            fs::path r = CheckGd(child);
            if (!r.empty()) {
                result = r;
                return true;
            }
        }
        if (depth > 1 && IsScanDir(name)) {
            if (WalkForGd(child, depth - 1, result)) return true;
        }
    }
    return false;
}

}  // namespace

fs::path FindGdFolder() {
    // ── 1. Steam libraries ───────────────────────────────────────────────────
    std::vector<fs::path> bases;
    auto addEnv = [&](const std::wstring& env) {
        if (!env.empty()) bases.push_back(fs::path(env) / L"Steam");
    };
    std::wstring localAppData = GetEnvW(L"LOCALAPPDATA");
    std::wstring appData = GetEnvW(L"APPDATA");
    std::wstring programFiles = GetEnvW(L"ProgramFiles(x86)");
    if (programFiles.empty()) programFiles = GetEnvW(L"ProgramFiles");
    addEnv(localAppData);
    addEnv(appData);
    addEnv(programFiles);
    bases.push_back(fs::path(L"C:\\Program Files (x86)\\Steam"));
    bases.push_back(fs::path(L"C:\\Program Files\\Steam"));

    std::vector<fs::path> roots;
    for (const auto& base : bases) AddSteamRootsFromVdf(base, roots);

    for (const auto& root : roots) {
        fs::path common = root / L"steamapps" / L"common";
        std::error_code ec;
        if (!fs::is_directory(common, ec) || ec) continue;
        fs::directory_iterator it(common, fs::directory_options::skip_permission_denied, ec);
        if (ec) continue;
        fs::directory_iterator end;
        for (; it != end; it.increment(ec)) {
            if (ec) break;
            std::error_code ec2;
            if (!it->is_directory(ec2) || ec2) continue;
            if (!IsGdName(it->path().filename().wstring())) continue;
            fs::path r = CheckGd(it->path());
            if (!r.empty()) return r;
        }
    }

    // ── 2. Bounded drive scan ────────────────────────────────────────────────
    DWORD drives = GetLogicalDrives();
    for (int letter = 0; letter < 26; letter++) {
        if (!(drives & (1u << letter))) continue;
        std::wstring root;
        root += (wchar_t)(L'A' + letter);
        root += L":\\";
        std::error_code ec;
        if (!fs::is_directory(root, ec) || ec) continue;

        fs::path result;
        if (WalkForGd(fs::path(root), 4, result)) return result;
    }

    // ── 3. Fallback: folder containing this executable ───────────────────────
    return ExeDir();
}
