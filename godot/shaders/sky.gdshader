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

// ── blast fronts ─────────────────────────────────────────────────────────────
//
// A shock front passing between the camera and the sky bends what is behind it.
// In space there is nothing to bend, so what this is really drawing is the same
// thing a star's flare draws: the failure of the optics. It is the cheapest
// honest way to make a big explosion an event *in the sky* rather than a shape
// laid on top of it, and it is the one effect here that cannot be seen at all in
// a still frame of the blast alone — which is why the plan gives it its own
// switch and its own pair of frames.
//
// Drawn on the background only. Lensing a hull would mean distorting the ship
// that is being shot at, and the front is between the camera and the sky far
// more often than it is in front of a ship.
//
// x, y, radius, strength, one record per front; a radius of zero is an empty
// slot. Four is enough: a front lives about half a second, they are born one
// per explosion, and the brightest four are the ones that can be seen.
uniform int shock_n = 0;
uniform vec3 shock[6];
uniform float shock_age[6];

// How far the sky is pushed aside at the front, in world units, and how wide
// the band is that does the pushing.
const float SHOCK_BEND = 7.0;
const float SHOCK_BAND = 0.16;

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

// ── the wash ─────────────────────────────────────────────────────────────────
//
// The floor under everything, and the biggest single difference between the
// first version of this shader and the reference. That version put black
// between its clusters, and black is what the frame measured: half of it at
// luma 0 and a two-hundredth above 32. The reference is the other way round —
// half of it above 11 and a fifth above 32 — because what sits behind the
// ships is not a void with dots in it but a haze that covers the frame and has
// structure in it. So the floor is a colour rather than zero, and it is blue:
// the reference's darkest tenth is rgb(4,3,8), not rgb(0,0,0).
//
// 0.00042 is a feature about 2400 px across: big enough that the frame sits
// inside one lobe of it rather than looking at noise, small enough that flying
// changes what is behind the ship.
vec3 wash(vec2 base) {
	float n = fbm(base * 0.00042 + seed * 5.1, 3);
	return mix(vec3(0.012, 0.012, 0.014), vec3(0.030, 0.033, 0.046), smoothstep(0.18, 0.82, n));
}

// ── nebulae ──────────────────────────────────────────────────────────────────
//
// Clusters on a world grid rather than one global noise field. The difference
// is not subtle: a global field is fog that happens to have structure, whereas
// clusters are *places* — you fly toward one, through it, and out the other
// side. It is also what lets each one have its own colour.
//
// What the first version got wrong was the *rate* of places. One cell in six
// carried a cluster and its filaments were cut at 0.44 of the noise and raised
// to 1.5, so the average frame held a tenth of a nebula and some held none:
// nine cells is the whole frame, and the gate threw away more than half of
// them. Now nearly every cell carries one, they overlap their neighbours, and
// what comes out is a wash with filaments in it rather than filaments with
// black between them.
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
			if (h > 0.92) {
				continue; // only the emptiest cells are left out
			}
			vec2 centre = (c + (hash22(c + 4.1) - 0.5) * 0.8) * cell_px;
			// Sized so that a point is inside one cluster or two, not five.
			// Clusters that all overlap average out: every one a pixel sits
			// inside adds its own noise to the sum, and the sum of five
			// independent fields is the flat fog this shader is trying not to
			// be. A cluster is a place you can be inside of or outside of.
			float radius = cell_px * (0.45 + 0.40 * hash21(c + 9.4));
			float d = length(base - centre);
			if (d > radius) {
				continue;
			}

			// 0.0034 puts the ridges about 290 px apart. That matters more
			// than it looks: at the 0.0022 this started at, one bright lobe
			// was wider than the screen, and a frame taken inside one measured
			// at mean luma 46 against the reference's 20 — the sky stopped
			// being a background and became the subject.
			float n = fbm((base - centre) * 0.0034 + c * 3.3, 4);
			// Body and filaments from one field, so the dust lanes below line
			// up with the ridges they run between and cost nothing extra.
			// `body` is the dim cloud the cluster is made of, and it is what
			// keeps the space between the ridges from going black; `fil` is
			// the lit ridge itself, and it is deliberately narrow. Both keep
			// their low end — the old cut at 0.44 was raised to 1.5, which
			// left about a tenth of the noise, and a tenth of a nebula is not
			// a nebula. The threshold sits a little above the mean of the
			// field rather than out at its tail, so a ridge exists in every
			// frame while most of the frame stays dark space.
			float body = smoothstep(0.06, 0.62, n);
			float fil = smoothstep(0.50, 0.70, n);
			float falloff = smoothstep(radius, radius * 0.10, d);
			// How strong this place is. `pow` skews it: most cells are faint
			// haze you fly through without noticing, a few are places. The
			// skew is deliberately mild — a strong cluster next to a weak one
			// is the difference between flying past a nebula and flying
			// through one, and the run measured a factor of four in frame
			// brightness between those two, against a reference that holds
			// within a few percent.
			float power = 0.65 + 0.70 * pow(h / 0.92, 1.6);
			float amt = (0.05 * body + 0.95 * fil) * falloff * power;

			// Five hues, picked per cluster, all of them dim and three of them
			// cold. The reference's dim light is more than twice as blue as it
			// is red — rgb(31,42,67) in the 32-63 band — so the palette leans
			// that way: magenta and rust are the exception, not a third each.
			float hue = hash21(c + 21.3);
			vec3 tint;
			if (hue < 0.44) {
				tint = vec3(0.30, 0.46, 0.94);       // cold blue
			} else if (hue < 0.68) {
				tint = vec3(0.32, 0.58, 0.78);       // teal
			} else if (hue < 0.86) {
				tint = vec3(0.50, 0.36, 0.86);       // violet
			} else if (hue < 0.95) {
				tint = vec3(0.80, 0.34, 0.64);       // magenta
			} else {
				// Rarer and far less saturated than it looks in isolation: an
				// amber cluster at full strength is a mustard stain, not a
				// nebula, and it is the brightest thing in the sky.
				tint = vec3(0.86, 0.58, 0.34);
			}
			col += tint * amt * 1.15;

			// Dust: the same field read the other way — dark where the cloud is
			// thin. Without it a nebula is coloured fog.
			float dust = smoothstep(0.44, 0.16, n);
			col *= mix(1.0, 0.62, dust * falloff);
		}
	}

	// A ceiling on what the clusters can sum to. A place has to be brighter
	// than the space between places — that is what makes it a place — but it
	// must not be able to flood the frame: with the sum unbounded, a camera
	// that happened to sit inside a big bright cluster measured a frame mean
	// of 46 and a p90 of 113, and nothing drawn over that sky reads. Linear
	// below 0.10 (about luma 20 of cloud light), asymptotic above.
	float peak = max(col.r, max(col.g, col.b));
	col *= 1.0 / (1.0 + max(0.0, peak - 0.10) * 2.6);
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

	// The fronts, before anything is sampled with `base`. A ring bends the sky
	// outward along its own radius, which is what a passing wave does to what is
	// behind it: the band is narrow (SHOCK_BAND of the radius) so the bend is a
	// passing event and not a slow warp of the whole field.
	for (int i = 0; i < 6; i++) {
		if (i >= shock_n) {
			break;
		}
		vec3 s = shock[i];
		if (s.z <= 0.0) {
			continue;
		}
		vec2 d = base - s.xy;
		float dist = length(d);
		if (dist < 1.0) {
			continue;
		}
		float band = max(s.z * SHOCK_BAND, 3.0);
		float k = abs(dist - s.z) / band;
		if (k >= 1.0) {
			continue;
		}
		float fall = 1.0 - k * k;
		// Fades with the front's own life, so the sky settles as it passes.
		float bend = SHOCK_BEND * fall * fall * s.z / 220.0 * (1.0 - shock_age[i]);
		base += (d / dist) * bend;
	}

	// The floor. Deliberately not black: space in the reference is a deep blue
	// with light in it, and everything above is added to that rather than to
	// zero. This value plus the dim end of `wash` comes out of the renderer at
	// roughly rgb(6,6,11), which is where the reference's darkest tenth sits.
	vec3 col = vec3(0.026, 0.024, 0.030);

	col += wash(base);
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
