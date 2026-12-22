#pragma once

#include "capture.hpp"

namespace impostor {

struct Pixels {
	int width = 0, height = 0;
	std::vector<uint8_t> data;
};

// Decodes the 8-bit 4:4:4 or monochrome still images that capture converters write: RGB, or only red when red_only.
Pixels decode_avif(Bytes file, bool red_only);

} // namespace impostor
