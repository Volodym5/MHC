#include "worker.h"

#include "http.h"
#include "json.h"
#include "license.h"
#include "patch.h"
#include "zip.h"

#include <algorithm>
#include <cctype>
#include <functional>

namespace {

// Compare dotted build names numerically ("v9.10.0" is newer than "v9.9.0")
// so the newest build is selected even when segment widths change.
std::vector<long long> VersionParts(const std::string& s) {
    std::vector<long long> parts;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && !std::isdigit((unsigned char)s[i])) ++i;
        if (i >= s.size()) break;
        long long v = 0;
        while (i < s.size() && std::isdigit((unsigned char)s[i])) {
            if (v < 100000000LL) v = v * 10 + (s[i] - '0');
            ++i;
        }
        parts.push_back(v);
    }
    return parts;
}

bool NewerVersion(const std::string& a, const std::string& b) {
    const auto pa = VersionParts(a);
    const auto pb = VersionParts(b);
    const size_t n = std::max(pa.size(), pb.size());
    for (size_t i = 0; i < n; ++i) {
        const long long va = i < pa.size() ? pa[i] : 0;
        const long long vb = i < pb.size() ? pb[i] : 0;
        if (va != vb) return va > vb;
    }
    return a > b;
}

}  // namespace

VersionsPayload FetchVersions() {
    VersionsPayload payload;

    HttpResponse res = HttpGet(kApiUrlW, 30000);
    if (!res.ok) return payload;

    std::string text((const char*)res.body.data(), res.body.size());
    JsonValue root;
    std::string err;
    if (!ParseJson(text, root, err)) return payload;

    bool parsed = false;
    const JsonValue* packages = root.find("packages");
    if (packages && packages->type == JsonValue::Array && !packages->arr.empty()) {
        const JsonValue* bundles = packages->arr[0].find("bundles");
        if (bundles && bundles->type == JsonValue::Array) {
            parsed = true;
            for (const auto& b : bundles->arr) {
                const JsonValue* geode = b.find("geode");
                if (!geode || geode->type != JsonValue::Bool || !geode->b) continue;
                const JsonValue* name = b.find("name");
                const JsonValue* group = b.find("group");
                const JsonValue* file = b.find("file");
                if (!name || name->type != JsonValue::String) continue;
                if (!group || group->type != JsonValue::String) continue;
                if (!file || file->type != JsonValue::String) continue;
                payload.versions.push_back(name->str);
                payload.map[name->str] = VersionInfo{group->str, file->str};
            }
        }
    }

    // Fallback parse, mirroring the Python behaviour.
    if (!parsed && root.type == JsonValue::Array) {
        for (const auto& item : root.arr) {
            if (item.type != JsonValue::Object) continue;
            const JsonValue* name = item.find("name");
            if (name && name->type == JsonValue::String) {
                payload.versions.push_back(name->str);
                payload.map[name->str] = VersionInfo{};
            }
        }
    }

    std::sort(payload.versions.begin(), payload.versions.end(), NewerVersion);
    return payload;
}

CrackResult CrackVersion(const std::string& versionName,
                         const std::map<std::string, VersionInfo>& versionData,
                         const fs::path& outDir,
                         const std::function<void(int, const std::wstring&)>& progress,
                         const HttpProgressFn& onDownload) {
    CrackResult result;
    auto it = versionData.find(versionName);
    if (it == versionData.end()) {
        result.detail = L"Invalid version";
        return result;
    }
    const VersionInfo& v = it->second;

    std::string baseUrl = ReplaceAll(kApiUrlA, "install.json", "");
    std::string url = baseUrl + "files/" + v.group + "/" + v.file;

    progress(2, L"DOWNLOADING");
    HttpResponse res = HttpGet(Utf8ToWide(url), 60000,
        [&](uint64_t received, uint64_t total) {
            if (onDownload) onDownload(received, total);
            if (total > 0) {
                int pct = 2 + (int)((double)received / (double)total * 52.0);
                progress(std::min(pct, 54), L"DOWNLOADING");
            }
        });
    if (!res.ok) {
        result.detail = L"Download failed: " + res.error;
        return result;
    }

    progress(56, L"UNPACKING");
    std::vector<ZipEntry> entries;
    std::string err;
    if (!ReadZip(res.body, entries, err)) {
        result.detail = L"Invalid archive: " + Utf8ToWide(err);
        return result;
    }
    if (entries.empty()) {
        result.detail = L"Archive is empty";
        return result;
    }

    int patchesApplied = 0;
    for (size_t i = 0; i < entries.size(); i++) {
        int pct = 58 + (int)(((double)i / (double)entries.size()) * 28.0);
        progress(pct, L"PATCHING");
        ZipEntry& e = entries[i];
        if (e.name == "absolllute.megahack.dll") {
            patchesApplied = ApplyDllPatches(e.data);
        } else if (e.name == "mod.json") {
            PatchModJson(e.data);
        }
    }
    result.patchesApplied = patchesApplied;
    result.patchesExpected = DllPatchCount();

    fs::path outPath = outDir / L"absolllute.hackmega.geode";
    fs::path tmpPath = outPath;
    tmpPath += L".tmp";
    progress(88, L"PACKING");
    std::vector<uint8_t> zipOut = WriteZipStored(entries);
    if (!WriteFileBytes(tmpPath, zipOut)) {
        result.detail = L"Could not write " + outPath.wstring();
        return result;
    }

    progress(92, L"VERIFYING");
    std::vector<uint8_t> checkBytes;
    std::vector<ZipEntry> checkEntries;
    std::string checkErr;
    bool ok = ReadFileBytes(tmpPath, checkBytes) &&
              ReadZip(checkBytes, checkEntries, checkErr);
    if (ok) {
        ok = false;
        for (const auto& e : checkEntries) {
            if (e.name == "absolllute.megahack.dll") {
                ok = true;
                break;
            }
        }
    }
    if (!ok) {
        DeleteFileW(tmpPath.c_str());
        result.detail = L"Verification failed";
        return result;
    }

    if (!MoveFileExW(tmpPath.c_str(), outPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpPath.c_str());
        result.detail = L"Could not finalize " + outPath.wstring();
        return result;
    }

    progress(97, L"LICENSE");
    std::wstring licenseErr;
    WriteLicenseFile(licenseErr);  // Python only warns on this; never fatal

    progress(100, L"COMPLETE");
    result.ok = true;
    result.outputPath = outPath.wstring();
    result.detail = L"Patched successfully";
    return result;
}
