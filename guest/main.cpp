#include <api.hpp>

#include "../src/avif.hpp"
#include "../src/xuastc.hpp"

#include <bit>
#include <string>
#include <vector>

using namespace impostor;
using ByteArray = PackedArray<uint8_t>;

EMBED_BINARY(surface_shader, "surface.gdshader")

static constexpr int64_t kAbiVersion = 1;
static constexpr int64_t kGzip = 3;
static constexpr int64_t kMaxInflated = int64_t(256) << 20;
static constexpr int kArrayMax = 13, kArrayVertex = 0, kArrayUv = 4, kTriangles = 3;
static constexpr int kFormatL8 = 0, kFormatR8 = 2, kFormatRgb8 = 4, kFormatRgba8 = 5, kFormatRgbaf = 11, kFormatBc7 = 22, kFormatAstc4x4 = 35;
static constexpr double kPosterQuality = 0.85;
static constexpr double kAvifBytesPerPixel = 4.0, kXuastcBytesPerPixel = 5.0, kSpareMiB = 3.0;
static constexpr const char *kBody = "Impostor";
static constexpr const char *kSupport = "impostor_support";

struct Loaded {
	ByteArray raw;
	std::vector<uint8_t> head;
	Capture capture;
};

static Loaded open_capture(const ByteArray &file) {
	const std::vector<uint8_t> bytes = file.fetch();
	const Range gzip = gzip_range(bytes);
	const ByteArray packed = file("slice", int64_t(gzip.begin), int64_t(gzip.end)).as_byte_array();
	const ByteArray raw = packed("decompress_dynamic", kMaxInflated, kGzip).as_byte_array();
	const size_t total = raw.size();
	if (total < 4)
		fail("The capture's gzip stream does not inflate");
	const std::vector<uint8_t> size = raw("slice", int64_t(0), int64_t(4)).as_byte_array().fetch();
	const uint64_t head = uint64_t(le32(size, 0)) + 4;
	if (head > total)
		fail("Invalid capture metadata");
	const std::vector<uint8_t> meta = raw("slice", int64_t(0), int64_t(head)).as_byte_array().fetch();
	Capture capture = read_capture(meta, total);
	return { raw, meta, std::move(capture) };
}

// The heap is four fifths of memory_max. Past it an allocation ends the call, so ask for the memory before decoding.
static void require_memory(int width, int height, double bytes_per_pixel) {
	const double need = double(width) * height * bytes_per_pixel / 1048576 + kSpareMiB;
	const Variant limit = get_node<Node>(".").get("memory_max");
	if (limit.get_type() == Variant::INT && double(int64_t(limit)) * 0.8 < need)
		throw std::runtime_error("This capture needs more sandbox memory: set memory_max to " + std::to_string(std::bit_ceil(unsigned(need / 0.8) + 1)));
}

static Blocks gpu_blocks() {
	const Object server("RenderingServer");
	if (bool(server.call("has_os_feature", "bptc")))
		return Blocks::Bc7;
	return bool(server.call("has_os_feature", "astc")) ? Blocks::Astc4x4 : Blocks::Rgba8;
}

enum Role { kColor, kGeometry, kShading };

static Object image_of(const Loaded &from, int index, int width, int height, Role role) {
	const bool red_only = role == kShading;
	const Payload &payload = from.capture.images[index];
	const ByteArray bytes = from.raw("slice", int64_t(payload.begin), int64_t(payload.end)).as_byte_array();
	Object image = ClassDB::instantiate("Image");
	if (payload.mime == Mime::Ktx2) {
		// Depth and material are data: the format allows a block codec for colour only.
		if (role != kColor)
			fail("Invalid capture image");
		require_memory(width, height, kXuastcBytesPerPixel);
		const Texture texture = transcode_xuastc(bytes.fetch(), gpu_blocks());
		const int format = texture.layout == Blocks::Bc7 ? kFormatBc7 : texture.layout == Blocks::Astc4x4 ? kFormatAstc4x4 : kFormatRgba8;
		image.voidcall("set_data", texture.width, texture.height, false, format, Variant(ByteArray(texture.data)));
	} else if (payload.mime == Mime::Avif) {
		require_memory(width, height, kAvifBytesPerPixel + (red_only ? 1 : 3));
		const Pixels pixels = decode_avif(bytes.fetch(), red_only);
		image.voidcall("set_data", pixels.width, pixels.height, false, red_only ? kFormatR8 : kFormatRgb8, Variant(ByteArray(pixels.data)));
	} else {
		const char *method = payload.mime == Mime::Png ? "load_png_from_buffer" : payload.mime == Mime::Jpeg ? "load_jpg_from_buffer" : "load_webp_from_buffer";
		if (int64_t(image.call(method, Variant(bytes))) != 0)
			fail("A capture image does not decode");
		if (red_only)
			image.voidcall("convert", kFormatR8);
	}
	if (int64_t(image.call("get_width")) != width || int64_t(image.call("get_height")) != height)
		fail("Invalid capture image dimensions");
	return image;
}

static Object texture_of(const Object &image) {
	Object texture = ClassDB::instantiate("ImageTexture");
	texture.voidcall("set_image", image);
	return texture;
}

static Object shader_of(bool baked, bool blend) {
	Object shader = ClassDB::instantiate("Shader");
	std::string code = "shader_type spatial;\n";
	code += baked ? "#define BAKED\n" : "";
	code += blend ? "#define BLEND\n" : "";
	shader.voidcall("set_code", code.append(surface_shader, surface_shader_size));
	return shader;
}

// One row for every box of the capture.
static Object box_texture(const Capture &capture) {
	std::vector<float> rows;
	for (const Batch &batch : capture.batches)
		for (const Box &box : batch.boxes) {
			rows.resize(rows.size() + kBoxTexels * 4);
			box.texels(&rows[rows.size() - kBoxTexels * 4]);
		}
	const size_t count = rows.size() / (kBoxTexels * 4);
	if (count > size_t(kMaxTexture))
		fail("The capture has too many boxes");
	Object image = ClassDB::instantiate("Image");
	const ByteArray bytes(reinterpret_cast<const uint8_t *>(rows.data()), rows.size() * sizeof(float));
	image.voidcall("set_data", kBoxTexels, int64_t(count), false, kFormatRgbaf, Variant(bytes));
	return texture_of(image);
}

// A call may hold 100 host references by default, so every surface goes through the same three arrays.
struct SurfaceWriter {
	Array arrays = Array::Create(kArrayMax);
	PackedVector3Array positions{ std::vector<Vector3>(1) };
	PackedVector2Array ids{ std::vector<Vector2>(1) };

	// The vertices are in capture space; UV.x is the box's row in the box texture.
	void add(Object &mesh, std::span<const Box> boxes, size_t row, const Object &material) {
		std::vector<Vector3> points;
		std::vector<Vector2> rows;
		for (const Box &box : boxes) {
			for (const Vec3 &p : carrier(box)) {
				points.push_back(Vector3(p[0], p[1], p[2]));
				rows.push_back(Vector2(real_t(row), 0));
			}
			++row;
		}
		positions.store(points);
		ids.store(rows);
		arrays[kArrayVertex] = Variant(positions);
		arrays[kArrayUv] = Variant(ids);
		mesh.voidcall("add_surface_from_arrays", kTriangles, arrays);
		mesh.voidcall("surface_set_material", int64_t(mesh.call("get_surface_count")) - 1, material);
	}
};

static Node mesh_node(const std::string &name, const Object &mesh) {
	Node node(ClassDB::instantiate("MeshInstance3D", name));
	node.voidcall("set_mesh", mesh);
	return node;
}

static Node build(const Loaded &from) {
	const Capture &capture = from.capture;
	std::vector<std::array<Object, 3>> maps;
	for (const Page &page : capture.pages) {
		const int n = page.size;
		std::array<Object, 3> textures{ Object(uint64_t(0)), Object(uint64_t(0)), Object(uint64_t(0)) };
		textures[0] = texture_of(image_of(from, page.images[0], n * (page.emission ? 2 : 1), n, kColor));
		textures[1] = texture_of(image_of(from, page.images[1], n * 2, n, kGeometry));
		if (!capture.baked)
			textures[2] = texture_of(image_of(from, page.images[2], n * 3, n * 2, kShading));
		maps.push_back(textures);
	}

	const Object boxes = box_texture(capture);
	struct Material {
		int page;
		bool blend;
		float cutoff;
		Object object;
	};
	std::vector<Material> materials;
	auto material_of = [&](const Batch &batch) {
		const float cutoff = batch.blend ? 1.0f / 255.0f : batch.cutoff;
		for (const Material &m : materials)
			if (m.page == batch.page && m.blend == batch.blend && m.cutoff == cutoff)
				return m.object;
		Object material = ClassDB::instantiate("ShaderMaterial");
		material.voidcall("set_shader", shader_of(capture.baked, batch.blend));
		auto set = [&](const char *name, const Variant &value) { material.voidcall("set_shader_parameter", name, value); };
		set("boxes", boxes);
		set("color_map", maps[batch.page][0]);
		set("geometry_map", maps[batch.page][1]);
		if (!capture.baked)
			set("shading_map", maps[batch.page][2]);
		set("atlas_size", double(capture.pages[batch.page].size));
		set("cutoff", double(cutoff));
		set("emission", capture.pages[batch.page].emission);
		materials.push_back({ batch.page, batch.blend, cutoff, material });
		return material;
	};

	Object opaque_mesh = ClassDB::instantiate("ArrayMesh");
	std::vector<Node> blended;
	SurfaceWriter writer;
	size_t row = 0;
	for (const Batch &batch : capture.batches) {
		const Object material = material_of(batch);
		const std::span<const Box> all(batch.boxes);
		if (!batch.blend)
			writer.add(opaque_mesh, all, row, material);
		// The engine sorts transparent instances by distance, so each blended box is an instance of its own.
		for (size_t i = 0; batch.blend && i < all.size(); ++i) {
			Object mesh = ClassDB::instantiate("ArrayMesh");
			writer.add(mesh, all.subspan(i, 1), row + i, material);
			blended.push_back(mesh_node("Blend" + std::to_string(blended.size()), mesh));
		}
		row += all.size();
	}
	Node body(ClassDB::instantiate("Node3D", kBody));
	if (int64_t(opaque_mesh.call("get_surface_count")) > 0)
		body.add_child(mesh_node("Opaque", opaque_mesh));
	for (const Node &node : blended)
		body.add_child(node);
	return body;
}

static bool is_target(const Node3D &root) {
	return root.is_valid() && root.is_class("Node3D");
}

static void drop(Node3D &root) {
	if (bool(root.call("has_node", kBody))) {
		Node old = Object(root.call("get_node", kBody)).as_node();
		root.remove_child(old);
		old.queue_free();
	}
	if (bool(root.call("has_meta", kSupport)))
		root.voidcall("remove_meta", kSupport);
}

static Variant abi_version() {
	return Variant(kAbiVersion);
}

static Variant load_capture(ByteArray file) {
	try {
		Node3D root = get_node<Node3D>(".");
		if (!is_target(root))
			fail("The node is not a Node3D");
		const Loaded loaded = open_capture(file);
		const Node body = build(loaded);
		drop(root);
		root.add_child(body);
		std::vector<Vector3> support;
		for (const Vec3 &p : loaded.capture.support)
			support.push_back(Vector3(p[0], p[1], p[2]));
		root.voidcall("set_meta", kSupport, Variant(PackedVector3Array(support)));
		return Variant("");
	} catch (const std::exception &e) {
		return Variant(std::string(e.what()));
	}
}

static Variant clear_capture() {
	Node3D root = get_node<Node3D>(".");
	if (is_target(root))
		drop(root);
	return Nil;
}

static Variant capture_info(ByteArray file) {
	Dictionary out = Dictionary::Create();
	try {
		const Capture capture = open_capture(file).capture;
		int64_t opaque = 0, blended = 0;
		for (const Batch &batch : capture.batches)
			(batch.blend ? blended : opaque) += int64_t(batch.boxes.size());
		out["error"] = "";
		out["baked"] = capture.baked;
		out["width"] = capture.width;
		out["height"] = capture.height;
		out["pages"] = int64_t(capture.pages.size());
		out["atlas_size"] = capture.pages[0].size;
		out["opaque_boxes"] = opaque;
		out["blended_boxes"] = blended;
	} catch (const std::exception &e) {
		out["error"] = std::string(e.what());
	}
	return Variant(out);
}

static Variant package_webp(ByteArray file, Object image) {
	Dictionary out = Dictionary::Create();
	try {
		const Capture capture = open_capture(file).capture;
		const std::vector<uint8_t> bytes = file.fetch();
		const Range gzip = gzip_range(bytes);
		if (!image.is_valid() || !image.is_class("Image"))
			fail("The poster is not an Image");
		const int width = int(int64_t(image.call("get_width"))), height = int(int64_t(image.call("get_height")));
		if (width < 1 || height < 1 || (capture.width && (width != capture.width || height != capture.height)))
			fail("The poster must have the capture's width and height");
		const bool alpha = int64_t(image.call("detect_alpha")) != 0;
		const std::vector<uint8_t> webp = image.call("save_webp_to_buffer", true, kPosterQuality).as_byte_array().fetch();
		const std::vector<uint8_t> packed = pack_webp(webp, width, height, alpha, Bytes(bytes).subspan(gzip.begin - 4, gzip.end - gzip.begin + 4));
		out["error"] = "";
		out["file"] = Variant(ByteArray(packed));
	} catch (const std::exception &e) {
		out["error"] = std::string(e.what());
	}
	return Variant(out);
}

static Variant resave_lossless(ByteArray file) {
	Dictionary out = Dictionary::Create();
	try {
		const Loaded loaded = open_capture(file);
		const Capture &capture = loaded.capture;
		std::vector<ByteArray> payloads;
		std::vector<NewImage> images;
		for (const Payload &payload : capture.images) {
			payloads.push_back(loaded.raw("slice", int64_t(payload.begin), int64_t(payload.end)).as_byte_array());
			images.push_back({ payload.end - payload.begin, mime_name(payload.mime) });
		}
		bool changed = false;
		for (const Page &page : capture.pages)
			for (int role = kColor; role <= (capture.baked ? kGeometry : kShading); ++role) {
				const int index = page.images[role], n = page.size;
				if (capture.images[index].mime != Mime::Avif)
					continue;
				Object image = role == kColor ? image_of(loaded, index, n * (page.emission ? 2 : 1), n, kColor) : image_of(loaded, index, n * (role == kShading ? 3 : 2), n * (role == kShading ? 2 : 1), Role(role));
				if (role == kShading) {
					// The format repeats a material value in red, green and blue. An L8 image is saved so; an R8 one would leave two channels black.
					const Variant values = image.call("get_data");
					image.voidcall("set_data", n * 3, n * 2, false, kFormatL8, values);
				}
				payloads[index] = image.call("save_webp_to_buffer", false).as_byte_array();
				images[index] = { payloads[index].size(), mime_name(Mime::Webp) };
				if (!images[index].bytes)
					fail("The engine did not save a WebP");
				changed = true;
			}
		out["error"] = "";
		out["file"] = Variant(file);
		if (changed) {
			std::vector<uint8_t> raw = with_images(loaded.head, images);
			for (const ByteArray &payload : payloads) {
				const std::vector<uint8_t> part = payload.fetch();
				raw.insert(raw.end(), part.begin(), part.end());
			}
			const std::vector<uint8_t> packed = ByteArray(raw)("compress", kGzip).as_byte_array().fetch();
			std::vector<uint8_t>().swap(raw);
			std::vector<uint8_t> i3d{ 'I', '3', 'D', '1' };
			i3d.insert(i3d.end(), packed.begin(), packed.end());
			out["file"] = Variant(ByteArray(swap_capture(file.fetch(), i3d)));
		}
	} catch (const std::exception &e) {
		out["error"] = std::string(e.what());
	}
	return Variant(out);
}

static Variant fit_camera(double aspect, double fov_degrees, double padding) {
	Dictionary out = Dictionary::Create();
	try {
		Node3D root = get_node<Node3D>(".");
		std::vector<Vec3> support;
		if (is_target(root) && bool(root.call("has_meta", kSupport)))
			for (const Vector3 &p : root.call("get_meta", kSupport).as_vector3_array().fetch())
				support.push_back({ float(p.x), float(p.y), float(p.z) });
		const Fit fit = fit_bounds(support, aspect, fov_degrees, padding);
		out["error"] = "";
		out["center"] = Vector3(fit.center[0], fit.center[1], fit.center[2]);
		out["distance"] = double(fit.distance);
	} catch (const std::exception &e) {
		out["error"] = std::string(e.what());
	}
	return Variant(out);
}

int main() {
	ADD_API_FUNCTION(abi_version, "int", "", "The revision of this guest's exports");
	ADD_API_FUNCTION(load_capture, "String", "PackedByteArray file",
			"Show an Image 3D capture (.webp or .i3d) under this Node3D; returns an empty string, or why the file was refused, which leaves the node as it was");
	ADD_API_FUNCTION(clear_capture, "void", "", "Remove the shown capture");
	ADD_API_FUNCTION(capture_info, "Dictionary", "PackedByteArray file",
			"Check a capture without showing it: error, baked, width, height, pages, atlas_size, opaque_boxes, blended_boxes");
	ADD_API_FUNCTION(package_webp, "Dictionary", "PackedByteArray file, Image poster",
			"Put a capture behind an ordinary picture of it: error, and the .webp file, which any image viewer shows as the poster");
	ADD_API_FUNCTION(resave_lossless, "Dictionary", "PackedByteArray file",
			"Save a capture's AVIF pictures as lossless WebP, once, so that it loads fast from then on: error, and the file");
	ADD_API_FUNCTION(fit_camera, "Dictionary", "float aspect, float fov_degrees, float padding",
			"For the shown capture: error, and the center and distance at which a camera sees all of it");
	fast_exit();
}
