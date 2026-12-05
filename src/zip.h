#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct ZipEntry {
    std::string name;
    uint16_t flags       = 0;
    uint16_t method      = 0;
    uint16_t modTime     = 0;
    uint16_t modDate     = 0;
    uint32_t crc         = 0;
    uint32_t compSize    = 0;
    uint32_t uncompSize  = 0;
    uint32_t localOffset = 0;
    std::vector<uint8_t> data;  // always uncompressed after ReadZip
};

// Reads a zip archive from memory. Supports stored and deflate entries.
bool ReadZip(const std::vector<uint8_t>& zip, std::vector<ZipEntry>& out, std::string& err);

// Writes a zip archive using the "stored" method (no compressor needed).
std::vector<uint8_t> WriteZipStored(const std::vector<ZipEntry>& entries);

uint32_t Crc32(const uint8_t* data, size_t len);
