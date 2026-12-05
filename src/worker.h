#pragma once
#include "common.h"
#include "http.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

struct VersionsPayload {
    std::vector<std::string>           versions;
    std::map<std::string, VersionInfo> map;
};

// Blocking. Call from a worker thread.
VersionsPayload FetchVersions();

struct CrackResult {
    bool         ok = false;
    std::wstring detail;       // human readable result / error
    std::wstring outputPath;   // final .geode path on success
    int          patchesApplied = 0;
    int          patchesExpected = 0;
};

// Blocking download + patch + verify + license. Call from a worker thread.
// progress(percent, stage) is called on the worker thread.
CrackResult CrackVersion(const std::string& versionName,
                         const std::map<std::string, VersionInfo>& versionData,
                         const fs::path& outDir,
                         const std::function<void(int, const std::wstring&)>& progress,
                         const HttpProgressFn& onDownload = {});
