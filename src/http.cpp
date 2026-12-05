#include "http.h"

#include <windows.h>
#include <winhttp.h>

#include <string>

namespace {

// Patches are small; a cap keeps a broken or hostile response from growing
// without bound in memory.
constexpr uint64_t kMaxBodyBytes = 256ull * 1024ull * 1024ull;

std::wstring Win32ErrorText(DWORD err) {
    wchar_t* buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, err, 0, (LPWSTR)&buf, 0, nullptr);
    std::wstring s = (n && buf) ? std::wstring(buf, n) : L"error " + std::to_wstring(err);
    if (buf) LocalFree(buf);
    while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n' || s.back() == L' '))
        s.pop_back();
    return s;
}

struct HandleCloser {
    HINTERNET h = nullptr;
    ~HandleCloser() { if (h) WinHttpCloseHandle(h); }
};

}  // namespace

HttpResponse HttpGet(const std::wstring& url, int timeoutMs,
                     const HttpProgressFn& onProgress) {
    HttpResponse res;

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) {
        res.error = L"invalid URL";
        return res;
    }
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    bool secure = (uc.nScheme == INTERNET_SCHEME_HTTPS);

    HandleCloser session, conn, req;
    session.h = WinHttpOpen(L"MHC/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        res.error = L"WinHttpOpen: " + Win32ErrorText(GetLastError());
        return res;
    }
    WinHttpSetTimeouts(session.h, 15000, 15000, timeoutMs, timeoutMs);

    conn.h = WinHttpConnect(session.h, host.c_str(), uc.nPort, 0);
    if (!conn.h) {
        res.error = L"WinHttpConnect: " + Win32ErrorText(GetLastError());
        return res;
    }

    req.h = WinHttpOpenRequest(conn.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                               WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (!req.h) {
        res.error = L"WinHttpOpenRequest: " + Win32ErrorText(GetLastError());
        return res;
    }

    // Follow redirects, but never let an HTTPS request be downgraded to HTTP.
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));

    const wchar_t* headers = L"User-Agent: Mozilla/5.0\r\nAccept: */*\r\n";
    if (!WinHttpSendRequest(req.h, headers, (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        res.error = L"request failed: " + Win32ErrorText(GetLastError());
        return res;
    }
    if (!WinHttpReceiveResponse(req.h, nullptr)) {
        res.error = L"no response: " + Win32ErrorText(GetLastError());
        return res;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                             WINHTTP_NO_HEADER_INDEX)) {
        res.error = L"cannot read status: " + Win32ErrorText(GetLastError());
        return res;
    }
    res.status = status;
    if (status < 200 || status >= 300) {
        res.error = L"HTTP " + std::to_wstring(status);
        return res;
    }

    uint64_t total = 0;
    {
        DWORD len = 0;
        DWORD lenSize = sizeof(len);
        if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &len, &lenSize,
                                WINHTTP_NO_HEADER_INDEX)) {
            total = len;
        }
    }
    if (total > kMaxBodyBytes) {
        res.error = L"response too large";
        return res;
    }
    if (total > 0) res.body.reserve((size_t)total);
    if (onProgress) onProgress(0, total);

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail)) {
            res.error = L"read failed: " + Win32ErrorText(GetLastError());
            return res;
        }
        if (avail == 0) break;

        size_t old = res.body.size();
        if ((uint64_t)old + (uint64_t)avail > kMaxBodyBytes) {
            res.error = L"response too large";
            res.body.clear();
            return res;
        }
        res.body.resize(old + avail);
        DWORD got = 0;
        if (!WinHttpReadData(req.h, res.body.data() + old, avail, &got)) {
            res.error = L"read failed: " + Win32ErrorText(GetLastError());
            return res;
        }
        res.body.resize(old + got);
        if (got == 0) break;
        if (onProgress) onProgress((uint64_t)res.body.size(), total);
    }

    res.ok = true;
    return res;
}
