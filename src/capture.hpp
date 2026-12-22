#pragma once

#include "json.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>

// The Image 3D capture format of needle-tools/image-3d (docs/format.md there): container, metadata and its checks.
namespace impostor {

using Bytes = std::span<const uint8_t>;
using Vec3 = std::array<float, 3>;

inline constexpr int kMaxTexture = 16384;
inline constexpr int kBoxTexels = 14;

[[noreturn]] inline void fail(const char *why) {
	throw std::runtime_error(why);
}

inline uint32_t le32(Bytes b, size_t at) {
	return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}

inline bool tag(Bytes b, size_t at, const char *name) {
	return at + 4 <= b.size() && std::memcmp(b.data() + at, name, 4) == 0;
}

struct Range {
	size_t begin, end;
};

// Where the gzip stream of a raw .i3d, or of a WebP's private I3D1 chunk, lies in the file.
inline Range gzip_range(Bytes b) {
	if (tag(b, 0, "I3D1"))
		return { 4, b.size() };
	if (b.size() < 12 || !tag(b, 0, "RIFF") || !tag(b, 8, "WEBP"))
		fail("Not an Image 3D file");
	if (uint64_t(le32(b, 4)) + 8 != b.size())
		fail("Invalid WebP length");
	Range found{ 0, 0 };
	for (size_t at = 12; at < b.size();) {
		if (at + 8 > b.size())
			fail("Truncated WebP chunk");
		const uint64_t size = le32(b, at + 4), end = at + 8 + size, next = end + size % 2;
		if (next > b.size() || (size % 2 && b[end] != 0))
			fail("Invalid WebP chunk");
		if (tag(b, at, "I3D1")) {
			if (found.end)
				fail("Duplicate WebP capture");
			found = { at + 8, size_t(end) };
		}
		at = next;
	}
	if (!found.end || !tag(b.first(found.end), found.begin, "I3D1"))
		fail("WebP has no 3D capture");
	return { found.begin + 4, found.end };
}

// Upstream's packWebp: the poster's chunks, an extended header if it has none, then the capture as a private chunk.
inline std::vector<uint8_t> pack_webp(Bytes poster, int width, int height, bool alpha, Bytes capture) {
	if (poster.size() < 20 || !tag(poster, 0, "RIFF") || !tag(poster, 8, "WEBP") || uint64_t(le32(poster, 4)) + 8 != poster.size())
		fail("Invalid poster");
	std::vector<uint8_t> out{ 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'E', 'B', 'P' };
	auto put = [&](uint32_t v, int size) {
		for (int i = 0; i < size; ++i)
			out.push_back(uint8_t(v >> 8 * i));
	};
	auto name = [&](const char *n) { out.insert(out.end(), n, n + 4); };
	if (!tag(poster, 12, "VP8X")) {
		name("VP8X");
		put(10, 4);
		put(alpha ? 16 : 0, 4);
		put(uint32_t(width - 1), 3);
		put(uint32_t(height - 1), 3);
	}
	out.insert(out.end(), poster.begin() + 12, poster.end());
	name("I3D1");
	put(uint32_t(capture.size()), 4);
	out.insert(out.end(), capture.begin(), capture.end());
	if (capture.size() % 2)
		out.push_back(0);
	const uint32_t size = uint32_t(out.size() - 8);
	for (int i = 0; i < 4; ++i)
		out[4 + i] = uint8_t(size >> 8 * i);
	return out;
}

// The file with its capture replaced: a raw .i3d is the capture, and a WebP keeps its other chunks.
inline std::vector<uint8_t> swap_capture(Bytes file, Bytes capture) {
	const Range old = gzip_range(file);
	if (old.begin == 4)
		return { capture.begin(), capture.end() };
	const size_t chunk = old.begin - 12, next = old.end + (old.end - chunk) % 2;
	std::vector<uint8_t> out(file.begin(), file.begin() + chunk + 4);
	auto put = [&](size_t at, size_t size) {
		for (int i = 0; i < 4; ++i)
			out[at + i] = uint8_t(size >> 8 * i);
	};
	out.resize(chunk + 8);
	put(chunk + 4, capture.size());
	out.insert(out.end(), capture.begin(), capture.end());
	if (capture.size() % 2)
		out.push_back(0);
	out.insert(out.end(), file.begin() + next, file.end());
	put(4, out.size() - 8);
	return out;
}

enum class Mime { Png, Jpeg, Webp, Avif, Ktx2 };

struct Payload {
	Mime mime;
	size_t begin, end;
};

struct Page {
	int size;
	bool emission;
	std::array<int, 3> images;
};

struct Box {
	Vec3 center, half;
	std::array<Vec3, 3> axis;
	std::array<std::array<float, 4>, 6> view;
	std::array<float, 12> depth;

	float determinant() const {
		const auto &[a, b, c] = axis;
		return c[0] * (a[1] * b[2] - a[2] * b[1]) + c[1] * (a[2] * b[0] - a[0] * b[2]) + c[2] * (a[0] * b[1] - a[1] * b[0]);
	}
	Vec3 corner(const Vec3 &q) const {
		Vec3 p = center;
		for (int k = 0; k < 3; ++k)
			for (int i = 0; i < 3; ++i)
				p[i] += axis[k][i] * half[k] * q[k];
		return p;
	}
	// The row of the box texture that the shader reads.
	void texels(float *out) const {
		std::fill(out, out + kBoxTexels * 4, 0.0f);
		std::copy(center.begin(), center.end(), out);
		std::copy(half.begin(), half.end(), out + 4);
		for (int k = 0; k < 3; ++k)
			std::copy(axis[k].begin(), axis[k].end(), out + 8 + k * 4);
		for (int k = 0; k < 6; ++k)
			std::copy(view[k].begin(), view[k].end(), out + 20 + k * 4);
		std::copy(depth.begin(), depth.end(), out + 44);
	}
};

struct Batch {
	int page;
	bool blend;
	float cutoff;
	std::vector<Box> boxes;
};

struct Capture {
	bool baked = false;
	int width = 0, height = 0;
	std::vector<Page> pages;
	std::vector<Batch> batches;
	std::vector<Payload> images;
	std::vector<Vec3> support;
};

namespace detail {

inline const Json &member(const Json &o, const char *key, const char *why) {
	const Json *v = o.type == Json::Object ? o.find(key) : nullptr;
	if (!v)
		fail(why);
	return *v;
}

inline const std::vector<Json> &list(const Json &v, size_t count, const char *why) {
	if (v.type != Json::List || v.items.empty() || (count && v.items.size() != count))
		fail(why);
	return v.items;
}

inline double real(const Json &v, const char *why) {
	if (v.type != Json::Number || !std::isfinite(v.number) || std::fabs(v.number) > 1e30)
		fail(why);
	return v.number;
}

inline int64_t whole(const Json &v, int64_t low, int64_t high, const char *why) {
	const double n = real(v, why);
	if (n != std::floor(n) || n < double(low) || n > double(high))
		fail(why);
	return int64_t(n);
}

inline bool boolean(const Json &v, const char *why) {
	if (v.type != Json::Bool)
		fail(why);
	return v.flag;
}

template <size_t N>
std::array<float, N> reals(const Json &v, const char *why) {
	const auto &items = list(v, N, why);
	std::array<float, N> out;
	for (size_t i = 0; i < N; ++i)
		out[i] = float(real(items[i], why));
	return out;
}

inline Box box(const Json &v, int size) {
	const char *why = "Invalid capture box";
	Box b;
	b.center = reals<3>(member(v, "c", why), why);
	b.half = reals<3>(member(v, "h", why), why);
	const auto &axes = list(member(v, "a", why), 3, why);
	for (int k = 0; k < 3; ++k) {
		b.axis[k] = reals<3>(axes[k], why);
		if (!(b.half[k] > 0))
			fail(why);
	}
	if (std::fabs(b.determinant()) < 1e-20f)
		fail(why);
	const auto &views = list(member(v, "v", why), 6, why);
	for (int k = 0; k < 6; ++k) {
		const auto r = b.view[k] = reals<4>(views[k], why);
		if (r[0] < 0 || r[1] < 0 || !(r[2] > 0) || !(r[3] > 0) || r[0] + r[2] > size || r[1] + r[3] > size)
			fail(why);
	}
	b.depth = reals<12>(member(v, "d", why), why);
	for (float d : b.depth)
		if (d < 0 || d > 65535)
			fail(why);
	return b;
}

} // namespace detail

// raw is the inflated stream: a little-endian JSON length, the JSON, then the image payloads in order.
inline Capture read_capture(Bytes head, size_t total) {
	using namespace detail;
	const char *meta = "Invalid capture metadata";
	if (head.size() < 4 || uint64_t(le32(head, 0)) + 4 > head.size())
		fail(meta);
	const size_t length = le32(head, 0);
	const Json root = JsonReader({ reinterpret_cast<const char *>(head.data()) + 4, length }).read();

	Capture c;
	const int64_t version = whole(member(root, "version", meta), 1, 2, "Unsupported capture version");
	const Json *look = root.find("appearance");
	c.baked = version == 2;
	if (c.baked ? !look || look->type != Json::String || look->text != "baked" : look != nullptr)
		fail("Unsupported capture appearance");
	const int roles = c.baked ? 2 : 3;

	size_t cursor = 4 + length;
	for (const Json &image : list(member(root, "images", meta), 0, meta)) {
		const char *why = "Invalid capture image";
		static constexpr std::pair<const char *, Mime> kinds[] = { { "image/png", Mime::Png }, { "image/jpeg", Mime::Jpeg },
			{ "image/webp", Mime::Webp }, { "image/avif", Mime::Avif }, { "image/ktx2", Mime::Ktx2 } };
		const std::string &name = member(image, "mime", why).text;
		const auto kind = std::find_if(std::begin(kinds), std::end(kinds), [&](const auto &k) { return name == k.first; });
		const size_t size = size_t(whole(member(image, "bytes", why), 1, int64_t(1) << 40, why));
		if (kind == std::end(kinds) || cursor > total || size > total - cursor)
			fail(why);
		c.images.push_back({ kind->second, cursor, cursor + size });
		cursor += size;
	}
	if (cursor != total)
		fail("Unexpected capture payload");

	std::vector<bool> used(c.images.size());
	size_t uses = 0;
	for (const Json &page : list(member(root, "pages", meta), 0, meta)) {
		const char *why = "Invalid capture page";
		Page p{};
		p.size = int(whole(member(page, "size", why), 1, kMaxTexture / roles, why));
		p.emission = boolean(member(page, "emission", why), why);
		if (c.baked && p.emission)
			fail(why);
		const auto &indices = list(member(page, "images", why), roles, why);
		for (int i = 0; i < roles; ++i) {
			p.images[i] = int(whole(indices[i], 0, int64_t(c.images.size()) - 1, why));
			if (used[p.images[i]])
				fail(why);
			used[p.images[i]] = true;
			++uses;
		}
		c.pages.push_back(p);
	}
	if (uses != c.images.size())
		fail("Invalid capture images");

	for (const Json &batch : list(member(root, "batches", meta), 0, meta)) {
		const char *why = "Invalid capture batch";
		Batch b;
		b.page = int(whole(member(batch, "page", why), 0, int64_t(c.pages.size()) - 1, why));
		b.blend = boolean(member(batch, "blend", why), why);
		b.cutoff = float(real(member(batch, "cutoff", why), why));
		if (!(b.cutoff > 0) || !(b.cutoff < 1))
			fail(why);
		const auto &boxes = list(member(batch, "boxes", why), 0, why);
		if (boxes.size() > size_t(kMaxTexture))
			fail(why);
		for (const Json &v : boxes)
			b.boxes.push_back(box(v, c.pages[b.page].size));
		c.batches.push_back(std::move(b));
	}

	if (const Json *display = root.find("display")) {
		const char *why = "Invalid display metadata";
		c.width = int(whole(member(*display, "width", why), 1, kMaxTexture, why));
		c.height = int(whole(member(*display, "height", why), 1, kMaxTexture, why));
		if (const Json *support = display->find("support")) {
			const auto &n = list(*support, 0, why);
			if (n.size() % 3 || n.size() > 294)
				fail(why);
			for (size_t i = 0; i < n.size(); i += 3)
				c.support.push_back({ float(real(n[i], why)), float(real(n[i + 1], why)), float(real(n[i + 2], why)) });
		}
	}
	return c;
}

struct NewImage {
	size_t bytes;
	const char *mime;
};

// The metadata, with its length in front, for the same capture with other images.
inline std::vector<uint8_t> with_images(Bytes head, const std::vector<NewImage> &images) {
	const std::string_view text(reinterpret_cast<const char *>(head.data()) + 4, le32(head, 0));
	const Json root = JsonReader(text).read();
	const Json &old = detail::member(root, "images", "Invalid capture metadata");
	std::string list = "[";
	for (const NewImage &image : images)
		list += std::string(list.size() > 1 ? "," : "") + "{\"bytes\":" + std::to_string(image.bytes) + ",\"mime\":\"" + image.mime + "\"}";
	const std::string json = std::string(text.substr(0, old.begin)) + list + "]" + std::string(text.substr(old.end));
	std::vector<uint8_t> out(4);
	for (int i = 0; i < 4; ++i)
		out[i] = uint8_t(json.size() >> 8 * i);
	out.insert(out.end(), json.begin(), json.end());
	return out;
}

inline const char *mime_name(Mime mime) {
	static constexpr const char *names[] = { "image/png", "image/jpeg", "image/webp", "image/avif", "image/ktx2" };
	return names[int(mime)];
}

// 36 corner positions of a box, wound clockwise seen from outside, which is Godot's front face. A mirrored basis swaps the winding back.
inline std::array<Vec3, 36> carrier(const Box &box) {
	static constexpr int corner[6][2] = { { -1, -1 }, { 1, 1 }, { 1, -1 }, { -1, -1 }, { -1, 1 }, { 1, 1 } };
	const bool mirrored = box.determinant() < 0;
	std::array<Vec3, 36> out;
	for (int face = 0; face < 6; ++face) {
		const int axis = face / 2;
		const float s = face % 2 ? -1.0f : 1.0f;
		const Vec3 n{ axis == 0 ? s : 0, axis == 1 ? s : 0, axis == 2 ? s : 0 };
		const Vec3 r = axis == 0 ? Vec3{ 0, 0, -s } : axis == 1 ? Vec3{ 1, 0, 0 } : Vec3{ s, 0, 0 };
		const Vec3 u = axis == 1 ? Vec3{ 0, 0, -s } : Vec3{ 0, 1, 0 };
		for (int k = 0; k < 6; ++k) {
			const int *q = corner[mirrored ? (k / 3) * 3 + (3 - k % 3) % 3 : k];
			out[face * 6 + k] = box.corner({ n[0] + r[0] * q[0] + u[0] * q[1], n[1] + r[1] * q[0] + u[1] * q[1], n[2] + r[2] * q[0] + u[2] * q[1] });
		}
	}
	return out;
}

struct Fit {
	Vec3 center;
	float distance;
};

// Upstream's boundsFrame: the bounding sphere of the captured surface, fitted to the tighter field of view.
inline Fit fit_bounds(const std::vector<Vec3> &points, double aspect, double fov_degrees, double padding) {
	if (points.empty())
		fail("Capture has no surface bounds");
	if (!(aspect > 0) || !std::isfinite(aspect) || !(fov_degrees >= 10 && fov_degrees <= 100) || !(padding >= 1 && padding <= 3))
		fail("Invalid bounds framing");
	Vec3 low = points[0], high = points[0];
	for (const Vec3 &p : points)
		for (int i = 0; i < 3; ++i) {
			low[i] = std::min(low[i], p[i]);
			high[i] = std::max(high[i], p[i]);
		}
	double square = 0;
	Fit fit;
	for (int i = 0; i < 3; ++i) {
		square += double(high[i] - low[i]) * (high[i] - low[i]);
		fit.center[i] = (low[i] + high[i]) / 2;
	}
	if (!(square > 0))
		fail("Capture has empty surface bounds");
	const double vertical = fov_degrees * M_PI / 360, horizontal = std::atan(std::tan(vertical) * aspect);
	fit.distance = float(std::sqrt(square) / 2 / std::sin(std::min(vertical, horizontal)) * padding);
	return fit;
}

} // namespace impostor
