#include "zip.h"

#include <algorithm>
#include <array>

// ═════════════════════════════════════════════════════════════════════════════
//  raw DEFLATE decoder (puff-style, no external dependency)
// ═════════════════════════════════════════════════════════════════════════════
namespace {

struct Huffman {
    short count[16];
    short symbol[288];
};

int GetBits(int need, uint32_t& bitbuf, int& bitcnt, const uint8_t* in, size_t inlen, size_t& pos) {
    uint32_t val = bitbuf;
    while (bitcnt < need) {
        if (pos >= inlen) return -1;
        val |= (uint32_t)in[pos++] << bitcnt;
        bitcnt += 8;
    }
    bitbuf = val >> need;
    bitcnt -= need;
    return (int)(val & ((1u << need) - 1));
}

int Construct(Huffman& h, const short* length, int n) {
    for (int len = 0; len <= 15; len++) h.count[len] = 0;
    for (int i = 0; i < n; i++) h.count[length[i]]++;
    if (h.count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len <= 15; len++) {
        left <<= 1;
        left -= h.count[len];
        if (left < 0) return left;
    }
    short offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h.count[len]);
    for (int i = 0; i < n; i++)
        if (length[i] != 0) h.symbol[offs[length[i]]++] = (short)i;
    return left;
}

int Decode(const Huffman& h, uint32_t& bitbuf, int& bitcnt, const uint8_t* in, size_t inlen, size_t& pos) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        int b = GetBits(1, bitbuf, bitcnt, in, inlen, pos);
        if (b < 0) return -1;
        code |= b;
        int count = h.count[len];
        if (code - count < first) return h.symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -10;
}

const short kLens[29]  = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
                          31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const short kLext[29]  = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                          2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const short kDists[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                          193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                          6145, 8193, 12289, 16385, 24577};
const short kDext[30]  = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                          6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool InflateBlockBody(const Huffman& lit, const Huffman& dist,
                      uint32_t& bitbuf, int& bitcnt,
                      const uint8_t* in, size_t inlen, size_t& pos,
                      std::vector<uint8_t>& out) {
    for (;;) {
        int sym = Decode(lit, bitbuf, bitcnt, in, inlen, pos);
        if (sym < 0) return false;
        if (sym < 256) {
            out.push_back((uint8_t)sym);
        } else if (sym == 256) {
            return true;
        } else {
            sym -= 257;
            if (sym >= 29) return false;
            int extra = GetBits(kLext[sym], bitbuf, bitcnt, in, inlen, pos);
            if (extra < 0) return false;
            int length = kLens[sym] + extra;

            int dsym = Decode(dist, bitbuf, bitcnt, in, inlen, pos);
            if (dsym < 0 || dsym >= 30) return false;
            int dextra = GetBits(kDext[dsym], bitbuf, bitcnt, in, inlen, pos);
            if (dextra < 0) return false;
            size_t d = (size_t)kDists[dsym] + (size_t)dextra;
            if (d > out.size()) return false;
            size_t start = out.size() - d;
            out.reserve(out.size() + (size_t)length);
            for (int k = 0; k < length; k++) out.push_back(out[start + (size_t)k]);
        }
    }
}

bool InflateRaw(const uint8_t* in, size_t inlen, std::vector<uint8_t>& out) {
    out.clear();
    uint32_t bitbuf = 0;
    int bitcnt = 0;
    size_t pos = 0;
    int last = 0;

    do {
        last = GetBits(1, bitbuf, bitcnt, in, inlen, pos);
        int type = GetBits(2, bitbuf, bitcnt, in, inlen, pos);
        if (last < 0 || type < 0) return false;

        if (type == 0) {
            bitbuf = 0;
            bitcnt = 0;
            if (pos + 4 > inlen) return false;
            unsigned len  = (unsigned)in[pos] | ((unsigned)in[pos + 1] << 8);
            unsigned nlen = (unsigned)in[pos + 2] | ((unsigned)in[pos + 3] << 8);
            pos += 4;
            if ((len ^ 0xFFFFu) != nlen) return false;
            if (pos + len > inlen) return false;
            out.insert(out.end(), in + pos, in + pos + len);
            pos += len;
        } else if (type == 1 || type == 2) {
            Huffman lit{}, dist{};
            if (type == 1) {
                short lengths[288];
                int i = 0;
                for (; i < 144; i++) lengths[i] = 8;
                for (; i < 256; i++) lengths[i] = 9;
                for (; i < 280; i++) lengths[i] = 7;
                for (; i < 288; i++) lengths[i] = 8;
                if (Construct(lit, lengths, 288) != 0) return false;
                short dl[30];
                for (int j = 0; j < 30; j++) dl[j] = 5;
                Construct(dist, dl, 30);  // fixed dist tree is incomplete by design
            } else {
                int nlen  = GetBits(5, bitbuf, bitcnt, in, inlen, pos);
                int ndist = GetBits(5, bitbuf, bitcnt, in, inlen, pos);
                int ncode = GetBits(4, bitbuf, bitcnt, in, inlen, pos);
                if (nlen < 0 || ndist < 0 || ncode < 0) return false;
                nlen += 257;
                ndist += 1;
                ncode += 4;
                if (nlen > 286 || ndist > 30) return false;

                short lengths[320] = {0};
                static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                                11, 4, 12, 3, 13, 2, 14, 1, 15};
                for (int j = 0; j < ncode; j++) {
                    int v = GetBits(3, bitbuf, bitcnt, in, inlen, pos);
                    if (v < 0) return false;
                    lengths[order[j]] = (short)v;
                }
                Huffman lencode{};
                if (Construct(lencode, lengths, 19) != 0) return false;

                int index = 0;
                while (index < nlen + ndist) {
                    int sym = Decode(lencode, bitbuf, bitcnt, in, inlen, pos);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        lengths[index++] = (short)sym;
                    } else {
                        int len = 0, rep = 0;
                        if (sym == 16) {
                            if (index == 0) return false;
                            len = lengths[index - 1];
                            int ex = GetBits(2, bitbuf, bitcnt, in, inlen, pos);
                            if (ex < 0) return false;
                            rep = 3 + ex;
                        } else if (sym == 17) {
                            int ex = GetBits(3, bitbuf, bitcnt, in, inlen, pos);
                            if (ex < 0) return false;
                            rep = 3 + ex;
                        } else if (sym == 18) {
                            int ex = GetBits(7, bitbuf, bitcnt, in, inlen, pos);
                            if (ex < 0) return false;
                            rep = 11 + ex;
                        } else {
                            return false;
                        }
                        if (index + rep > nlen + ndist) return false;
                        while (rep--) lengths[index++] = (short)len;
                    }
                }
                if (lengths[256] == 0) return false;
                int e1 = Construct(lit, lengths, nlen);
                if (e1 < 0 || (e1 > 0 && nlen != lit.count[0] + lit.count[1])) return false;
                int e2 = Construct(dist, lengths + nlen, ndist);
                if (e2 < 0 || (e2 > 0 && ndist != dist.count[0] + dist.count[1])) return false;
            }
            if (!InflateBlockBody(lit, dist, bitbuf, bitcnt, in, inlen, pos, out)) return false;
        } else {
            return false;
        }
    } while (!last);
    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
//  zip helpers
// ═════════════════════════════════════════════════════════════════════════════
uint16_t Rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t Rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
void Put16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back((uint8_t)(v & 0xFF));
    b.push_back((uint8_t)(v >> 8));
}
void Put32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back((uint8_t)(v & 0xFF));
    b.push_back((uint8_t)((v >> 8) & 0xFF));
    b.push_back((uint8_t)((v >> 16) & 0xFF));
    b.push_back((uint8_t)((v >> 24) & 0xFF));
}

const std::array<uint32_t, 256>& CrcTable() {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> a{};
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            a[i] = c;
        }
        return a;
    }();
    return table;
}

}  // namespace

uint32_t Crc32(const uint8_t* data, size_t len) {
    const auto& table = CrcTable();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

bool ReadZip(const std::vector<uint8_t>& zip, std::vector<ZipEntry>& out, std::string& err) {
    out.clear();
    if (zip.size() < 22) { err = "archive too small"; return false; }

    // A patch archive is a few megabytes. Refuse pathological entries rather
    // than letting a corrupt or hostile central directory exhaust memory.
    constexpr uint32_t kMaxEntry = 256u * 1024u * 1024u;

    size_t lowest = zip.size() - 22;
    size_t stop = zip.size() >= 65557 ? zip.size() - 65557 : 0;
    size_t eocd = SIZE_MAX;
    for (size_t i = lowest;; i--) {
        if (Rd32(zip.data() + i) == 0x06054b50) { eocd = i; break; }
        if (i == stop) break;
    }
    if (eocd == SIZE_MAX) { err = "no end-of-central-directory"; return false; }

    uint16_t count = Rd16(zip.data() + eocd + 10);
    uint32_t cdSize = Rd32(zip.data() + eocd + 12);
    uint32_t cdOff  = Rd32(zip.data() + eocd + 16);
    if (count == 0xFFFF || cdOff == 0xFFFFFFFFu || cdSize == 0xFFFFFFFFu) {
        err = "zip64 archives are not supported";
        return false;
    }
    if ((size_t)cdOff + (size_t)cdSize > zip.size()) { err = "bad central directory"; return false; }

    size_t p = cdOff;
    for (uint16_t n = 0; n < count; n++) {
        if (p + 46 > zip.size() || Rd32(zip.data() + p) != 0x02014b50) {
            err = "bad central directory entry";
            return false;
        }
        ZipEntry e;
        e.flags       = Rd16(zip.data() + p + 8);
        e.method      = Rd16(zip.data() + p + 10);
        e.modTime     = Rd16(zip.data() + p + 12);
        e.modDate     = Rd16(zip.data() + p + 14);
        e.crc         = Rd32(zip.data() + p + 16);
        e.compSize    = Rd32(zip.data() + p + 20);
        e.uncompSize  = Rd32(zip.data() + p + 24);
        uint16_t nameLen    = Rd16(zip.data() + p + 28);
        uint16_t extraLen   = Rd16(zip.data() + p + 30);
        uint16_t commentLen = Rd16(zip.data() + p + 32);
        e.localOffset = Rd32(zip.data() + p + 42);

        if (p + 46 + nameLen > zip.size()) { err = "bad entry name"; return false; }
        e.name.assign((const char*)zip.data() + p + 46, nameLen);
        p += 46u + nameLen + extraLen + commentLen;

        if (e.compSize == 0xFFFFFFFFu || e.uncompSize == 0xFFFFFFFFu) {
            err = "zip64 entries are not supported";
            return false;
        }
        if (e.compSize > kMaxEntry || e.uncompSize > kMaxEntry) {
            err = "entry too large: " + e.name;
            return false;
        }
        size_t lh = e.localOffset;
        if (lh + 30 > zip.size() || Rd32(zip.data() + lh) != 0x04034b50) {
            err = "bad local header";
            return false;
        }
        uint16_t lName  = Rd16(zip.data() + lh + 26);
        uint16_t lExtra = Rd16(zip.data() + lh + 28);
        size_t dataOff = lh + 30u + lName + lExtra;
        if (dataOff + e.compSize > zip.size()) { err = "truncated entry data"; return false; }

        const uint8_t* src = zip.data() + dataOff;
        if (e.method == 0) {
            e.data.assign(src, src + e.compSize);
        } else if (e.method == 8) {
            if (!InflateRaw(src, e.compSize, e.data)) {
                err = "failed to decompress " + e.name;
                return false;
            }
        } else {
            err = "unsupported compression method in " + e.name;
            return false;
        }
        if (e.data.size() != e.uncompSize) {
            err = "size mismatch in " + e.name;
            return false;
        }
        // Size alone can hide a corrupt stream. Verify the checksum the
        // archive declares before the patcher touches the contents.
        if (Crc32(e.data.data(), e.data.size()) != e.crc) {
            err = "checksum mismatch in " + e.name;
            return false;
        }
        out.push_back(std::move(e));
    }
    return true;
}

std::vector<uint8_t> WriteZipStored(const std::vector<ZipEntry>& entries) {
    struct Off {
        uint32_t off;
        uint32_t crc;
        uint32_t size;
    };
    std::vector<Off> offs;
    offs.reserve(entries.size());

    std::vector<uint8_t> out;
    for (const auto& e : entries) {
        uint32_t crc = Crc32(e.data.data(), e.data.size());
        uint32_t size = (uint32_t)e.data.size();
        offs.push_back({(uint32_t)out.size(), crc, size});

        Put32(out, 0x04034b50);
        Put16(out, 20);                                    // version needed
        Put16(out, (uint16_t)(e.flags & ~0x0008));         // flags (no data descriptor)
        Put16(out, 0);                                     // method: stored
        Put16(out, e.modTime);
        Put16(out, e.modDate);
        Put32(out, crc);
        Put32(out, size);
        Put32(out, size);
        Put16(out, (uint16_t)e.name.size());
        Put16(out, 0);
        out.insert(out.end(), e.name.begin(), e.name.end());
        out.insert(out.end(), e.data.begin(), e.data.end());
    }

    uint32_t cdStart = (uint32_t)out.size();
    for (size_t i = 0; i < entries.size(); i++) {
        const auto& e = entries[i];
        Put32(out, 0x02014b50);
        Put16(out, 20);                                    // version made by
        Put16(out, 20);                                    // version needed
        Put16(out, (uint16_t)(e.flags & ~0x0008));
        Put16(out, 0);
        Put16(out, e.modTime);
        Put16(out, e.modDate);
        Put32(out, offs[i].crc);
        Put32(out, offs[i].size);
        Put32(out, offs[i].size);
        Put16(out, (uint16_t)e.name.size());
        Put16(out, 0);                                     // extra len
        Put16(out, 0);                                     // comment len
        Put16(out, 0);                                     // disk start
        Put16(out, 0);                                     // internal attrs
        Put32(out, 0);                                     // external attrs
        Put32(out, offs[i].off);
        out.insert(out.end(), e.name.begin(), e.name.end());
    }
    uint32_t cdSize = (uint32_t)out.size() - cdStart;

    Put32(out, 0x06054b50);
    Put16(out, 0);
    Put16(out, 0);
    Put16(out, (uint16_t)entries.size());
    Put16(out, (uint16_t)entries.size());
    Put32(out, cdSize);
    Put32(out, cdStart);
    Put16(out, 0);
    return out;
}
