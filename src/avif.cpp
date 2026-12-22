#include "avif.hpp"

#include <dav1d/dav1d.h>

#include <memory>

namespace impostor {
namespace {

constexpr const char *kBad = "Invalid AVIF image";

uint64_t be(Bytes b, size_t at, int size) {
	if (at > b.size() || size_t(size) > b.size() - at)
		fail(kBad);
	uint64_t v = 0;
	for (int i = 0; i < size; ++i)
		v = v << 8 | b[at + i];
	return v;
}

Bytes child(Bytes parent, const char *name) {
	for (size_t at = 0; at < parent.size();) {
		uint64_t size = be(parent, at, 4), head = 8;
		if (size == 1)
			size = be(parent, at + 8, 8), head = 16;
		else if (size == 0)
			size = parent.size() - at;
		if (size < head || size > parent.size() - at)
			fail(kBad);
		if (tag(parent, at + 4, name))
			return parent.subspan(at + head, size - head);
		at += size;
	}
	fail(kBad);
}

// The bytes of the primary item, which must be one extent stored in the file itself.
Bytes primary_item(Bytes file) {
	const Bytes meta = child(file, "meta").subspan(4), pitm = child(meta, "pitm"), iloc = child(meta, "iloc");
	const uint64_t primary = be(pitm, 4, be(pitm, 0, 1) ? 4 : 2);
	const int version = int(be(iloc, 0, 1)), sizes = int(be(iloc, 4, 2));
	const int offset_size = sizes >> 12, length_size = sizes >> 8 & 15, base_size = sizes >> 4 & 15, index_size = version ? sizes & 15 : 0;
	if (version > 2)
		fail(kBad);
	const int id_size = version == 2 ? 4 : 2;
	size_t at = 6;
	auto next = [&](int size) {
		const uint64_t v = be(iloc, at, size);
		at += size;
		return v;
	};
	for (uint64_t items = next(id_size); items; --items) {
		const uint64_t id = next(id_size), method = version ? next(2) & 15 : 0, reference = next(2), base = next(base_size), extents = next(2);
		for (uint64_t e = 0; e < extents; ++e) {
			next(index_size);
			const uint64_t offset = next(offset_size), length = next(length_size);
			if (id != primary)
				continue;
			if (method || reference || extents != 1 || base > file.size() || offset > file.size() - base || length > file.size() - base - offset)
				fail(kBad);
			return file.subspan(base + offset, length);
		}
	}
	fail(kBad);
}

uint8_t byte(float v) {
	return uint8_t(std::clamp(v + 0.5f, 0.0f, 255.0f));
}

} // namespace

Pixels decode_avif(Bytes file, bool red_only) {
	const Bytes item = primary_item(file);
	Dav1dSettings settings;
	dav1d_default_settings(&settings);
	settings.n_threads = 1;
	settings.max_frame_delay = 1;
	settings.frame_size_limit = unsigned(kMaxTexture) * kMaxTexture;
	settings.logger.callback = nullptr;
	Dav1dContext *opened = nullptr;
	if (dav1d_open(&opened, &settings) < 0)
		fail("The AV1 decoder did not start");
	struct Close {
		void operator()(Dav1dContext *c) const { dav1d_close(&c); }
	};
	const std::unique_ptr<Dav1dContext, Close> context(opened);

	Dav1dData data{};
	uint8_t *copy = dav1d_data_create(&data, item.size());
	if (!copy)
		fail(kBad);
	std::copy(item.begin(), item.end(), copy);
	Dav1dPicture picture{};
	const int sent = dav1d_send_data(context.get(), &data);
	const int got = sent < 0 ? sent : dav1d_get_picture(context.get(), &picture);
	if (data.sz)
		dav1d_data_unref(&data);
	if (got < 0)
		fail(kBad);
	struct Unref {
		void operator()(Dav1dPicture *p) const { dav1d_picture_unref(p); }
	};
	const std::unique_ptr<Dav1dPicture, Unref> held(&picture);

	const bool gray = picture.p.layout == DAV1D_PIXEL_LAYOUT_I400;
	const auto matrix = picture.seq_hdr->mtrx;
	if (picture.p.bpc != 8 || (!gray && picture.p.layout != DAV1D_PIXEL_LAYOUT_I444) || !picture.seq_hdr->color_range)
		fail("Unsupported AVIF pixel format");
	float kr = 0.299f, kb = 0.114f;
	if (matrix == DAV1D_MC_BT709)
		kr = 0.2126f, kb = 0.0722f;
	else if (matrix != DAV1D_MC_BT601 && matrix != DAV1D_MC_BT470BG && matrix != DAV1D_MC_UNKNOWN && matrix != DAV1D_MC_IDENTITY)
		fail("Unsupported AVIF colour matrix");
	const float rv = 2 - 2 * kr, bu = 2 - 2 * kb, gu = bu * kb / (1 - kr - kb), gv = rv * kr / (1 - kr - kb);

	Pixels out{ picture.p.w, picture.p.h, {} };
	const int channels = red_only ? 1 : 3;
	out.data.resize(size_t(out.width) * out.height * channels);
	uint8_t *to = out.data.data();
	for (int y = 0; y < out.height; ++y) {
		const uint8_t *py = static_cast<const uint8_t *>(picture.data[0]) + y * picture.stride[0];
		const uint8_t *pu = gray ? nullptr : static_cast<const uint8_t *>(picture.data[1]) + y * picture.stride[1];
		const uint8_t *pv = gray ? nullptr : static_cast<const uint8_t *>(picture.data[2]) + y * picture.stride[1];
		for (int x = 0; x < out.width; ++x, to += channels) {
			uint8_t rgb[3] = { py[x], py[x], py[x] };
			if (!gray && matrix == DAV1D_MC_IDENTITY) {
				rgb[0] = pv[x], rgb[1] = py[x], rgb[2] = pu[x];
			} else if (!gray) {
				const float l = py[x], u = pu[x] - 128.0f, v = pv[x] - 128.0f;
				rgb[0] = byte(l + rv * v);
				if (!red_only)
					rgb[1] = byte(l - gu * u - gv * v), rgb[2] = byte(l + bu * u);
			}
			std::copy(rgb, rgb + channels, to);
		}
	}
	return out;
}

} // namespace impostor
