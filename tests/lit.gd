extends SceneTree

# A sphere capture must look like the engine's own sphere: shape, depth, normals, shading and shadows.
# Arguments: <impostor.elf> <output directory> [--plant]

const Sphere := preload("res://sphere.gd")
const SIZE := 512

var viewport: SubViewport

func add(node: Node3D, position: Vector3, rotation := Vector3.ZERO) -> Node3D:
	viewport.add_child(node)
	node.position = position
	node.rotation_degrees = rotation
	return node

func plate(size: Vector3) -> MeshInstance3D:
	var mesh := MeshInstance3D.new()
	mesh.mesh = BoxMesh.new()
	mesh.mesh.size = size
	return mesh

func shot() -> Image:
	for i in 3:
		await process_frame
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	image.convert(Image.FORMAT_RGB8)
	return image

func compare(a: Image, b: Image) -> Array:
	var x := a.get_data()
	var y := b.get_data()
	var square := 0
	var far := 0
	for i in x.size():
		var e := absi(x[i] - y[i])
		square += e * e
		far += 1 if e > 48 else 0
	return [20.0 * log(255.0 / sqrt(maxf(float(square) / x.size(), 1e-9))) / log(10.0), float(far) / x.size()]

func _initialize() -> void:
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
	world.environment.background_color = Color(0.1, 0.12, 0.15)
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	world.environment.ambient_light_color = Color.WHITE
	world.environment.ambient_light_energy = 0.15
	viewport.add_child(world)
	add(plate(Vector3(8, 0.1, 8)), Vector3(0, -1, 0))
	# The blade cuts through the sphere, so the drawn outline of the cut depends on the depth the shader writes.
	add(plate(Vector3(0.05, 1.8, 2.4)), Vector3(0.35, 0, 0.2))
	var sun := add(DirectionalLight3D.new(), Vector3.ZERO, Vector3(-50, 60, 0)) as DirectionalLight3D
	sun.shadow_enabled = true
	var spot := add(SpotLight3D.new(), Vector3(-2.5, 1.5, 2.5)) as SpotLight3D
	spot.spot_range = 10.0
	spot.light_energy = 6.0
	spot.shadow_enabled = true
	var camera := add(Camera3D.new(), Vector3.ZERO) as Camera3D
	await process_frame
	spot.look_at(Vector3.ZERO)

	var body := Node3D.new()
	body.set_script(load(args[0]))
	viewport.add_child(body)
	var real := MeshInstance3D.new()
	real.mesh = SphereMesh.new()
	real.mesh.radius = Sphere.RADIUS
	real.mesh.height = Sphere.RADIUS * 2.0
	real.mesh.radial_segments = 128
	real.mesh.rings = 64
	real.material_override = StandardMaterial3D.new()
	real.material_override.albedo_color = Sphere.ALBEDO
	real.material_override.roughness = Sphere.ROUGHNESS
	real.position = Sphere.CENTER
	var holder := Node3D.new()
	holder.add_child(real)
	viewport.add_child(holder)

	# Compatibility cannot shade the capture's surface with received shadows, so there the engine's sphere goes without them too.
	real.material_override.disable_receive_shadows = method == "gl_compatibility"
	var bad := 0
	for row in [["perspective", Vector3(1.5, 1.2, 2.6), false, Transform3D.IDENTITY, false], ["orthogonal", Vector3(1.5, 1.2, 2.6), true, Transform3D.IDENTITY, false],
			["stretched", Vector3(-1.2, 0.8, 2.8), false, Transform3D(Basis.from_euler(Vector3(0, 0.5, 0.3)).scaled(Vector3(1.2, 0.7, 1.0)), Vector3(0.1, 0.1, 0)), false],
			["glass", Vector3(1.5, 1.2, 2.6), false, Transform3D.IDENTITY, true]]:
		camera.position = row[1]
		camera.look_at(Vector3.ZERO)
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL if row[2] else Camera3D.PROJECTION_PERSPECTIVE
		camera.size = 3.0
		camera.fov = 45.0
		body.transform = row[3]
		holder.transform = row[3]
		real.material_override.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA if row[4] else BaseMaterial3D.TRANSPARENCY_DISABLED
		real.material_override.albedo_color.a = 128.0 / 255.0 if row[4] else 1.0
		var why = body.call("load_capture", Sphere.capture(row[4], 128.0 / 255.0 if row[4] else 1.0))
		if why != "":
			print("FAIL ", row[0], ": ", why)
			bad += 1
			continue
		if "--plant" in args:
			body.position += Vector3(0.03, 0, 0)
		body.show()
		holder.hide()
		var got: Image = await shot()
		body.hide()
		holder.show()
		var want: Image = await shot()
		holder.hide()
		var none: Image = await shot()
		got.save_png(args[1].path_join("%s-%s-guest.png" % [method, row[0]]))
		want.save_png(args[1].path_join("%s-%s-engine.png" % [method, row[0]]))
		var s := compare(got, want)
		var empty := compare(none, want)
		# What remains is the outline, one texel of the capture wide: it shrinks fourfold when VIEW doubles.
		var good: bool = s[0] > 32.0 and s[1] < 0.0025 and s[0] > empty[0] + 8.0
		bad += 0 if good else 1
		print("%s %s %s: %.1f dB, %.3f%% of values far off (without the sphere %.1f dB)" % ["ok  " if good else "FAIL", method, row[0], s[0], s[1] * 100.0, empty[0]])
	print("RESULT: ", "PASS" if bad == 0 else "FAIL %d views" % bad)
	quit(0 if bad == 0 else 1)
