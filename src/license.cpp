#include "license.h"

#include "common.h"

#include <ctime>

bool WriteLicenseFile(std::wstring& err) {
    std::wstring localAppData = GetEnvW(L"LOCALAPPDATA");
    if (localAppData.empty()) {
        err = L"LOCALAPPDATA is not set";
        return false;
    }

    fs::path dir = fs::path(localAppData) / L"absolllute.megahack";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        err = L"cannot create " + dir.wstring();
        return false;
    }

    std::string token = RandomHex(32);

    // Compact JSON, key order matches Python's dict insertion order.
    std::string payload =
        "{\"id\":\"" + RandomHex(64) +
        "\",\"token\":\"" + token +
        "\",\"secret\":\"" + RandomHex(32) +
        "\",\"timestamp\":\"" + std::to_string((long long)time(nullptr)) +
        "\",\"guid2\":\"0E841FA5BFE5CE8FC91EB11ADD1DCEF694045BEEAFCF521BF4341D3997C1C219\"}";

    std::vector<uint8_t> payloadBytes(payload.begin(), payload.end());
    std::vector<uint8_t> sig = RandomBytes(256);

    std::string license =
        "{\"data\":\"" + Base64Encode(payloadBytes) +
        "\",\"sig\":\"" + Base64Encode(sig) +
        "\",\"token\":\"" + token + "\"}";

    std::vector<uint8_t> bytes(license.begin(), license.end());
    if (!WriteFileBytes(dir / L"license", bytes)) {
        err = L"cannot write " + (dir / L"license").wstring();
        return false;
    }
    return true;
}
