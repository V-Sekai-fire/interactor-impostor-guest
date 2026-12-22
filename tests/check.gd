extends SceneTree

# What the guest builds and what it refuses. Arguments: <impostor.elf> [--captures=<image-3d checkout>] [--plant]

const Sphere := preload("res://sphere.gd")

var checks := 0
var failures := 0

func ok(cond: bool, what: String) -> void:
	checks += 1
	if not cond:
		failures += 1
		print("FAIL ", what)

func attach(node: Node, elf) -> Node:
	node.set_script(elf)
	root.add_child(node)
	return node

func maps(node: Node) -> Array:
	var material := (node.get_node("Impostor/Opaque") as MeshInstance3D).mesh.surface_get_material(0) as ShaderMaterial
	var out := []
	for name in ["color_map", "geometry_map", "shading_map", "boxes"]:
		var texture = material.get_shader_parameter(name)
		if texture:
			var image: Image = texture.get_image()
			if name != "boxes" and not image.is_compressed():
				image.convert(Image.FORMAT_R8 if name == "shading_map" else Image.FORMAT_RGB8)
			out.append(image.get_data())
	return out

func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	var elf = load(args[0])
	var node := attach(Node3D.new(), elf) as Node3D
	var plain := attach(Node.new(), elf)
	await process_frame
	ok(node.call("abi_version") == 1, "abi_version is 1")

	var good := Sphere.capture()
	var why = node.call("load_capture", good)
	ok(why is String and why == "", "a good capture loads, got '%s'" % why)
	var opaque := node.get_node_or_null("Impostor/Opaque") as MeshInstance3D
	ok(opaque != null and node.get_child_count() == 1 and node.get_node("Impostor").get_child_count() == 1, "an opaque capture is one mesh")
	if opaque:
		ok(opaque.mesh.get_surface_count() == 1 and opaque.mesh.surface_get_array_len(0) == 36, "one box is twelve triangles")
		var grown := AABB(Sphere.CENTER - Vector3.ONE * Sphere.RADIUS, Vector3.ONE * Sphere.RADIUS * 2.0)
		# --plant asks for more than the box can hold: the run must then fail, which proves the comparison can.
		ok(opaque.mesh.get_aabb().encloses(grown.grow(1.0 if "--plant" in args else 0.0)), "the box encloses the sphere, %s" % opaque.mesh.get_aabb())
		var material := opaque.mesh.surface_get_material(0) as ShaderMaterial
		ok(material.get_shader_parameter("shading_map").get_width() == 1488 and material.get_shader_parameter("boxes").get_width() == 14, "the material holds its maps")
	var fit: Dictionary = node.call("fit_camera", 1.0, 60.0, 1.0)
	ok(fit.error == "" and fit.center.distance_to(Sphere.CENTER) < 1e-5 and absf(fit.distance - Sphere.RADIUS * sqrt(3.0) * 2.0) < 1e-4, "the camera fits the support points, %s" % fit)
	ok(node.call("fit_camera", 1.0, 5.0, 1.0).error == "Invalid bounds framing", "a field of view of 5 degrees is refused")

	ok(node.call("load_capture", good) == "" and node.get_child_count() == 1, "loading again replaces the capture")
	var kept := node.get_node("Impostor")
	var made := Sphere.parts()
	var rows := [["an empty file", PackedByteArray(), "Not an Image 3D file"], ["a cut file", good.slice(0, good.size() / 2), "The capture's gzip stream does not inflate"]]
	for row in [["images", 1, "mime", "image/ktx2", "Invalid capture image"], ["images", 0, "mime", "image/ktx2", "Invalid XUASTC image"], ["images", 0, "mime", "image/webp", "A capture image does not decode"], ["images", 0, "mime", "image/avif", "Invalid AVIF image"], ["pages", 0, "size", 440, "Invalid capture box"]]:
		var meta: Dictionary = made[0].duplicate(true)
		meta[row[0]][row[1]][row[2]] = row[3]
		rows.append(["%s = %s" % [row[2], row[3]], Sphere.pack(meta, made[1]), row[4]])
	var smaller: Dictionary = made[0].duplicate(true)
	smaller.pages[0].size = 600
	rows.append(["a page size that its images do not have", Sphere.pack(smaller, made[1]), "Invalid capture image dimensions"])
	for row in rows:
		var got = node.call("load_capture", row[1])
		ok(got == row[2], "%s: wanted '%s', got '%s'" % [row[0], row[2], got])
		ok(node.get_node_or_null("Impostor") == kept, "%s leaves the shown capture" % row[0])
	ok(plain.call("load_capture", good) == "The node is not a Node3D" and plain.get_child_count() == 0, "a plain Node is refused")

	var info: Dictionary = node.call("capture_info", good)
	ok(info == {"error": "", "baked": false, "width": 60, "height": 40, "pages": 1, "atlas_size": 496, "opaque_boxes": 1, "blended_boxes": 0}, "capture_info, %s" % info)
	var poster := Image.create_empty(60, 40, false, Image.FORMAT_RGBA8)
	poster.fill_rect(Rect2i(10, 10, 30, 20), Color.RED)
	var packed: Dictionary = node.call("package_webp", good, poster)
	ok(packed.error == "", "package_webp, %s" % packed.error)
	if packed.error == "":
		var shown := Image.new()
		ok(shown.load_webp_from_buffer(packed.file) == OK and shown.get_size() == Vector2i(60, 40), "a WebP reader opens the package as its poster")
		ok(shown.get_pixel(20, 20).r > 0.9 and shown.get_pixel(2, 2).a == 0.0, "the poster keeps its picture and its transparency")
		ok(node.call("load_capture", packed.file) == "", "the package loads as a capture")
	poster.resize(30, 20)
	ok(node.call("package_webp", good, poster).error == "The poster must have the capture's width and height", "a poster of another size is refused")

	ok(node.call("load_capture", Sphere.capture(true, 0.5)) == "" and node.get_node("Impostor").get_child_count() == 1 and node.has_node("Impostor/Blend0"), "a blended box is an instance of its own")
	node.call("clear_capture")
	ok(node.get_child_count() == 0 and node.call("fit_camera", 1.0, 60.0, 1.0).error == "Capture has no surface bounds", "clear_capture removes the capture")

	var same: Dictionary = node.call("resave_lossless", good)
	ok(same.error == "" and same.file == good, "a capture without AVIF is resaved unchanged")
	ok(node.call("resave_lossless", good.slice(0, 90)).error == "The capture's gzip stream does not inflate", "a cut capture is not resaved")
	for arg in args:
		if arg.begins_with("--captures="):
			var base := arg.trim_prefix("--captures=").path_join("demo/public")
			for row in [["chess-512", 5, 16, "live.webp"], ["owl-512", 8, 0, "live.webp"], ["owl-512", 8, 0, "live-xuastc.webp"], ["owl-512", 8, 0, "baked-xuastc.webp"], ["owl-1024", 8, 0, "baked-xuastc.webp"], ["knight-1024", 7, 2, "live.webp"], ["island-tree-512", 6, 4, "live.webp"]]:
				var bytes := FileAccess.get_file_as_bytes(base.path_join(row[0] + "-i3d/" + row[3]))
				if row[0] == "knight-1024":
					why = node.call("load_capture", bytes)
					ok(why == "This capture needs more sandbox memory: set memory_max to 64", "%s asks for memory, got '%s'" % [row[0], why])
					node.memory_max = 64
				var from := Time.get_ticks_msec()
				why = node.call("load_capture", bytes)
				var took := Time.get_ticks_msec() - from
				info = node.call("capture_info", bytes)
				ok(why is String and why == "" and info.opaque_boxes == row[1] and info.blended_boxes == row[2] and node.get_node("Impostor").get_child_count() == 1 + row[2], "%s loads, got '%s', %s" % [row[0], why, info])
				var maps := (node.get_node("Impostor/Opaque") as MeshInstance3D).mesh.surface_get_material(0) as ShaderMaterial
				var format: int = maps.get_shader_parameter("color_map").get_format()
				print("%s %s: %d KB loaded in %d ms, colour format %d" % [row[0], row[3], bytes.size() / 1024, took, format])
			node.memory_max = 64
			for name in ["owl-512-i3d/live-xuastc.webp", "owl-512-i3d/live.i3d", "owl-512-i3d/baked.webp", "knight-1024-i3d/live-xuastc.webp"]:
				var before := FileAccess.get_file_as_bytes(base.path_join(name))
				var saved: Dictionary = node.call("resave_lossless", before)
				ok(saved.error == "", "%s is resaved, got '%s'" % [name, saved.error])
				if saved.error != "":
					continue
				why = node.call("load_capture", before)
				var old := maps(node)
				var from := Time.get_ticks_msec()
				var again = node.call("load_capture", saved.file)
				var took := Time.get_ticks_msec() - from
				ok(why == "" and again == "" and old.size() >= 3 and maps(node) == old, "%s shows the same pixels after resaving" % name)
				ok(node.call("resave_lossless", saved.file).file == saved.file, "%s has no AVIF left" % name)
				print("%s: %d KB, resaved %d KB, loads in %d ms" % [name, before.size() / 1024, saved.file.size() / 1024, took])
	node.free()
	plain.free()
	print("RESULT: ", "PASS %d checks" % checks if failures == 0 else "FAIL %d of %d checks" % [failures, checks])
	quit(0 if failures == 0 else 1)
