// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "png_write.h"

#include <algorithm>
#include <cstring>

namespace {

std::uint32_t crc_table[256];
bool crc_ready = false;

void make_crc() {
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
    crc_ready = true;
}

std::uint32_t crc32(const unsigned char* data, std::size_t n) {
    if (!crc_ready) make_crc();
    std::uint32_t c = 0xffffffffu;
    for (std::size_t i = 0; i < n; ++i) c = crc_table[(c ^ data[i]) & 0xffu] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

void put32(std::vector<unsigned char>& out, std::uint32_t value) {
    out.push_back(static_cast<unsigned char>(value >> 24));
    out.push_back(static_cast<unsigned char>(value >> 16));
    out.push_back(static_cast<unsigned char>(value >> 8));
    out.push_back(static_cast<unsigned char>(value));
}

void chunk(std::vector<unsigned char>& out, const char* type, const unsigned char* data, std::size_t n) {
    put32(out, static_cast<std::uint32_t>(n));
    const std::size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    if (n) out.insert(out.end(), data, data + n);
    put32(out, crc32(out.data() + start, 4 + n));
}

std::uint32_t adler32(const unsigned char* data, std::size_t n) {
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < n; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

// zlib stream made of stored deflate blocks. Valid PNG, no extra compressor.
void zlib_store(const std::vector<unsigned char>& raw, std::vector<unsigned char>& out) {
    out.push_back(0x78);
    out.push_back(0x01);
    std::size_t offset = 0;
    while (offset < raw.size() || raw.empty()) {
        const std::size_t n = std::min<std::size_t>(65535, raw.size() - offset);
        const bool last = offset + n >= raw.size();
        out.push_back(last ? 1 : 0);
        out.push_back(static_cast<unsigned char>(n & 0xff));
        out.push_back(static_cast<unsigned char>(n >> 8));
        const unsigned nlen = static_cast<unsigned>(n) ^ 0xffffu;
        out.push_back(static_cast<unsigned char>(nlen & 0xff));
        out.push_back(static_cast<unsigned char>(nlen >> 8));
        if (n) out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                          raw.begin() + static_cast<std::ptrdiff_t>(offset + n));
        offset += n;
        if (raw.empty()) break;
    }
    put32(out, adler32(raw.data(), raw.size()));
}

bool write_png(int width, int height, int bit_depth, const std::vector<unsigned char>& raw,
               std::vector<unsigned char>& out) {
    if (width <= 0 || height <= 0) return false;
    out.clear();
    const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    out.insert(out.end(), sig, sig + 8);
    unsigned char ihdr[13] = {};
    ihdr[0] = static_cast<unsigned char>(width >> 24);
    ihdr[1] = static_cast<unsigned char>(width >> 16);
    ihdr[2] = static_cast<unsigned char>(width >> 8);
    ihdr[3] = static_cast<unsigned char>(width);
    ihdr[4] = static_cast<unsigned char>(height >> 24);
    ihdr[5] = static_cast<unsigned char>(height >> 16);
    ihdr[6] = static_cast<unsigned char>(height >> 8);
    ihdr[7] = static_cast<unsigned char>(height);
    ihdr[8] = static_cast<unsigned char>(bit_depth);
    ihdr[9] = 6;  // RGBA
    chunk(out, "IHDR", ihdr, 13);
    const unsigned char srgb = 0;  // perceptual
    chunk(out, "sRGB", &srgb, 1);
    std::vector<unsigned char> idat;
    zlib_store(raw, idat);
    chunk(out, "IDAT", idat.data(), idat.size());
    chunk(out, "IEND", nullptr, 0);
    return true;
}

}  // namespace

bool write_png_rgba8(int width, int height, const unsigned char* rgba, std::vector<unsigned char>& out) {
    if (!rgba) return false;
    std::vector<unsigned char> raw;
    raw.reserve(static_cast<std::size_t>(height) * (1 + static_cast<std::size_t>(width) * 4));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);
        const unsigned char* row = rgba + static_cast<std::size_t>(y * width * 4);
        raw.insert(raw.end(), row, row + width * 4);
    }
    return write_png(width, height, 8, raw, out);
}

bool read_png_rgba8(const unsigned char* png, std::size_t nbytes, int& width, int& height,
                    std::vector<unsigned char>& rgba) {
    if (!png || nbytes < 33) return false;
    const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (std::memcmp(png, sig, 8) != 0) return false;
    std::size_t at = 8;
    width = 0;
    height = 0;
    std::vector<unsigned char> idat;
    while (at + 12 <= nbytes) {
        const std::uint32_t n = (std::uint32_t(png[at]) << 24) | (std::uint32_t(png[at + 1]) << 16) |
                                (std::uint32_t(png[at + 2]) << 8) | std::uint32_t(png[at + 3]);
        if (at + 12 + n > nbytes) return false;
        const char* type = reinterpret_cast<const char*>(png + at + 4);
        const unsigned char* data = png + at + 8;
        if (std::memcmp(type, "IHDR", 4) == 0 && n >= 13) {
            width = (data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
            height = (data[4] << 24) | (data[5] << 16) | (data[6] << 8) | data[7];
            if (data[8] != 8 || data[9] != 6) return false;
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), data, data + n);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        at += 12 + n;
    }
    if (width <= 0 || height <= 0 || idat.size() < 6) return false;
    std::vector<unsigned char> raw;
    std::size_t z = 2;
    while (z + 5 <= idat.size()) {
        const bool last = (idat[z] & 1) != 0;
        const unsigned len = idat[z + 1] | (unsigned(idat[z + 2]) << 8);
        z += 5;
        if (z + len > idat.size()) return false;
        raw.insert(raw.end(), idat.begin() + static_cast<std::ptrdiff_t>(z),
                   idat.begin() + static_cast<std::ptrdiff_t>(z + len));
        z += len;
        if (last) break;
    }
    const std::size_t stride = static_cast<std::size_t>(width) * 4;
    if (raw.size() < static_cast<std::size_t>(height) * (stride + 1)) return false;
    rgba.assign(static_cast<std::size_t>(width * height * 4), 0);
    for (int y = 0; y < height; ++y) {
        const unsigned char* row = raw.data() + static_cast<std::size_t>(y) * (stride + 1);
        if (row[0] != 0) return false;
        std::memcpy(rgba.data() + static_cast<std::size_t>(y) * stride, row + 1, stride);
    }
    return true;
}

bool write_png_rgba16(int width, int height, const std::uint16_t* rgba, std::vector<unsigned char>& out) {
    if (!rgba) return false;
    std::vector<unsigned char> raw;
    raw.reserve(static_cast<std::size_t>(height) * (1 + static_cast<std::size_t>(width) * 8));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0);
        for (int x = 0; x < width * 4; ++x) {
            const std::uint16_t sample = rgba[static_cast<std::size_t>((y * width * 4) + x)];
            raw.push_back(static_cast<unsigned char>(sample >> 8));
            raw.push_back(static_cast<unsigned char>(sample & 0xff));
        }
    }
    return write_png(width, height, 16, raw, out);
}
