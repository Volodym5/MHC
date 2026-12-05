#include "common.h"

#include <bcrypt.h>
#include <cstdio>
#include <cstdlib>

const wchar_t* const kApiUrlW = L"https://absolllute.com/api/mega_hack/v9/install.json";
const char* const    kApiUrlA = "https://absolllute.com/api/mega_hack/v9/install.json";

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring GetEnvW(const wchar_t* name) {
    DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n == 0) return std::wstring();
    std::wstring v((size_t)n, L'\0');
    DWORD got = GetEnvironmentVariableW(name, v.data(), n);
    v.resize(got);
    return v;
}

fs::path ExeDir() {
    std::wstring buf(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
    buf.resize(n);
    return fs::path(buf).parent_path();
}

bool ReadFileBytes(const fs::path& path, std::vector<uint8_t>& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > 0x7FFFFFFF) {
        CloseHandle(h);
        return false;
    }
    out.resize((size_t)size.QuadPart);
    size_t done = 0;
    bool ok = true;
    while (done < out.size()) {
        DWORD chunk = 0;
        DWORD want = (DWORD)std::min<size_t>(out.size() - done, 1u << 20);
        if (!ReadFile(h, out.data() + done, want, &chunk, nullptr) || chunk == 0) {
            ok = false;
            break;
        }
        done += chunk;
    }
    CloseHandle(h);
    if (!ok) out.clear();
    return ok;
}

bool WriteFileBytes(const fs::path& path, const std::vector<uint8_t>& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t done = 0;
    bool ok = true;
    while (done < data.size()) {
        DWORD written = 0;
        DWORD want = (DWORD)std::min<size_t>(data.size() - done, 1u << 20);
        if (!WriteFile(h, data.data() + done, want, &written, nullptr) || written == 0) {
            ok = false;
            break;
        }
        done += written;
    }
    CloseHandle(h);
    return ok;
}

std::string ReplaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::vector<uint8_t> RandomBytes(size_t n) {
    std::vector<uint8_t> v(n);
    if (n == 0) return v;
    NTSTATUS st = BCryptGenRandom(nullptr, v.data(), (ULONG)n,
                                  BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (st != 0) {
        for (auto& b : v) b = (uint8_t)(rand() & 0xFF);
    }
    return v;
}

std::string RandomHex(int chars) {
    if (chars <= 0) return std::string();
    std::vector<uint8_t> bytes = RandomBytes((size_t)(chars / 2));
    static const char* hex = "0123456789ABCDEF";
    std::string s;
    s.reserve(bytes.size() * 2);
    for (uint8_t x : bytes) {
        s += hex[x >> 4];
        s += hex[x & 0x0F];
    }
    return s;
}

std::string Base64Encode(const std::vector<uint8_t>& in) {
    static const char tbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < in.size()) {
        uint32_t n = ((uint32_t)in[i] << 16) | ((uint32_t)in[i + 1] << 8) | in[i + 2];
        out += tbl[(n >> 18) & 63];
        out += tbl[(n >> 12) & 63];
        out += tbl[(n >> 6) & 63];
        out += tbl[n & 63];
        i += 3;
    }
    if (i < in.size()) {
        uint32_t n = (uint32_t)in[i] << 16;
        if (i + 1 < in.size()) n |= (uint32_t)in[i + 1] << 8;
        out += tbl[(n >> 18) & 63];
        out += tbl[(n >> 12) & 63];
        out += (i + 1 < in.size()) ? tbl[(n >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}
