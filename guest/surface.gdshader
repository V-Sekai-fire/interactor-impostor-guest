// The WebGL surface tracer of needle-tools/image-3d (src/runtime.js) in Godot's shading language.
// guest/main.cpp puts "shader_type spatial;" and the BAKED and BLEND defines in front.
#ifdef BAKED
#ifdef BLEND
render_mode cull_front, unshaded, blend_mix, depth_draw_never;
#else
render_mode cull_front, unshaded;
#endif
#else
#ifdef BLEND
render_mode cull_front, blend_mix, depth_draw_never;
#else
render_mode cull_front;
#endif
#endif

// This renderer looks shadows up where the carrier's vertices are, not at LIGHT_VERTEX: the surface would lie in its own shadow.
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
render_mode shadows_disabled;
#endif

uniform sampler2D boxes : filter_nearest, repeat_disable;
uniform sampler2D color_map : source_color, filter_linear, repeat_disable;
uniform sampler2D geometry_map : filter_linear, repeat_disable;
uniform sampler2D shading_map : filter_linear, repeat_disable;
uniform float atlas_size;
uniform float cutoff;
uniform bool emission;

varying flat int box_id;
varying flat vec3 eye_local;
varying flat vec3 forward_local;
varying flat mat3 normal_to_view;
varying vec3 local_position;

void vertex() {
	box_id = int(UV.x + 0.5);
	local_position = VERTEX;
	mat4 to_local = inverse(MODELVIEW_MATRIX);
	eye_local = (to_local * vec4(EYE_OFFSET, 1.0)).xyz;
	forward_local = -to_local[2].xyz;
	normal_to_view = MODELVIEW_NORMAL_MATRIX;
}

vec4 box_texel(int id, int i) {
	return texelFetch(boxes, ivec2(i, id), 0);
}

float depth_at(vec2 uv) {
	return dot(textureLod(geometry_map, vec2(uv.x * 0.5, uv.y), 0.0).rg, vec2(65280.0, 255.0)) / 65535.0;
}

float field_at(float t, vec2 origin, vec2 velocity, vec4 limits, vec2 plane) {
	return plane.x + plane.y * t + 2.0 * depth_at(clamp(origin + velocity * t, limits.xy, limits.zw));
}

float shading(vec2 uv, int i) {
	return textureLod(shading_map, (uv + vec2(float(i % 3), float(i / 3))) / vec2(3.0, 2.0), 0.0).r;
}

vec3 octahedral(vec2 v) {
	vec3 n = vec3(v * 2.0 - 1.0, 1.0 - abs(v.x * 2.0 - 1.0) - abs(v.y * 2.0 - 1.0));
	if (n.z < 0.0) {
		n.xy = (1.0 - abs(n.yx)) * sign(n.xy + 1e-20);
	}
	return normalize(n);
}

void face_basis(int face, out vec3 n, out vec3 right, out vec3 up) {
	int axis = face / 2;
	float s = face % 2 == 0 ? 1.0 : -1.0;
	n = axis == 0 ? vec3(s, 0.0, 0.0) : axis == 1 ? vec3(0.0, s, 0.0) : vec3(0.0, 0.0, s);
	right = axis == 0 ? vec3(0.0, 0.0, -s) : axis == 1 ? vec3(1.0, 0.0, 0.0) : vec3(s, 0.0, 0.0);
	up = axis == 1 ? vec3(0.0, 0.0, -s) : vec3(0.0, 1.0, 0.0);
}

void fragment() {
	bool orthogonal = PROJECTION_MATRIX[3][3] == 1.0;
	vec3 origin = orthogonal ? local_position : eye_local;
	vec3 ray = normalize(orthogonal ? forward_local : local_position - eye_local);

	mat3 basis = mat3(box_texel(box_id, 2).xyz, box_texel(box_id, 3).xyz, box_texel(box_id, 4).xyz);
	mat3 inv = inverse(basis);
	vec3 half_size = box_texel(box_id, 1).xyz;
	vec3 o = (inv * (origin - box_texel(box_id, 0).xyz)) / half_size;
	vec3 r = (inv * ray) / half_size;
	vec3 safe = sign(r + 1e-20) * max(abs(r), 1e-9);
	vec3 t0 = (-1.0 - o) / safe;
	vec3 t1 = (1.0 - o) / safe;
	vec3 low = min(t0, t1);
	vec3 high = max(t0, t1);
	float enter = max(low.x, max(low.y, low.z));
	float leave = min(high.x, min(high.y, high.z));
	if (!orthogonal) {
		enter = max(0.0, enter);
	}
	if (leave < enter) {
		discard;
	}

	float best = leave + 1.0;
	vec2 hit_uv = vec2(0.0);
	int hit_face = 0;
	bool found = false;
#ifdef BAKED
	vec3 radiance = vec3(0.0);
	float weights = 0.0;
#else
	// Fields that face the camera go first, so a hit there ends the search in the others early.
	vec3 look = inv * ray;
	vec3 angles = abs(look) / vec3(length(vec3(inv[0].x, inv[1].x, inv[2].x)), length(vec3(inv[0].y, inv[1].y, inv[2].y)), length(vec3(inv[0].z, inv[1].z, inv[2].z)));
	int major = angles.x >= angles.y && angles.x >= angles.z ? 0 : (angles.y >= angles.z ? 1 : 2);
	int next_axis = (major + 1) % 3;
	int last_axis = (major + 2) % 3;
	int second = angles[next_axis] >= angles[last_axis] ? next_axis : last_axis;
	int third = 3 - major - second;
#endif

	for (int turn = 0; turn < 6; turn++) {
#ifdef BAKED
		int face = turn;
#else
		int rank = turn % 3;
		int sorted_axis = rank == 0 ? major : (rank == 1 ? second : third);
		int face = sorted_axis * 2 + (look[sorted_axis] > 0.0 ? 1 : 0);
		if (turn >= 3) {
			face ^= 1;
		}
#endif
		vec3 n;
		vec3 right;
		vec3 up;
		face_basis(face, n, right, up);
		vec4 rect = box_texel(box_id, 5 + face);
		vec4 bounds = box_texel(box_id, 11 + face / 2);
		vec2 depths = face % 2 == 0 ? bounds.xy : bounds.zw;
		float denom = dot(r, n);
		if (abs(denom) < 1e-8) {
			continue;
		}
		vec2 interval = (1.0 - 2.0 * depths / 65535.0 - dot(o, n)) / denom;
		// The stored bounds are quantized, so the interval takes one more depth quantum on each side.
		float quantum = 4.0 / 65535.0 / abs(denom);
		float start = max(enter, max(enter, min(interval.x, interval.y)) - quantum);
		float end = min(leave, min(leave, max(interval.x, interval.y)) + quantum);
		if (end < start) {
			continue;
		}
#ifndef BAKED
		if (start > best) {
			continue;
		}
#endif
		vec2 field_origin = (rect.xy + (vec2(dot(o, right), dot(o, up)) * 0.5 + 0.5) * rect.zw) / atlas_size;
		vec2 field_velocity = vec2(dot(r, right), dot(r, up)) * 0.5 * rect.zw / atlas_size;
		vec4 field_limits = vec4(rect.xy, rect.xy + rect.zw) / atlas_size;
		vec2 plane = vec2(dot(o, n) - 1.0, denom);
		vec2 span = abs(vec2(dot(r, right), dot(r, up))) * rect.zw * 0.5 * (end - start);
		int count = int(ceil(max(24.0, 2.0 * max(span.x, span.y))));
		float previous = start;
		float prev = 0.0;

		for (int index = 0; index <= count; index++) {
#ifndef BAKED
			if (previous > best) {
				break;
			}
#endif
			float t = mix(start, end, float(index) / float(count));
			float d = field_at(t, field_origin, field_velocity, field_limits, plane);
			if (index == 0 || d * prev <= 0.0) {
				float a = index == 0 ? t : previous;
				float b = t;
				if (index > 0) {
					float fa = prev;
					for (int k = 0; k < 5; k++) {
						float mid = (a + b) * 0.5;
						float value = field_at(mid, field_origin, field_velocity, field_limits, plane);
						if (value * fa > 0.0) {
							a = mid;
						} else {
							b = mid;
						}
					}
				}
				float candidate = (a + b) * 0.5;
				vec3 point = o + r * candidate;
				vec2 hit = (rect.xy + clamp(vec2(dot(point, right), dot(point, up)) * 0.5 + 0.5, 0.0, 1.0) * rect.zw) / atlas_size;
				vec3 data = texelFetch(geometry_map, ivec2(clamp(hit * atlas_size, vec2(0.0), vec2(atlas_size - 1.0))), 0).rgb;
				float residual = abs(dot(point, n) - (1.0 - 2.0 * dot(data.rg, vec2(65280.0, 255.0)) / 65535.0));
				float tolerance = max(dot(abs(right), half_size) / rect.z, dot(abs(up), half_size) / rect.w) / dot(abs(n), half_size) * 4.0 + 4.0 / 65535.0;
				float opacity = textureLod(geometry_map, vec2((hit.x + 1.0) * 0.5, hit.y), 0.0).r;
				if (data.b > 0.5 && residual <= tolerance && opacity >= cutoff) {
#ifdef BAKED
					float texel = 4.0 * max(length(basis * (right * half_size)) / rect.z, length(basis * (up * half_size)) / rect.w);
					if (candidate < best - texel) {
						radiance = vec3(0.0);
						weights = 0.0;
					}
					if (candidate <= best + texel) {
						float weight = pow(max(0.0, dot(normalize(basis * n), -ray)), 4.0);
						float cover = max(textureLod(geometry_map, vec2(hit.x * 0.5, hit.y), 0.0).b, 1e-8);
						radiance += textureLod(color_map, hit, 0.0).rgb / cover * weight;
						weights += weight;
					}
#endif
					if (candidate < best || (candidate == best && face < hit_face)) {
						best = candidate;
						hit_uv = hit;
						hit_face = face;
						found = true;
					}
#ifndef BAKED
					break;
#endif
				}
			}
			previous = t;
			prev = d;
		}
	}
	if (!found) {
		discard;
	}

	// Rays start at the eye, or on the carrier for an orthogonal view, where a shadow map of a directional light is drawn.
	vec3 hit_view = orthogonal
			? VERTEX - vec3(0.0, 0.0, best / length(forward_local))
			: mix(EYE_OFFSET, VERTEX, best / dot(local_position - eye_local, ray));
	vec4 clip = PROJECTION_MATRIX * vec4(hit_view, 1.0);
	float depth = clip.z / clip.w;
#if CURRENT_RENDERER == RENDERER_COMPATIBILITY
	depth = depth * 0.5 + 0.5;
#endif
	DEPTH = depth;

	float coverage = max(textureLod(geometry_map, vec2(hit_uv.x * 0.5, hit_uv.y), 0.0).b, 1e-8);
	vec3 base = textureLod(color_map, vec2(hit_uv.x / (emission ? 2.0 : 1.0), hit_uv.y), 0.0).rgb / coverage;
#ifdef BAKED
	ALBEDO = weights > 1e-8 ? radiance / weights : base;
#else
	LIGHT_VERTEX = hit_view;
	vec3 n;
	vec3 right;
	vec3 up;
	face_basis(hit_face, n, right, up);
	vec3 m = octahedral(vec2(shading(hit_uv, 0), shading(hit_uv, 1)) / coverage);
	vec3 normal = normalize(transpose(inv) * (right * m.x + up * m.y + n * m.z));
	if (dot(normal, ray) > 0.0) {
		normal = -normal;
	}
	NORMAL = normalize(normal_to_view * normal);
	ALBEDO = base;
	ROUGHNESS = clamp(shading(hit_uv, 2) / coverage, 0.05, 1.0);
	AO = clamp(shading(hit_uv, 3) / coverage, 0.0, 1.0);
	METALLIC = clamp(shading(hit_uv, 4) / coverage, 0.0, 1.0);
	if (emission) {
		EMISSION = textureLod(color_map, vec2((hit_uv.x + 1.0) * 0.5, hit_uv.y), 0.0).rgb / coverage;
	}
#endif
#ifdef BLEND
	ALPHA = textureLod(geometry_map, vec2((hit_uv.x + 1.0) * 0.5, hit_uv.y), 0.0).r;
#endif
}
