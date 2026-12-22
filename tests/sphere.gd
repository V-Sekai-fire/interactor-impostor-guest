extends RefCounted

# A capture of a sphere, made from its equation: one box, turned, off centre and mirrored.

const RADIUS := 0.7
const CENTER := Vector3(0.1, -0.05, 0.2)
const HALF := Vector3(0.9, 0.8, 0.75)
const ALBEDO := Color8(204, 77, 51)
const ROUGHNESS := 0.4
const VIEW := 160

static func rects(view: int) -> Array:
	var out := []
	for face in 6:
		out.append([2 + (face % 3) * (view + 4), 2 + (face / 3) * (view + 4), view, view])
	return out

static func pack(meta: Dictionary, payloads: Array) -> PackedByteArray:
	var json := JSON.stringify(meta).to_utf8_buffer()
	var raw := PackedByteArray([0, 0, 0, 0])
	raw.encode_u32(0, json.size())
	raw.append_array(json)
	for p in payloads:
		raw.append_array(p)
	return "I3D1".to_ascii_buffer() + raw.compress(FileAccess.COMPRESSION_GZIP)

static func parts(blend := false, opacity := 1.0, view := VIEW) -> Array:
	var atlas := (view + 4) * 3 + 4
	var color := Image.create_empty(atlas, atlas, false, Image.FORMAT_RGB8)
	var geometry := Image.create_empty(atlas * 2, atlas, false, Image.FORMAT_RGB8)
	var shading := Image.create_empty(atlas * 3, atlas * 2, false, Image.FORMAT_RGB8)
	var depths := []
	for face in 6:
		var axis := face / 2
		var along := [2, 0, 0][axis] as int
		var above := [1, 2, 1][axis] as int
		var rect: Array = rects(view)[face]
		for y in view:
			for x in view:
				var a := ((x + 0.5) / view * 2.0 - 1.0) * HALF[along]
				var b := ((y + 0.5) / view * 2.0 - 1.0) * HALF[above]
				var left := RADIUS * RADIUS - a * a - b * b
				var at := Vector2i(rect[0] + x, rect[1] + y)
				var height := sqrt(maxf(left, 0.0))
				var depth := roundi((1.0 - height / HALF[axis]) * 0.5 * 65535.0)
				if left <= 0.0:
					# Converters repeat the edge's depth in the empty texels around it, so that filtering does not bend the edge.
					if left > -0.1:
						geometry.set_pixelv(at, Color8(depth >> 8, depth & 255, 0))
					continue
				color.set_pixelv(at, ALBEDO)
				geometry.set_pixelv(at, Color8(depth >> 8, depth & 255, 255))
				geometry.set_pixelv(at + Vector2i(atlas, 0), Color(opacity, 0, 0))
				var n := Vector3(a, b, height) / (absf(a) + absf(b) + height)
				var planes := [n.x * 0.5 + 0.5, n.y * 0.5 + 0.5, ROUGHNESS, 1.0, 0.0]
				for i in 5:
					shading.set_pixelv(at + Vector2i(i % 3, i / 3) * atlas, Color(planes[i], planes[i], planes[i]))
		depths.append_array([floori((1.0 - RADIUS / HALF[axis]) * 0.5 * 65535.0), 32768])
	var basis := Basis.from_euler(Vector3(0.4, 0.7, -0.3))
	var axes := [basis.x, basis.y, -basis.z].map(func(v): return [v.x, v.y, v.z])
	var payloads := [color.save_png_to_buffer(), geometry.save_png_to_buffer(), shading.save_webp_to_buffer(false)]
	var support := []
	for v in [Vector3.RIGHT, Vector3.UP, Vector3.BACK]:
		for s in [-1.0, 1.0]:
			var p: Vector3 = CENTER + v * s * RADIUS
			support.append_array([p.x, p.y, p.z])
	var meta := {
		"version": 1,
		"pages": [{"size": atlas, "emission": false, "images": [0, 1, 2]}],
		"batches": [{"page": 0, "blend": blend, "cutoff": 0.5, "boxes": [{"c": [CENTER.x, CENTER.y, CENTER.z], "a": axes, "h": [HALF.x, HALF.y, HALF.z], "v": rects(view), "d": depths}]}],
		"images": [{"bytes": payloads[0].size(), "mime": "image/png"}, {"bytes": payloads[1].size(), "mime": "image/png"}, {"bytes": payloads[2].size(), "mime": "image/webp"}],
		"display": {"version": 2, "width": 60, "height": 40, "effectiveWidth": 60, "frame": [0, 0, 0.6, 0.4], "support": support},
	}
	return [meta, payloads]

static func capture(blend := false, opacity := 1.0, view := VIEW) -> PackedByteArray:
	return pack.callv(parts(blend, opacity, view))
