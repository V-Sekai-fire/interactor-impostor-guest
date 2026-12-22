#include "../src/avif.hpp"
#include "../src/xuastc.hpp"

#include <zlib.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace impostor;

static int checks = 0, failures = 0;

static void ok(bool cond, const std::string &what) {
	++checks;
	if (!cond) {
		++failures;
		std::printf("FAIL %s\n", what.c_str());
	}
}

template <typename F>
static std::string refusal(F &&f) {
	try {
		f();
		return "";
	} catch (const std::exception &e) {
		return e.what();
	}
}

template <typename F>
static void refused(const std::string &name, const std::string &why, F &&f) {
	const std::string got = refusal(f);
	ok(got == why, name + ": wanted \"" + why + "\", got \"" + got + "\"");
}

static std::vector<uint8_t> file(const std::filesystem::path &path) {
	std::ifstream in(path, std::ios::binary);
	return { std::istreambuf_iterator<char>(in), {} };
}

static std::string replaced(std::string text, const std::string &from, const std::string &to) {
	const size_t at = text.find(from);
	ok(at != std::string::npos, "the metadata under test holds " + from);
	return at == std::string::npos ? text : text.replace(at, from.size(), to);
}

static const std::string kBox = R"({"c":[0,0,0],"a":[[1,0,0],[0,1,0],[0,0,1]],"h":[1,1,1],"v":[[0,0,8,8],[8,0,8,8],[0,8,8,8],[8,8,8,8],[0,0,8,8],[0,0,8,8]],"d":[0,65535,0,65535,0,65535,0,65535,0,65535,0,65535]})";
static const std::string kMeta = R"({"version":1,"pages":[{"size":16,"emission":false,"images":[0,1,2]}],"batches":[{"page":0,"blend":false,"cutoff":0.5,"boxes":[)" + kBox +
		R"(]}],"images":[{"bytes":2,"mime":"image/png"},{"bytes":3,"mime":"image/webp"},{"bytes":4,"mime":"image/avif"}]})";

static std::vector<uint8_t> raw_of(const std::string &meta, size_t payload = 9) {
	std::vector<uint8_t> raw(4 + meta.size() + payload);
	for (int i = 0; i < 4; ++i)
		raw[i] = uint8_t(meta.size() >> 8 * i);
	std::copy(meta.begin(), meta.end(), raw.begin() + 4);
	return raw;
}

static Capture read(const std::string &meta, size_t payload = 9) {
	const auto raw = raw_of(meta, payload);
	return read_capture(raw, raw.size());
}

static void metadata() {
	const Capture c = read(kMeta);
	const size_t base = 4 + kMeta.size();
	ok(!c.baked && c.pages.size() == 1 && c.batches.size() == 1 && c.batches[0].boxes.size() == 1, "a valid capture is read");
	ok(c.images.size() == 3 && c.images[1].begin == base + 2 && c.images[1].end == base + 5 && c.images[1].mime == Mime::Webp, "payloads follow the metadata in order");

	const auto edited = with_images(raw_of(kMeta), { { 2, "image/png" }, { 3, "image/webp" }, { 70, "image/webp" } });
	const std::string text(edited.begin() + 4, edited.end());
	ok(le32(edited, 0) == text.size() && text.starts_with(kMeta.substr(0, kMeta.find("\"images\":[{"))) && text.ends_with(R"({"bytes":70,"mime":"image/webp"}]})"), "new images leave the other metadata to the byte");
	ok(read_capture(edited, edited.size() + 75).images[2].mime == Mime::Webp, "the edited metadata is valid");

	const std::pair<const char *, std::pair<const char *, const char *>> box[] = {
		{ "zero half size", { "\"h\":[1,1,1]", "\"h\":[1,0,1]" } },
		{ "flat basis", { "[0,0,1]]", "[0,1,0]]" } },
		{ "rectangle past the atlas", { "[8,8,8,8]", "[9,8,8,8]" } },
		{ "empty rectangle", { "[8,8,8,8]", "[8,8,0,8]" } },
		{ "five rectangles", { ",[0,0,8,8]]", "]" } },
		{ "depth over 65535", { "65535]", "65536]" } },
	};
	for (const auto &[name, edit] : box)
		refused(name, "Invalid capture box", [&] { read(replaced(kMeta, edit.first, edit.second)); });
	const std::array<const char *, 4> rows[] = {
		{ "version 3", "\"version\":1", "\"version\":3", "Unsupported capture version" },
		{ "version 2 without its appearance", "\"version\":1", "\"version\":2", "Unsupported capture appearance" },
		{ "a page image used twice", "[0,1,2]", "[0,1,1]", "Invalid capture page" },
		{ "a page image out of range", "[0,1,2]", "[0,1,3]", "Invalid capture page" },
		{ "a fractional page size", "\"size\":16", "\"size\":16.5", "Invalid capture page" },
		{ "a page of no batch", "\"page\":0", "\"page\":1", "Invalid capture batch" },
		{ "cutoff 1", "\"cutoff\":0.5", "\"cutoff\":1", "Invalid capture batch" },
		{ "an unknown MIME type", "image/png", "image/gif", "Invalid capture image" },
		{ "an image past the end", "\"bytes\":4", "\"bytes\":5", "Invalid capture image" },
		{ "bytes after the last image", "\"bytes\":4", "\"bytes\":3", "Unexpected capture payload" },
		{ "a missing brace", "}]}", "}]", "Invalid capture metadata: not JSON" },
	};
	for (const auto &r : rows)
		refused(r[0], r[3], [&] { read(replaced(kMeta, r[1], r[2])); });
	refused("a metadata length past the end", "Invalid capture metadata", [&] {
		auto raw = raw_of(kMeta);
		raw[2] = 1;
		read_capture(raw, raw.size());
	});
	refused("deep nesting", "Invalid capture metadata: not JSON", [&] { read(std::string(4000, '[')); });
}

static std::vector<uint8_t> webp(int captures, bool odd = false) {
	std::vector<uint8_t> b{ 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P', 'V', 'P', '8', 'X', 3, 0, 0, 0, 1, 2, 3, 0 };
	for (int i = 0; i < captures; ++i) {
		const uint8_t chunk[] = { 'I', '3', 'D', '1', uint8_t(odd ? 7 : 6), 0, 0, 0, 'I', '3', 'D', '1', 31, 139 };
		b.insert(b.end(), std::begin(chunk), std::end(chunk));
		if (odd)
			b.insert(b.end(), { 9, 0 });
	}
	b[4] = uint8_t(b.size() - 8);
	return b;
}

static void container() {
	const Range one = gzip_range(webp(1)), odd = gzip_range(webp(1, true));
	ok(one.begin == 36 && one.end == 38, "the capture chunk of a WebP is found after an odd-sized chunk");
	ok(odd.end - odd.begin == 3, "an odd-sized capture chunk excludes its padding");
	const std::vector<uint8_t> bare{ 'I', '3', 'D', '1', 31, 139 };
	ok(gzip_range(bare).begin == 4, "a raw .i3d is accepted");
	refused("a plain WebP", "WebP has no 3D capture", [] { gzip_range(webp(0)); });
	refused("two captures", "Duplicate WebP capture", [] { gzip_range(webp(2)); });
	refused("another file", "Not an Image 3D file", [] { gzip_range(std::vector<uint8_t>(40)); });
	refused("an empty file", "Not an Image 3D file", [] { gzip_range({}); });
	refused("a cut WebP", "Invalid WebP length", [] {
		auto b = webp(1);
		b.pop_back();
		gzip_range(b);
	});
	refused("a chunk past the end", "Invalid WebP chunk", [] {
		auto b = webp(1);
		b[28] = 200;
		gzip_range(b);
	});
}

static void packing() {
	const std::vector<uint8_t> capture{ 'I', '3', 'D', '1', 31, 139, 8 }, simple{ 'R', 'I', 'F', 'F', 14, 0, 0, 0, 'W', 'E', 'B', 'P', 'V', 'P', '8', ' ', 2, 0, 0, 0, 5, 6 };
	const auto out = pack_webp(simple, 300, 2, true, capture);
	const Range at = gzip_range(out);
	ok(std::equal(out.begin() + at.begin, out.begin() + at.end, capture.begin() + 4, capture.end()), "a packed capture is read back");
	const std::vector<uint8_t> header{ 'V', 'P', '8', 'X', 10, 0, 0, 0, 16, 0, 0, 0, 43, 1, 0, 1, 0, 0, 'V', 'P', '8', ' ' };
	ok(std::equal(header.begin(), header.end(), out.begin() + 12), "a simple poster gets an extended header with its size and alpha");
	ok(out.size() % 2 == 0 && le32(out, 4) + 8 == out.size(), "the packed file is padded and its length is right");
	const std::vector<uint8_t> other{ 'I', '3', 'D', '1', 31, 139, 9, 9 };
	auto more = out;
	more.insert(more.end(), { 'X', 'M', 'P', ' ', 2, 0, 0, 0, 7, 8 });
	more[4] = uint8_t(more.size() - 8);
	const auto swapped = swap_capture(more, other);
	const Range now = gzip_range(swapped);
	ok(std::equal(swapped.begin() + now.begin, swapped.begin() + now.end, other.begin() + 4, other.end()), "a swapped capture is read back");
	ok(swapped[swapped.size() - 1] == 8 && std::equal(more.begin() + 12, more.begin() + at.begin - 8, swapped.begin() + 12), "swapping keeps the chunks on both sides");
	ok(swap_capture(capture, other) == other, "a raw .i3d is replaced whole");
	refused("a packed poster", "Duplicate WebP capture", [&] { gzip_range(pack_webp(out, 300, 2, true, capture)); });
	refused("a poster that is not a WebP", "Invalid poster", [&] { pack_webp(capture, 1, 1, false, capture); });
}

static void geometry() {
	for (const char *edit : { "[1,0,0]", "[-1,0,0]" }) {
		const Capture c = read(replaced(kMeta, "[1,0,0]", edit));
		const auto p = carrier(c.batches[0].boxes[0]);
		for (int i = 0; i < 36; i += 3) {
			const Vec3 &a = p[i], &b = p[i + 1], &d = p[i + 2];
			Vec3 e, f, middle;
			for (int k = 0; k < 3; ++k)
				e[k] = b[k] - a[k], f[k] = d[k] - a[k], middle[k] = a[k] + b[k] + d[k];
			const float out = middle[0] * (e[1] * f[2] - e[2] * f[1]) + middle[1] * (e[2] * f[0] - e[0] * f[2]) + middle[2] * (e[0] * f[1] - e[1] * f[0]);
			ok(out < 0, std::string("triangle ") + std::to_string(i / 3) + " is clockwise from outside with axis " + edit);
		}
	}
	const Fit fit = fit_bounds({ { -1, 0, 0 }, { 1, 0, 2 } }, 1, 60, 1);
	ok(std::fabs(fit.distance - 2 * std::sqrt(2.0f)) < 1e-5f && fit.center == Vec3{ 0, 0, 1 }, "a camera fits the bounding sphere");
	ok(fit_bounds({ { -1, 0, 0 }, { 1, 0, 2 } }, 0.5, 60, 1).distance > fit.distance, "a narrow view stands farther back");
	refused("fitting without support points", "Capture has no surface bounds", [] { fit_bounds({}, 1, 60, 1); });
}

static void avif(const std::filesystem::path &data) {
	const auto ramp = file(data / "ramp.avif");
	ok(!ramp.empty(), "tests/data/ramp.avif is there");
	if (ramp.empty())
		return;
	const Pixels rgb = decode_avif(ramp, false), red = decode_avif(ramp, true);
	ok(rgb.width == 64 && rgb.height == 48 && rgb.data.size() == 64 * 48 * 3 && red.data.size() == 64 * 48, "the AVIF ramp has its size");
	int worst = 0;
	bool same = true;
	for (int y = 0; y < 48; ++y)
		for (int x = 0; x < 64; ++x) {
			const int at = (y * 64 + x) * 3, want[3] = { x * 4, y * 5, (x + y) * 2 };
			for (int k = 0; k < 3; ++k)
				worst = std::max(worst, std::abs(rgb.data[at + k] - want[k]));
			same = same && rgb.data[at] == red.data[at / 3];
		}
	ok(worst <= 8, "the AVIF ramp decodes to its colours, worst error " + std::to_string(worst));
	ok(same, "the red-only decode is the red channel");
	refused("a 4:2:0 AVIF", "Unsupported AVIF pixel format", [&] { decode_avif(file(data / "ramp-420.avif"), false); });
	for (size_t cut = 0; cut < ramp.size(); cut += 7)
		ok(!refusal([&] { decode_avif(Bytes(ramp).first(cut), false); }).empty(), "an AVIF cut to " + std::to_string(cut) + " bytes is refused");
}

static void xuastc(const std::filesystem::path &data) {
	const auto chart = file(data / "chart.ktx2");
	ok(!chart.empty(), "tests/data/chart.ktx2 is there");
	if (chart.empty())
		return;
	const Texture rgba = transcode_xuastc(chart, Blocks::Rgba8), bc7 = transcode_xuastc(chart, Blocks::Bc7), astc = transcode_xuastc(chart, Blocks::Astc4x4);
	ok(rgba.width == 256 && rgba.height == 256 && rgba.data.size() == 256 * 256 * 4, "the chart transcodes to RGBA");
	ok(bc7.layout == Blocks::Bc7 && bc7.data.size() == 256 * 256 && astc.layout == Blocks::Astc4x4 && astc.data.size() == 256 * 256, "the chart transcodes to 16-byte blocks");
	const uint8_t *red = &rgba.data[(47 * 256 + 77) * 4];
	ok(std::abs(red[0] - 175) < 6 && std::abs(red[1] - 54) < 6 && std::abs(red[2] - 60) < 6 && red[3] == 255, "the red patch is red");
	for (size_t cut = 0; cut < chart.size(); cut += 41)
		ok(!refusal([&] { transcode_xuastc(Bytes(chart).first(cut), Blocks::Bc7); }).empty(), "a KTX2 cut to " + std::to_string(cut) + " bytes is refused");
}

// Basis Universal's own start-up fills every table; the guest's fills few. A table that is missing changes the output.
static void same_tables(const std::vector<std::vector<uint8_t>> &pictures) {
	std::vector<std::vector<uint8_t>> small;
	const Blocks layouts[] = { Blocks::Rgba8, Blocks::Bc7, Blocks::Astc4x4 };
	for (const auto &picture : pictures)
		for (Blocks layout : layouts)
			small.push_back(transcode_xuastc(picture, layout).data);
	prepare_all_formats();
	int differ = 0;
	size_t at = 0;
	for (const auto &picture : pictures)
		for (Blocks layout : layouts)
			differ += transcode_xuastc(picture, layout).data != small[at++];
	ok(at > 0 && differ == 0, std::to_string(differ) + " of " + std::to_string(at) + " transcoded pictures change with Basis Universal's full tables");
}

static std::vector<uint8_t> inflated(Bytes packed) {
	z_stream z{};
	inflateInit2(&z, 16 + MAX_WBITS);
	std::vector<uint8_t> out, part(1 << 20);
	z.next_in = const_cast<Bytef *>(packed.data());
	z.avail_in = uInt(packed.size());
	int code;
	do {
		z.next_out = part.data();
		z.avail_out = uInt(part.size());
		code = inflate(&z, Z_NO_FLUSH);
		out.insert(out.end(), part.data(), part.data() + (part.size() - z.avail_out));
	} while (code == Z_OK);
	inflateEnd(&z);
	return out;
}

// Every capture that upstream publishes must be read, and its AVIF images must have the size their page declares.
static void published(const std::filesystem::path &root, std::vector<std::vector<uint8_t>> &pictures) {
	int captures = 0, images = 0, basis = 0;
	for (const auto &entry : std::filesystem::recursive_directory_iterator(root)) {
		const auto path = entry.path();
		if (path.extension() != ".i3d" && (path.extension() != ".webp" || path.stem().string().starts_with("view-")))
			continue;
		const std::string why = refusal([&] {
			const auto bytes = file(path);
			const Range at = gzip_range(bytes);
			const auto raw = inflated(Bytes(bytes).subspan(at.begin, at.end - at.begin));
			const Capture c = read_capture(raw, raw.size());
			++captures;
			for (const Page &page : c.pages)
				for (int role = 0; role < (c.baked ? 2 : 3); ++role) {
					const Payload &image = c.images[page.images[role]];
					if (path.extension() == ".webp")
						continue;
					if (image.mime == Mime::Ktx2) {
						const Texture t = transcode_xuastc(Bytes(raw).subspan(image.begin, image.end - image.begin), Blocks::Bc7);
						pictures.emplace_back(raw.begin() + image.begin, raw.begin() + image.end);
						ok(t.width == page.size * (page.emission ? 2 : 1) && t.height == page.size && t.layout == Blocks::Bc7, path.string() + ": XUASTC size");
						++basis;
					}
					if (image.mime != Mime::Avif)
						continue;
					const Pixels p = decode_avif(Bytes(raw).subspan(image.begin, image.end - image.begin), role == 2);
					ok(p.width == page.size * (role == 2 ? 3 : page.emission ? 2 : 1) && p.height == page.size * (role == 2 ? 2 : 1), path.string() + ": AVIF size");
					++images;
				}
		});
		ok(why.empty(), path.string() + ": " + why);
	}
	ok(captures > 0, "upstream captures were found under " + root.string());
	std::printf("published: %d captures read, %d AVIF and %d XUASTC images decoded\n", captures, images, basis);
}

int main(int argc, char **argv) {
	if (argc < 2)
		return std::puts("usage: native_test <tests/data> [<image-3d checkout>/demo/public]"), 2;
	metadata();
	container();
	packing();
	geometry();
	avif(argv[1]);
	xuastc(argv[1]);
	std::vector<std::vector<uint8_t>> pictures;
	for (const char *name : { "chart.ktx2", "detail-4x4.ktx2", "detail-6x6.ktx2", "detail-8x6.ktx2" })
		if (auto bytes = file(std::filesystem::path(argv[1]) / name); !bytes.empty())
			pictures.push_back(std::move(bytes));
	if (argc > 2)
		published(argv[2], pictures);
	same_tables(pictures);
	std::printf("RESULT: %s %d of %d checks failed\n", failures ? "FAIL" : "PASS", failures, checks);
	return failures ? 1 : 0;
}
