#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct HttpResponse {
    bool                  ok = false;
    unsigned long         status = 0;
    std::vector<uint8_t>  body;
    std::wstring          error;
};

// received/total in bytes. total is 0 when the server did not send a length.
using HttpProgressFn = std::function<void(uint64_t received, uint64_t total)>;

// Simple blocking GET using WinHTTP (built into Windows, no runtime deps).
HttpResponse HttpGet(const std::wstring& url, int timeoutMs,
                     const HttpProgressFn& onProgress = {});
