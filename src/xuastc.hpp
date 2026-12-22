#pragma once

#include "capture.hpp"

namespace impostor {

enum class Blocks { Rgba8, Bc7, Astc4x4 };

struct Texture {
	int width = 0, height = 0;
	Blocks layout = Blocks::Rgba8;
	std::vector<uint8_t> data;
};

// Turns a KTX2 file with one XUASTC picture into the wanted layout. ASTC is kept only for a picture that is ASTC 4x4 already.
Texture transcode_xuastc(Bytes file, Blocks wanted);

// Basis Universal's own start-up, for the test that compares it with the smaller one in transcode_xuastc.
void prepare_all_formats();

} // namespace impostor
