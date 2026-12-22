#include "xuastc.hpp"

// The source and not the header, for g_transcoder_initialized: see init_tables.
#include <basisu_transcoder.cpp>

#include <memory>

namespace impostor {

// uastc_init's tables of solid BC7 blocks. It keeps the first best pair, so the search can stop at an exact one.
static void init_solid_blocks() {
	auto search = [](int want, uint32_t weight, auto &&expand) {
		basist::endpoint_err best{};
		best.m_error = UINT16_MAX;
		for (uint32_t l = 0; l < 128 && best.m_error; ++l)
			for (uint32_t h = 0; h < 128 && best.m_error; ++h) {
				const int k = int((expand(l) * (64 - weight) + expand(h) * weight + 32) >> 6), error = (k - want) * (k - want);
				if (error < best.m_error)
					best = { uint16_t(error), uint8_t(l), uint8_t(h) };
			}
		return best;
	};
	for (int c = 0; c < 256; ++c) {
		for (uint32_t low = 0; low < 2; ++low)
			basist::g_bc7_mode_6_optimal_endpoints[c][low] = search(c, basist::g_bc7_weights4[basist::BC7ENC_MODE_6_OPTIMAL_INDEX], [&](uint32_t v) { return v << 1 | low; });
		basist::g_bc7_mode_5_optimal_endpoints[c] = search(c, basist::g_bc7_weights2[basist::BC7ENC_MODE_5_OPTIMAL_INDEX], [](uint32_t v) { return v << 1 | v >> 6; });
	}
}

// basisu_transcoder_init prepares every format and all 14 block sizes, in 21 MB and 6300 heap blocks: more than a guest has.
// This makes the tables that XUASTC reads, for the block size at hand. tests/native_test.cpp holds the two to equal output.
static void init_tables(uint32_t bw, uint32_t bh) {
	namespace ldr = basist::astc_ldr_t;
	if (!basist::g_transcoder_initialized) {
		astc_helpers::init_tables();
		basist::astc_6x6_hdr::init_quantize_tables();
		ldr::compute_base_ofs_requantize_tabs();
		basist::arith_fastbits_f32::init();
		basist::bc7f::init();
		init_solid_blocks();
		ldr::g_initialized = true;
		basist::g_transcoder_initialized = true;
	}
	const int index = astc_helpers::find_astc_block_size_index(bw, bh);
	if (index < 0)
		fail("Invalid XUASTC image");
	if (!ldr::g_encoder_trial_modes[index].empty())
		return;
	// The loop bodies of init_astc_block_grid_data_hash and init_transcoding_tables; the gamma is read by encoders only.
	for (uint32_t gh = 2; gh <= bh; ++gh)
		for (uint32_t gw = 2; gw <= bw; ++gw) {
			ldr::astc_block_grid_data grid(1.0f);
			ldr::compute_upsample_matrix(grid.m_upsample_matrix, bw, bh, gw, gh);
			ldr::compute_adjoint_downsample_matrix(grid.m_downsample_matrix, bw, bh, gw, gh);
			ldr::g_astc_block_grid_data_hash.insert(ldr::astc_block_grid_config(bw, bh, gw, gh), grid);
		}
	ldr::create_encoder_trial_modes_table(bw, bh, ldr::g_encoder_trial_modes[index], ldr::g_grouped_encoder_trial_modes[index], false, false);
	ldr::g_grid_weight_dcts[index].init(bw, bh);
}

void prepare_all_formats() {
	namespace ldr = basist::astc_ldr_t;
	for (uint32_t i = 0; i < astc_helpers::cTOTAL_BLOCK_SIZES; ++i) {
		ldr::g_encoder_trial_modes[i] = {};
		ldr::g_grouped_encoder_trial_modes[i] = {};
		ldr::g_grid_weight_dcts[i] = {};
	}
	ldr::g_astc_block_grid_data_hash.clear();
	ldr::g_initialized = basist::g_transcoder_initialized = false;
	basist::basisu_transcoder_init();
}

// The path of needle-tools/image-3d's src/xuastc/bridge.cpp: Basis Universal checks the container, and the picture goes
// straight to the XUASTC decoder, so that the decoders of the other KTX2 formats are not linked.
Texture transcode_xuastc(Bytes file, Blocks wanted) {
	const char *bad = "Invalid XUASTC image";
	const auto header = std::make_unique<basist::ktx2_transcoder>();
	basist::ktx2_transcoder &p = *header;
	if (file.size() > UINT32_MAX || !p.init(file.data(), uint32_t(file.size())) || !p.is_xuastc_ldr() || p.get_levels() != 1 || p.get_faces() != 1 || p.get_layers() > 1)
		fail(bad);
	const uint32_t width = p.get_width(), height = p.get_height(), bw = p.get_block_width(), bh = p.get_block_height();
	if (!width || !height || width > uint32_t(kMaxTexture) || height > uint32_t(kMaxTexture) || !bw || !bh)
		fail(bad);
	init_tables(bw, bh);
	const uint64_t sgd = p.get_header().m_sgd_byte_offset.get_uint64(), length = p.get_header().m_sgd_byte_length.get_uint64();
	if ((length != sizeof(basist::ktx2_slice_offset_len_desc_orig) && length != sizeof(basist::ktx2_slice_offset_len_desc_std)) || sgd > file.size() || file.size() - sgd < length)
		fail(bad);
	basist::ktx2_slice_offset_len_desc_orig slice;
	std::memcpy(&slice, file.data() + sgd, sizeof slice);
	const uint64_t offset = p.get_level_index()[0].m_byte_offset.get_uint64() + uint32_t(slice.m_slice_byte_offset);
	const uint32_t size = slice.m_slice_byte_length;
	if (!size || offset > file.size() || size > file.size() - offset)
		fail(bad);

	Texture out;
	out.width = int(width);
	out.height = int(height);
	// Block layouts need whole blocks.
	if (width % 4 == 0 && height % 4 == 0 && (wanted == Blocks::Bc7 || (wanted == Blocks::Astc4x4 && bw == 4 && bh == 4)))
		out.layout = wanted;
	using Format = basist::transcoder_texture_format;
	const Format format = out.layout == Blocks::Bc7 ? Format::cTFBC7_RGBA : out.layout == Blocks::Astc4x4 ? Format::cTFASTC_LDR_4x4_RGBA : Format::cTFRGBA32;
	out.data.resize(basist::basis_compute_transcoded_image_size_in_bytes(format, width, height));
	basist::basisu_lowlevel_xuastc_ldr_transcoder decoder;
	if (out.data.empty() ||
			!decoder.transcode_image(p.get_basis_tex_format(), true, format, out.data.data(), uint32_t(out.data.size() / basist::basis_get_bytes_per_block_or_pixel(format)),
					file.data(), uint32_t(file.size()), (width + bw - 1) / bw, (height + bh - 1) / bh, width, height, 0, uint32_t(offset), size, 0, p.get_has_alpha(), false))
		fail(bad);
	return out;
}

} // namespace impostor
