// sky.gdshader — the space behind everything.
//
// The original draws its sky with the same polygon fan its ships use: a few
// hundred blobs and dots, recomputed on the CPU every frame, landing at roughly
// 14 ms of a 16.67 ms budget. It looks decent, and it costs a quarter of the
// frame to draw something that is mostly static.
//
// Here it is a fragment shader over one full-screen rectangle, so the cost
// stops depending on how much sky there is and the sky can afford to be far
// richer: nebula clusters you actually fly past, a planet with a lit limb and a
// ring, and five parallax star layers with per-star colour and twinkle.
//
// Two units appear throughout, and keeping them straight is the whole game:
//
//   * `base` is screen pixels relative to the middle, offset by the camera, so
//     one unit is one world unit at zoom 1. Anything drawn in `base` is
//     world-locked and the camera flies through it.
//   * feature sizes are given in *pixels* and converted to grid cells inside
//     the helpers. Passing a cell count instead is how the first version of
//     this shader ended up with a star in nearly every pixel and a warm
//     speckled wash across the frame that looked like a nebula and was not one.

shader_type canvas_item;
render_mode unshaded;

uniform vec2 cam_pos = vec2(0.0, 0.0);
uniform float t = 0.0;
uniform vec2 view_size = vec2(1600.0, 900.0);
uniform float seed = 0.0;

// How much of the sky's own brightness survives. Kept as a uniform so a
// screenshot can be taken with the sky dimmed, to check that nothing in the
// foreground is relying on it for contrast.
uniform float sky_gain : hint_range(0.0, 2.0) = 1.0;

float hash21(vec2 p) {
	vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
	q += dot(q, q.yzx + 33.33);
	return fract((q.x + q.y) * q.z);
}

vec2 hash22(vec2 p) {
	float n = hash21(p);
	return vec2(n, hash21(p + n * 71.7));
}

float vnoise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);
	// Smoothstep interpolation rather than linear: linear leaves a visible grid
	// once the noise is stretched across a nebula.
	f = f * f * (3.0 - 2.0 * f);
	float a = hash21(i);
	float b = hash21(i + vec2(1.0, 0.0));
	float c = hash21(i + vec2(0.0, 1.0));
	float d = hash21(i + vec2(1.0, 1.0));
	return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// `octaves` is a loop bound the compiler can unroll; rotating between octaves
// stops successive ones from sharing axes, which is what produces the classic
// axis-aligned smear.
float fbm(vec2 p, int octaves) {
	float v = 0.0;
	float amp = 0.5;
	for (int i = 0; i < 5; i++) {
		if (i >= octaves) {
			break;
		}
		v += amp * vnoise(p);
		p = mat2(vec2(1.62, 1.2), vec2(-1.2, 1.62)) * p;
		amp *= 0.5;
	}
	return v;
}

// ── stars ────────────────────────────────────────────────────────────────────
//
// One star per grid cell, placed by hash so the pattern is stable as the camera
// moves rather than crawling. `cell_px` and `radius_px` are both in pixels.
//
// The per-star tint matters more than it sounds: a field of identical white
// dots reads as noise, and mixing a cool and a warm end across the field is
// what makes it read as distance.
vec3 star_layer(vec2 uv, float cell_px, float radius_px, float gain, float twinkle) {
	vec2 g = uv / cell_px;
	vec2 cell = floor(g);
	vec2 f = fract(g) - 0.5;

	float h = hash21(cell);
	if (h > 0.22) {
		return vec3(0.0);
	}

	vec2 off = (hash22(cell + 19.3) - 0.5) * 0.66;
	vec2 d = (f - off) * cell_px;
	float r = length(d);
	if (r > radius_px * 2.6) {
		return vec3(0.0);
	}

	float tw = 1.0 - twinkle * 0.5 * (1.0 + sin(t * (0.7 + h * 6.0) + h * 61.0));
	// A tight core that will bloom and a wide halo that will not. Without the
	// two-part falloff a star is either invisible or a fuzzy blob.
	float core = smoothstep(radius_px, 0.0, r);
	float halo = smoothstep(radius_px * 2.6, 0.0, r) * 0.20;

	// A power curve on the hash gives a few genuinely bright stars among many
	// faint ones, which is what a real field looks like.
	float mag = pow(hash21(cell + 7.1), 1.8) + 0.16;
	vec3 cool = vec3(0.68, 0.80, 1.0);
	vec3 warm = vec3(1.0, 0.86, 0.66);
	vec3 tint = mix(cool, warm, hash21(cell + 41.9));

	return tint * (core + halo) * mag * gain * tw;
}

// A rare bright star with the four-point glint a telescope would give it.
vec3 flare_layer(vec2 uv, float cell_px, float gain) {
	vec2 g = uv / cell_px;
	vec2 cell = floor(g);
	vec2 f = fract(g) - 0.5;

	float h = hash21(cell + 5.5);
	if (h > 0.30) {
		return vec3(0.0);
	}

	vec2 off = (hash22(cell + 88.1) - 0.5) * 0.6;
	vec2 d = (f - off) * cell_px;
	float r = length(d);
	if (r > 26.0) {
		return vec3(0.0);
	}

	float tw = 0.75 + 0.25 * sin(t * 0.9 + h * 30.0);
	vec3 tint = mix(vec3(0.80, 0.90, 1.0), vec3(1.0, 0.82, 0.58), hash21(cell + 3.3));

	float core = smoothstep(4.0, 0.0, r);
	float glow = smoothstep(26.0, 0.0, r) * 0.26;
	// Diffraction spikes: a very narrow cross, which is what makes a bright
	// point read as bright rather than merely large.
	float spike = (smoothstep(22.0, 0.0, abs(d.x) * 0.55 + r) + smoothstep(22.0, 0.0, abs(d.y) * 0.55 + r)) * 0.28;

	return tint * (core * 2.2 + glow + spike) * gain * tw;
}

// ── nebulae ──────────────────────────────────────────────────────────────────
//
// Clusters on a world grid rather than one global noise field. The difference
// is not subtle: a global field is fog that happens to have structure, whereas
// clusters are *places* — you fly toward one, through it, and out the other
// side. It is also what lets each one have its own colour.
vec3 nebulae(vec2 base) {
	vec3 col = vec3(0.0);
	const float cell_px = 1500.0;
	vec2 cell = floor(base / cell_px);

	// The 3x3 neighbourhood, so a cluster is still drawn while its centre is
	// off screen.
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			vec2 c = cell + vec2(float(x), float(y));
			float h = hash21(c + seed * 13.7);
			if (h > 0.42) {
				continue; // most cells are empty space
			}
			vec2 centre = (c + (hash22(c + 4.1) - 0.5) * 0.7) * cell_px;
			// Kept well inside its own cell. Clusters that reach past their
			// neighbours overlap, and because the contributions are summed a
			// few overlapping clusters turn the whole frame into fog — which
			// is what the first version of this did, and it then washed the
			// ships out until they were barely legible.
			float radius = cell_px * (0.34 + 0.42 * hash21(c + 9.4));
			float d = length(base - centre);
			if (d > radius) {
				continue;
			}

			// Filaments: the noise is raised to a power so its low end is cut
			// away, turning a soft cloud into something with edges and holes.
			float n = fbm((base - centre) * 0.0026 + c * 3.3, 4);
			// A high threshold cuts most of the noise away, which is what turns
			// a cloud into filaments with black space between them rather than
			// a coloured haze everywhere.
			float fil = pow(smoothstep(0.44, 0.92, n), 1.5);
			float falloff = smoothstep(radius, radius * 0.20, d);
			float amt = fil * falloff;

			// Three hues, picked per cluster, all of them dim. The glow pass
			// downstream amplifies anything bright, so a nebula that looks
			// right in isolation blooms into a wash over the whole frame.
			float hue = hash21(c + 21.3);
			vec3 tint;
			if (hue < 0.40) {
				tint = vec3(0.24, 0.52, 0.86);       // cold blue
			} else if (hue < 0.70) {
				tint = vec3(0.72, 0.24, 0.52);       // magenta
			} else if (hue < 0.92) {
				tint = vec3(0.46, 0.30, 0.82);       // violet
			} else {
				// Rarer and far less saturated than it looks in isolation: an
				// amber cluster at full strength is a mustard stain, not a
				// nebula, and it is the brightest thing in the sky.
				tint = vec3(0.74, 0.46, 0.26);
			}
			col += tint * amt * 0.62;

			// Dust: the same noise subtracted rather than added. Without it a
			// nebula is coloured fog; with it there are lanes through it.
			float dust = smoothstep(0.42, 0.80, fbm((base - centre) * 0.0038 + c * 7.9, 4));
			col *= mix(1.0, 0.30, dust * falloff);
		}
	}
	return col;
}

// ── planet ───────────────────────────────────────────────────────────────────
//
// Rare, large, and the one feature in the sky with a definite edge, which is
// what makes it read as an object rather than as more nebula.
vec3 planet(vec2 base, out float alpha) {
	alpha = 0.0;
	const float cell_px = 5200.0;
	vec2 g = base / cell_px;
	vec2 cell = floor(g);
	float h = hash21(cell + seed * 3.7 + 51.0);
	if (h > 0.55) {
		return vec3(0.0);
	}

	vec2 centre = (cell + (hash22(cell + 17.7) - 0.5) * 0.6) * cell_px;
	// A planet is a fraction of the *screen*, not of its cell. Sizing it off
	// the cell put a body a thousand pixels across next to the ship, and
	// because its surface is smooth at that scale it read as a brown gradient
	// washed over a quarter of the frame rather than as a world.
	float radius = cell_px * (0.030 + 0.045 * hash21(cell + 2.9));
	vec2 d = base - centre;
	float r = length(d);
	if (r > radius * 2.1) {
		return vec3(0.0);
	}

	// Lighting from a fixed world direction, so every planet in the sky is lit
	// the same way and they read as being in one star system.
	vec2 light_dir = normalize(vec2(0.62, -0.78));
	vec2 n = d / radius;
	float nz = sqrt(max(0.0, 1.0 - min(1.0, dot(n, n))));
	float lambert = clamp(dot(n, light_dir) * 0.5 + nz * 0.62, 0.0, 1.0);

	// Four worlds rather than a blend between two browns, so a planet is
	// recognisable at a glance instead of being another shade of mud.
	float kind = hash21(cell + 33.1);
	vec3 land;
	if (kind < 0.28) {
		land = vec3(0.30, 0.42, 0.62);   // ocean, with cloud
	} else if (kind < 0.55) {
		land = vec3(0.52, 0.36, 0.24);   // desert
	} else if (kind < 0.80) {
		land = vec3(0.58, 0.60, 0.64);   // rock and ice
	} else {
		land = vec3(0.30, 0.46, 0.36);   // living, or at least green
	}
	// Two scales of terrain: continents, and a finer grain over them.
	float surf = fbm(n * 1.9 + cell * 5.5, 3) * 0.75 + fbm(n * 7.0 + cell * 11.3, 2) * 0.35;
	vec3 body = land * (0.48 + 0.95 * surf);

	vec3 col = vec3(0.0);
	if (r < radius) {
		// Terminator: not a hard line, because an atmosphere scatters light
		// past it.
		float shade = smoothstep(-0.16, 0.55, lambert);
		col = body * (0.10 + 1.25 * shade);
		// Limb darkening at the edge of the disc.
		col *= 1.0 - smoothstep(radius * 0.72, radius, r) * 0.45;
		alpha = 1.0;
	}

	// Atmosphere: a bright rim just outside the disc, strongest on the lit side.
	float atmo = smoothstep(radius * 1.22, radius * 0.98, r) * smoothstep(radius * 0.94, radius * 1.0, r);
	col += vec3(0.34, 0.56, 1.0) * atmo * (0.30 + 0.85 * max(0.0, lambert));
	alpha = max(alpha, clamp(atmo * 2.2, 0.0, 1.0));

	// Ring: an ellipse seen nearly edge-on, only on about half of them.
	if (hash21(cell + 71.3) < 0.45 && r < radius * 2.05) {
		vec2 rr = vec2(d.x, d.y * 4.6); // squash, so the ring is a flat ellipse
		float rd = length(rr);
		float band = smoothstep(radius * 1.55, radius * 1.42, rd) * smoothstep(radius * 1.18, radius * 1.28, rd);
		// The ring passes behind the planet on the far side.
		float behind = step(0.0, d.y);
		float visible = (r > radius || behind < 0.5) ? 1.0 : 0.0;
		col += vec3(0.72, 0.66, 0.56) * band * visible * 0.55;
		alpha = max(alpha, band * visible * 0.6);
	}
	return col;
}

void fragment() {
	// Screen pixels relative to the middle, offset by the camera. Every feature
	// below is placed in this space, so the whole sky is world-locked.
	vec2 base = (UV - 0.5) * view_size + cam_pos;

	vec3 col = vec3(0.008, 0.010, 0.019);

	col += nebulae(base);

	// Stars. The parallax factor rises toward the viewer: `cam_pos * (1 - k)`
	// makes a layer move at k times the camera's speed, and the near layer at
	// almost world speed is what sells the depth as the ship flies.
	col += star_layer(base + cam_pos * 0.90, 190.0, 1.7, 0.42, 0.25);
	col += star_layer(base + cam_pos * 0.72, 120.0, 2.0, 0.56, 0.35);
	col += star_layer(base + cam_pos * 0.50, 78.0, 2.3, 0.70, 0.45);
	col += star_layer(base + cam_pos * 0.26, 48.0, 2.6, 0.86, 0.55);
	col += star_layer(base + cam_pos * 0.06, 30.0, 3.0, 1.05, 0.65);
	col += flare_layer(base + cam_pos * 0.18, 700.0, 0.95);

	float planet_alpha = 0.0;
	vec3 planet_col = planet(base + cam_pos * 0.55, planet_alpha);
	// Composited over the sky rather than added to it: a planet occludes the
	// stars behind it, and an additive planet would have them shining through.
	col = mix(col, planet_col, planet_alpha);

	// A gentle vignette. The interface sits over the middle of the frame, and
	// darkening the corners keeps the eye there without a visible edge.
	vec2 v = UV - 0.5;
	col *= 1.0 - dot(v, v) * 0.5;

	COLOR = vec4(col * sky_gain, 1.0);
}
