#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// ── app constants ────────────────────────────────────────────────────────────
extern const wchar_t* const kApiUrlW;
extern const char* const    kApiUrlA;

struct VersionInfo {
    std::string group;
    std::string file;
};

// ── string conversion ────────────────────────────────────────────────────────
std::wstring Utf8ToWide(const std::string& s);
std::string  WideToUtf8(const std::wstring& s);

// ── environment / paths ──────────────────────────────────────────────────────
std::wstring GetEnvW(const wchar_t* name);
fs::path     ExeDir();

// ── raw file io (wide paths) ─────────────────────────────────────────────────
bool ReadFileBytes(const fs::path& path, std::vector<uint8_t>& out);
bool WriteFileBytes(const fs::path& path, const std::vector<uint8_t>& data);

// ── misc ─────────────────────────────────────────────────────────────────────
std::string ReplaceAll(std::string s, const std::string& from, const std::string& to);
std::vector<uint8_t> RandomBytes(size_t n);
std::string RandomHex(int chars);              // os.urandom(chars/2).hex().upper()
std::string Base64Encode(const std::vector<uint8_t>& in);
