extends SceneTree

# Renders captures at upstream's saved cameras and scores them against upstream's renders of the source models.
# Arguments: <impostor.elf> <image-3d checkout> <output directory> <model,model,...> [--stride=n]
# "+xuastc" behind a model takes its published Basis Universal capture and not the lossless one.

const FOCAL := 2.41421356

var viewport: SubViewport
var camera: Camera3D

func fail(why: String) -> void:
	print("RESULT: FAIL ", why)
	quit(1)

func pose(yaw: float, pitch: float, distance: float) -> void:
	camera.position = Vector3(sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch)) * distance
	camera.look_at(Vector3.ZERO)

func score(got: Image, want: Image) -> Dictionary:
	got.convert(Image.FORMAT_RGBA8)
	want.convert(Image.FORMAT_RGBA8)
	var a := got.get_data()
	var b := want.get_data()
	var both := 0
	var either := 0
	var square := 0
	for at in range(0, a.size(), 4):
		var x := a[at + 3] > 127
		var y := b[at + 3] > 127
		if x or y:
			either += 1
			if x and y:
				both += 1
				for k in 3:
					var e := a[at + k] - b[at + k]
					square += e * e
	return {"iou": float(both) / maxi(either, 1), "psnr": 0.0 if both == 0 else 20.0 * log(255.0 / sqrt(maxf(float(square) / maxi(both * 3, 1), 1e-9))) / log(10.0)}

func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	var stride := 1
	for arg in args:
		if arg.begins_with("--stride="):
			stride = int(arg.trim_prefix("--stride="))
	var quality := args[1].path_join("tests/fixtures/quality")
	var catalog: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(quality.path_join("catalog.json")))
	viewport = SubViewport.new()
	viewport.size = Vector2i(512, 512)
	viewport.transparent_bg = true
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	camera = Camera3D.new()
	camera.fov = rad_to_deg(2.0 * atan(1.0 / FOCAL))
	camera.near = 0.01
	camera.far = 100.0
	viewport.add_child(camera)
	var node := Node3D.new()
	node.set_script(load(args[0]))
	viewport.add_child(node)
	await process_frame
	var bad := 0
	for model in args[3].split(","):
		var entry: Dictionary = catalog[model.trim_suffix("+xuastc")]
		var path := quality.path_join(entry.losslessBaked)
		if model.ends_with("+xuastc"):
			path = args[1].path_join("demo/public/%s-i3d/baked-xuastc.i3d" % model.trim_suffix("+xuastc"))
		var from := Time.get_ticks_msec()
		var why = node.call("load_capture", FileAccess.get_file_as_bytes(path))
		if why != "":
			return fail("%s: %s" % [model, why])
		var loaded := Time.get_ticks_msec() - from
		# The engine compiles a new material's pipeline in the background and leaves it out of the picture until then.
		var waited := 0
		pose(0.0, 0.15, 4.0)
		while waited < 600 and viewport.get_texture().get_image().is_invisible():
			await process_frame
			waited += 1
		var worst := 1.0
		var psnr := 0.0
		var views := 0
		for i in range(0, entry.views.size(), stride):
			pose(entry.views[i][0], entry.views[i][1], 4.0)
			await process_frame
			await RenderingServer.frame_post_draw
			await process_frame
			await RenderingServer.frame_post_draw
			var got := viewport.get_texture().get_image()
			var want := Image.load_from_file(quality.path_join(entry.referencePrefix + "%d.png" % i))
			if i == 0:
				got.save_png(args[2].path_join(model + ".png"))
			var s := score(got, want)
			worst = minf(worst, s.iou)
			psnr += s.psnr
			views += 1
		psnr /= views
		var want: Dictionary = entry.sourceQuality
		# Upstream's own tolerances, tests/source-quality-baseline.json.
		var pass_: bool = worst >= want.minIoU - 0.003 and psnr >= want.meanPsnr - 1.0
		bad += 0 if pass_ else 1
		print("%s %s: worst IoU %.4f (upstream %.4f), mean PSNR %.2f dB (upstream %.2f), %d views, loaded in %d ms" % ["ok  " if pass_ else "FAIL", model, worst, want.minIoU, psnr, want.meanPsnr, views, loaded])
	print("RESULT: ", "PASS" if bad == 0 else "FAIL %d models" % bad)
	quit(0 if bad == 0 else 1)
