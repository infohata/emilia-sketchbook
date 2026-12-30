// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <cstdint>
#include <vector>

// Write an 8-bit or 16-bit RGBA PNG. Samples are sRGB. 16-bit values are native
// endian on input and stored big-endian, as PNG requires.
bool write_png_rgba8(int width, int height, const unsigned char* rgba, std::vector<unsigned char>& out);
bool write_png_rgba16(int width, int height, const std::uint16_t* rgba, std::vector<unsigned char>& out);
