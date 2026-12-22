extends SceneTree

# A ColorChecker Classic as a capture, scored patch by patch in OKLab: the distance is the length of the difference, and
# about 0.02 is the smallest one people see. Arguments: <impostor.elf> <tests/data> <output directory>

const Sphere := preload("res://sphere.gd")
const PATCHES := [
	[115, 82, 68], [194, 150, 130], [98, 122, 157], [87, 108, 67], [133, 128, 177], [103, 189, 170],
	[214, 126, 44], [80, 91, 166], [193, 90, 99], [94, 60, 108], [157, 188, 64], [224, 163, 46],
	[56, 61, 150], [70, 148, 73], [175, 54, 60], [231, 199, 31], [187, 86, 149], [8, 133, 161],
	[243, 243, 242], [200, 200, 200], [160, 160, 160], [122, 122, 121], [85, 85, 85], [52, 52, 52],
]
const NAMES := ["dark skin", "light skin", "blue sky", "foliage", "blue flower", "bluish green", "orange", "purplish blue", "moderate red", "purple", "yellow green", "orange yellow",
	"blue", "green", "red", "yellow", "magenta", "cyan", "white", "neutral 8", "neutral 6.5", "neutral 5", "neutral 3.5", "black"]
const ATLAS := 256
const SIZE := 512

var viewport: SubViewport

static func oklab(srgb: Color) -> Vector3:
	var c := srgb.srgb_to_linear()
	var l := pow(0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b, 1.0 / 3.0)
	var m := pow(0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b, 1.0 / 3.0)
	var s := pow(0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b, 1.0 / 3.0)
	return Vector3(0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s, 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s)

static func atlas() -> Image:
	var image := Image.create_empty(ATLAS, ATLAS, false, Image.FORMAT_RGB8)
	for i in 24:
		var p: Array = PATCHES[i]
		image.fill_rect(Rect2i(2 + i % 6 * 30, 2 + (3 - i / 6) * 30, 30, 30), Color8(p[0], p[1], p[2]))
	return image

static func capture(color: PackedByteArray, mime: String, baked: bool) -> PackedByteArray:
	var geometry := Image.create_empty(ATLAS * 2, ATLAS, false, Image.FORMAT_RGB8)
	geometry.fill_rect(Rect2i(2, 2, 180, 120), Color8(128, 0, 255))
	geometry.fill_rect(Rect2i(ATLAS + 2, 2, 180, 120), Color8(255, 0, 0))
	var payloads := [color, geometry.save_png_to_buffer()]
	var images := [{"bytes": color.size(), "mime": mime}, {"bytes": payloads[1].size(), "mime": "image/png"}]
	if not baked:
		var shading := Image.create_empty(ATLAS * 3, ATLAS * 2, false, Image.FORMAT_RGB8)
		var planes := [128, 128, 255, 255, 0]
		for i in 5:
			shading.fill_rect(Rect2i(i % 3 * ATLAS, i / 3 * ATLAS, ATLAS, ATLAS), Color8(planes[i], planes[i], planes[i]))
		payloads.append(shading.save_png_to_buffer())
		images.append({"bytes": payloads[2].size(), "mime": "image/png"})
	var empty := [200, 2, 8, 8]
	var meta := {
		"version": 2 if baked else 1,
		"pages": [{"size": ATLAS, "emission": false, "images": range(images.size())}],
		"batches": [{"page": 0, "blend": false, "cutoff": 0.5, "boxes": [{"c": [0, 0, 0], "a": [[1, 0, 0], [0, 1, 0], [0, 0, 1]], "h": [0.9, 0.6, 0.1], "v": [empty, empty, empty, empty, [2, 2, 180, 120], empty], "d": [0, 65535, 0, 65535, 0, 65535, 0, 65535, 32000, 33500, 0, 65535]}]}],
		"images": images,
	}
	if baked:
		meta["appearance"] = "baked"
	return Sphere.pack(meta, payloads)

func patches() -> Array:
	var image: Image
	for i in 600:
		await process_frame
		await RenderingServer.frame_post_draw
		image = viewport.get_texture().get_image()
		if i > 3 and image.get_pixel(SIZE / 2 - 100, SIZE / 2 - 60).get_luminance() > 0.0:
			break
	var out := []
	for i in 24:
		var at := Vector2(-0.75 + i % 6 * 0.3, 0.45 - i / 6 * 0.3)
		var x := roundi((at.x / 2.0 + 0.5) * SIZE)
		var y := roundi((0.5 - at.y / 2.0) * SIZE)
		var sum := Color(0, 0, 0)
		for dy in range(-8, 9):
			for dx in range(-8, 9):
				sum += image.get_pixel(x + dx, y + dy)
		out.append(sum / 289.0)
	return [out, image]

func _initialize() -> void:
	# Ottosson's OKLab of white and of the sRGB red primary.
	if oklab(Color.WHITE).distance_to(Vector3(1, 0, 0)) > 1e-4 or oklab(Color.RED).distance_to(Vector3(0.62796, 0.22486, 0.12585)) > 1e-4:
		print("RESULT: FAIL the OKLab conversion")
		quit(1)
		return
	var args := OS.get_cmdline_user_args()
	var method := RenderingServer.get_current_rendering_method()
	viewport = SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var world := WorldEnvironment.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color.BLACK
	viewport.add_child(world)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-30, 20, 0)
	viewport.add_child(sun)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 2.0
	camera.position.z = 2.0
	viewport.add_child(camera)
	var body := Node3D.new()
	body.set_script(load(args[0]))
	viewport.add_child(body)
	var card := MeshInstance3D.new()
	card.mesh = QuadMesh.new()
	card.mesh.size = Vector2(1.8, 1.2)
	card.material_override = StandardMaterial3D.new()
	card.material_override.texture_filter = BaseMaterial3D.TEXTURE_FILTER_NEAREST
	var face := atlas().get_region(Rect2i(2, 2, 180, 120))
	face.flip_y()
	card.material_override.albedo_texture = ImageTexture.create_from_image(face)
	viewport.add_child(card)
	await process_frame

	var chart := []
	for p in PATCHES:
		chart.append(Color8(p[0], p[1], p[2]))
	var lit: Array = (await patches())[0]
	card.hide()
	var png := atlas().save_png_to_buffer()
	var a601 := FileAccess.get_file_as_bytes(args[1].path_join("chart-601.avif"))
	var basis := FileAccess.get_file_as_bytes(args[1].path_join("chart.ktx2"))
	var a709 := FileAccess.get_file_as_bytes(args[1].path_join("chart-709.avif"))
	# One step of an 8-bit value moves the black patch by 0.0039, so 0.005 lets a rounding pass and nothing more.
	var bad := 0
	for row in [["baked, PNG", png, "image/png", true, chart, 0.005], ["baked, AVIF BT.601", a601, "image/avif", true, chart, 0.02], ["baked, AVIF BT.709", a709, "image/avif", true, chart, 0.02],
			["baked, XUASTC", basis, "image/ktx2", true, chart, 0.02], ["lit, PNG, against the engine's material", png, "image/png", false, lit, 0.005], ["lit, AVIF BT.601, against the engine's material", a601, "image/avif", false, lit, 0.02], ["lit, XUASTC, against the engine's material", basis, "image/ktx2", false, lit, 0.02]]:
		var why = body.call("load_capture", capture(row[1], row[2], row[3]))
		if why != "":
			print("FAIL ", row[0], ": ", why)
			bad += 1
			continue
		var got: Array = await patches()
		got[1].save_png(args[2].path_join("chart-%s-%s.png" % [method, row[0].replace(" ", "-").replace(",", "").replace("'", "")]))
		var worst := 0
		var far := 0.0
		var mean := 0.0
		for i in 24:
			var e := oklab(got[0][i]).distance_to(oklab(row[4][i]))
			mean += e / 24.0
			if e > far:
				far = e
				worst = i
		bad += 0 if far <= row[5] else 1
		print("%s %s %s: OKLab distance mean %.4f, worst %.4f (%s), limit %.3f" % ["ok  " if far <= row[5] else "FAIL", method, row[0], mean, far, NAMES[worst], row[5]])
	print("RESULT: ", "PASS" if bad == 0 else "FAIL %d charts" % bad)
	quit(0 if bad == 0 else 1)
