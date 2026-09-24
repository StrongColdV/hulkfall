shader_type canvas_item;

// Lighting for a hull sprite.
//
// The ships are pixel art baked in C, so there is no normal map to sample and no
// mesh to light. This shader rebuilds a surface normal from the sprite itself:
// the luminance of a texel is treated as its height, and the slope between it
// and its neighbours becomes the normal. Bright plating catches the light, dark
// recesses fall away, and because alpha is folded into the height the silhouette
// gets a bevel, so a hull reads as a solid object rather than a decal.
//
// That is an approximation and it is worth being honest about what it is not: it
// cannot know the shape the artist meant, only the shape the pixels imply. What
// it does buy is that the light responds to the ship's own detail, which is the
// difference between a lit hull and a brightness slider.
//
// Lighting is computed here rather than through Godot's Light2D nodes because
// every hull is drawn imperatively inside a shared CanvasItem, where a Light2D
// has no per-pixel normal to work with. Doing the arithmetic in the shader also
// keeps the result a pure function of the snapshot: no TIME is read anywhere, so
// the same seed still produces the same PNG.

// A sun, fixed in world space, so the whole battlefield is lit from one
// direction and a turning hull visibly turns through the light.
//
// The energies below are deliberately small, and they were not. Ambient 0.75,
// sun 0.70, specular 1.0 and environment 0.25 add up to more than twice the
// sprite's own brightness, so the plates the artwork draws arrive at the screen
// blown to white with black seams between them — measured against the reference
// before this change, our hulls clipped twice as often as the reference's and
// had no colour left at the top end. The reference lights rust: r/b 1.75 to 1.93
// across its lit bands. A hull should look like the ship that was drawn, lit.
uniform vec2 u_sun_dir = vec2(-0.55, -0.83);
uniform vec3 u_sun_col : source_color = vec3(1.0, 0.89, 0.72);
uniform float u_sun_energy : hint_range(0.0, 2.0) = 0.78;

// Ambient is nearly white and close to one, because the sprites are already
// shaded when C bakes them: they arrive looking like lit metal. So the lighting
// here is a highlight layer added over that, not a darkness multiplied into it.
// The first version of this had a dim blue ambient and it made every hull harder
// to read than the flat sprite — measurably so, and in the wrong direction. What
// is left is a floor of about three quarters brightness, so a hull is never
// darker than legible, with the sun and the explosions adding on top of it.
uniform vec3 u_ambient : source_color = vec3(1.0, 1.0, 1.0);
// The four energies below are a budget, and it moved once the artwork started
// carrying its own shading and its own normals. They used to be weighted towards
// ambient, because the sprite arrived almost black and the shader was what made
// it a lit object at all; now C bakes the form — the crown of the hull, the
// occlusion in every seam, the shadow under every plate — and hands over a
// normal map to match, so the shader's job is the direction the light comes
// from and the glint on a bevel. Ambient down, sun up: at the old 0.62/0.52 the
// two sides of an edge were within a fifth of each other and a hull under a
// moving light looked like polished chrome.
uniform float u_ambient_energy : hint_range(0.0, 2.0) = 0.40;

// The colour the hull reflects when it is edge-on. This is the "reflection": a
// cheap environment term, sampled by the reflected view vector, that makes
// plating pick up a cold sheen from the sky instead of only a white highlight.
uniform vec3 u_env_low : source_color = vec3(0.10, 0.13, 0.22);
uniform vec3 u_env_high : source_color = vec3(0.42, 0.52, 0.72);
uniform float u_env_energy : hint_range(0.0, 2.0) = 0.12;

// Strong on purpose. A normal read out of a sprite's luminance barely leans away
// from the screen — the slope between neighbouring pixels is small — so at a
// gentle strength the dot product stays near the light's own z and the hull
// comes out evenly lit whatever direction it is facing. Exaggerating the slope
// is what turns the relief into a direction the light can catch.
uniform float u_normal_strength : hint_range(0.0, 16.0) = 6.0;
uniform float u_spec_power : hint_range(1.0, 128.0) = 42.0;
uniform float u_spec_energy : hint_range(0.0, 4.0) = 0.34;

// Development only, reached from --flat-hull. Skips everything below and draws
// the sprite as it is, so the same frame can be rendered lit and flat and the
// difference measured rather than asserted. It lives in the shader rather than
// in the caller so that the constants above have exactly one home: a GDScript
// copy of them would be a second set of numbers to keep in step, which is the
// mistake this project has already paid for more than once.
uniform bool u_flat = false;

// The relief the hull was baked with, and whether there is one.
//
// This shader used to have only one way to know the shape of a hull: treat the
// sprite's brightness as height and take the slope between a texel and its
// neighbour. That is a guess about paint as much as about shape, and on a drawn
// hull it is almost entirely wrong — measured, the mean brightness gradient
// inside a module is 105% of the gradient at the module's own edge, so a red
// panel beside a grey one lights up along their boundary as if a ridge ran down
// it, and the ship's actual construction contributes nothing.
//
// So the simulation bakes the relief instead, from the module grid: plates at
// heights by kind, bevelled at their edges, which is what a hull is. The same
// measurement on that map gives 44% instead of 105%, and the absolute tilt it
// invents where the hull is flat is about two and a half times smaller.
//
// The fallback stays for hulls with no baked map — wreckage and anything the
// simulation has not baked — because a hull lit the old way is a great deal
// better than a hull lit by nothing.
uniform sampler2D u_normal_tex : hint_normal;
uniform bool u_has_normal = false;

// Point lights, in this hull's local space. The ship carries its own material,
// so each hull gets these already rotated into its frame by the caller.
const int MAX_LIGHTS = 12;
uniform int u_light_n = 0;
uniform vec2 u_light_pos[MAX_LIGHTS];
uniform vec3 u_light_col[MAX_LIGHTS];
uniform float u_light_radius[MAX_LIGHTS];

// Multiplied into the drawn tint so the burning/arriving fades still apply.
uniform vec4 u_modulate : source_color = vec4(1.0, 1.0, 1.0, 1.0);

// The blast that is flooding this hull, in this hull's own frame: xy is where it
// is, z is how hard it is hitting and w is 1 when there is one at all.
//
// A point light in `u_light_pos` grazes the plates it faces and misses the ones
// turned away. A shock front arriving is not like that: what is lighting the ship
// is the sky, and the sky has just got brighter, so this term has no direction at
// all — it is added to every lit pixel of the hull whatever way it faces. See
// wash_by() in hull_node.gd for where it comes from.
uniform vec4 u_wash = vec4(0.0, 0.0, 0.0, 0.0);
uniform vec3 u_wash_col : source_color = vec3(1.0, 0.86, 0.62);

// How much of this hull's structure is still there, straight out of the
// snapshot's own count of living modules.
//
// The hull's colour on screen is the ship's own: it is repainted by C as it is
// shot, and the fade the draw layer applies on death is a fade to nothing. What
// this adds is the step before that — a hull that has lost half its modules
// reads as greyed and bled of colour before it reads as broken, which is how a
// losing fight looks from across the field rather than from the health bar.
//
// Applied to the albedo and not added on top, so it desaturates what is there
// instead of washing it out, and it never goes to zero: a wreck is still the
// colour of the ship it was.
uniform float u_hull : hint_range(0.0, 1.0) = 1.0;

// ── the lit panels ───────────────────────────────────────────────────────────
//
// A hull is baked artwork with no layer that says which pixels are a window, a
// reactor grate or a running light: there is no emissive mask and nothing in the
// simulation to build one from. What there is, is paint — and the paint already
// says it: a window is the brightest thing on a ship, brighter than the plating
// around it, and it stays bright when the hull around it is in shadow.
//
// So the mask is derived from the albedo rather than sent. A pixel well above
// the hull's own average brightness is treated as a light, and the shader adds
// its own colour back on top of it. That is a guess about intent, and it is
// deliberately a conservative one: the threshold is high enough that only the
// brightest few per cent of a hull's pixels qualify, and the effect is small
// enough that a hull with nothing bright on it looks exactly as it did.
//
// What it buys is the thing the plan asks for and the one a dark frame cannot
// fake: on a black field, a ship reads as a lit object rather than a decal,
// because parts of it are emitting rather than reflecting.
//
// Off in `--flat-hull` with everything else, and off in the `low` profile: it is
// the first thing in this shader that is pure invention rather than a correction
// of what C drew.
uniform bool u_emissive = true;
uniform float u_emissive_lift : hint_range(1.0, 3.0) = 1.42;
uniform float u_emissive_gain : hint_range(0.0, 1.0) = 0.22;

// How hard the hull was just hit, 0..1, straight out of the snapshot. Added on
// top of everything else rather than multiplied into it: a hit is light coming
// off the plate, not the plate changing colour, and it has to read even where
// the hull is already at full brightness.
//
// The C renderer has drawn this since it existed. The port did not, so for a
// while a hull in the Godot build took damage without ever saying so — the same
// class of silent divergence as the shields ripple and the weapon styles.
uniform float u_flash : hint_range(0.0, 1.0) = 0.0;
uniform vec3 u_flash_col : source_color = vec3(1.0, 0.93, 0.85);

// How far a hull whose structure has failed is into its last second, straight
// out of the snapshot: 1 on the tick the fuse lights, falling to 0 as it comes
// apart, and 0 on every hull that is not breaking.
//
// This is the one moment in the game where a second of warning is the whole
// mechanic, and it has to be readable from the frame alone. The hull is burning
// hard by then and `burn` sits near 1 through the fuse, so a warm tint is
// exactly what a hull that is merely on fire looks like. The term below is
// therefore not a tint: it is light added on top, it pulses, and it is strongest
// along the seams and the silhouette, where a hull that is coming apart would
// show its light first. It is off in --flat-hull, which by definition draws the
// sprite and nothing else.
// ── the module grid ──────────────────────────────────────────────────────────
//
// One texel per grid cell, straight out of the simulation: R is the module's
// kind, G how much of its health is left, B whether it has been hit at all, A
// whether it is still alive. Until this existed, the shader could only guess
// where a hull's damage was — it found the silhouette in the sprite's own alpha
// and lit the whole rim, because a hole and the ship's outline look the same to
// a fragment. Now it knows which pixels belong to which module, and can tell a
// fresh wound from the edge of the ship.
//
// The mapping is arithmetic, not a lookup: the artwork is baked on a fixed grid,
// one module is HF_PX_PER_CELL pixels square, and the grid starts HF_SPRITE_MARGIN
// pixels in from each edge. All four numbers come from C, so the shader owns no
// copy of the art's construction.
uniform sampler2D u_mask_tex;
uniform bool u_has_mask = false;
// The hull as it was built, before C repainted it around its holes.
//
// The sprite a hull wears is the *damaged* artwork: C bakes the damage by
// drawing over its own pixels, so a wounded plate arrives already sooty and a
// dead module arrives as an absence. That is fine for an intact hull and useless
// for a renderer that wants to draw the wound itself — there is nothing left in
// the texture to draw it from.
//
// So both are here. Where the mask says a cell is whole the damaged copy is what
// is drawn, which keeps everything C knows about wear and tear; where the mask
// says a cell has been hit, the pristine artwork is what the soot and the embers
// are painted on. Without this the shader could only darken a plate that C had
// already darkened.
uniform sampler2D u_before_tex;
uniform bool u_has_before = false;
// Whether anything on this hull has been hit. A hull at full health draws
// exactly as it always did and pays two texture samples for the privilege of
// being checked; a wounded one pays seven to have its wound drawn properly.
// On a software rasteriser that difference is the difference between a fight and
// a slideshow, and most of the field is intact most of the time.
uniform bool u_hurt = false;
uniform vec2 u_grid = vec2(0.0, 0.0);
uniform vec2 u_mask_origin = vec2(0.0, 0.0);
uniform vec2 u_mask_scale = vec2(1.0, 1.0);

// How badly this hull is burning, straight out of the snapshot, and the switch
// for the charred edge below.
//
// The hull sprite is baked in C and carries its own damage: holes, scorch, the
// broken plating. What it cannot carry is the *edge* of a fresh wound — the C
// artwork draws a hole as an absence and has nothing to say about the rim of it,
// which is why a hull with a section shot away reads as a hull with a section
// missing rather than as a hull that is on fire along the break. That is the
// whole of what the player described as "пиксельные лестницы" and "куски просто
// разбиваются": the break has no material story.
//
// This is a first, honest attempt at that story. It finds the silhouette from
// the sprite's own alpha — a pixel is on the edge when a neighbour is absent —
// and darkens what is inside it, then lights a thin line along it. It cannot
// know which edge is a fresh break and which is the ship's own outline, so it is
// scaled by `burn`: an intact hull has none of it, a hull on fire wears it all
// the way round, which is roughly true of a burning ship anyway.
uniform float u_burn : hint_range(0.0, 1.0) = 0.0;
uniform bool u_charred = true;
uniform vec3 u_soot : source_color = vec3(0.30, 0.20, 0.16);
uniform vec3 u_ember : source_color = vec3(1.0, 0.42, 0.10);

// The fuse glow rides on top of the charred edge.
uniform float u_fuse : hint_range(0.0, 1.0) = 0.0;
uniform vec3 u_fuse_cool : source_color = vec3(1.0, 0.38, 0.08);
uniform vec3 u_fuse_hot : source_color = vec3(1.0, 0.88, 0.66);

// Height of a surface point from the texel under it: luminance weighted by
// coverage, so outside the hull there is no surface and the silhouette edge
// falls to zero and bevels.
//
// The texel is passed in rather than sampled here because TEXTURE is a built-in
// that only exists inside fragment(); a helper that reaches for it does not
// compile.
float height_of(vec4 t) {
	return dot(t.rgb, vec3(0.299, 0.587, 0.114)) * t.a;
}

// How much of the hull is next to nothing, 0 in the middle of a plate and 1 on
// the rim of a hole. Four taps: enough to find a one-pixel edge and cheap enough
// to do on every hull in a fight, and the sprite is point-filtered so a
// neighbouring texel is exactly one pixel of artwork away.
// The sampler is handed in for the same reason `height_of` takes its texel:
// TEXTURE is a built-in that exists only inside fragment(), and a helper that
// reaches for it does not compile.
float edge_of(sampler2D src, vec2 uv, vec2 texel, float own) {
	float n = texture(src, uv - vec2(texel.x, 0.0)).a;
	float s = texture(src, uv + vec2(texel.x, 0.0)).a;
	float w = texture(src, uv - vec2(0.0, texel.y)).a;
	float e = texture(src, uv + vec2(0.0, texel.y)).a;
	float gap = 4.0 - (min(n, own) + min(s, own) + min(w, own) + min(e, own)) / max(own, 0.004);
	return clamp(gap, 0.0, 1.0) * 0.5;
}

// How colourless a hull is at a given fraction of its structure: 1 at full,
// 0.35 at nothing, reached on a curve so the greying is invisible until a ship
// is genuinely in trouble. Linear would tint the first scratch.
float colour_left(float frac) {
	float worn = clamp(1.0 - frac, 0.0, 1.0);
	return 1.0 - 0.65 * worn * worn * (3.0 - 2.0 * worn);
}

void fragment() {
	vec4 tex = texture(TEXTURE, UV);
	vec4 out_col = tex * u_modulate;

	// Bled of colour, and warmed very slightly as it goes: damaged plating is
	// not grey, it is scorched, and a hull that has lost its paint shows the
	// metal and the heat under it.
	float left = colour_left(u_hull);
	float luma = dot(out_col.rgb, vec3(0.299, 0.587, 0.114));
	out_col.rgb = mix(vec3(luma) * vec3(1.0, 0.94, 0.88), out_col.rgb, left);

	// What this pixel was made of, if the mask is here to say. Everything below
	// that draws a wound uses it; an intact hull never looks at it.
	vec4 m = vec4(0.0);
	bool cell_known = false;
	vec2 cell = vec2(0.0);

	// Nothing to light where there is no hull, and nothing to light it with when
	// the flat switch is on.
	if (out_col.a <= 0.003 || u_flat) {
		COLOR = out_col;
	} else {
		vec3 n;
		if (u_has_normal) {
			// The baked map, straight. No strength multiplier: the slope was
			// applied when it was baked, once, and applying it again here would
			// be a second copy of a number that belongs in one place.
			n = normalize(texture(u_normal_tex, UV).xyz * 2.0 - 1.0);
		} else {
			vec2 texel = TEXTURE_PIXEL_SIZE;
			float h_l = height_of(texture(TEXTURE, UV - vec2(texel.x, 0.0)));
			float h_r = height_of(texture(TEXTURE, UV + vec2(texel.x, 0.0)));
			float h_u = height_of(texture(TEXTURE, UV - vec2(0.0, texel.y)));
			float h_d = height_of(texture(TEXTURE, UV + vec2(0.0, texel.y)));

			// Slope to a normal. +Y is down in canvas space, hence the sign on
			// the vertical term: without it the light comes from the wrong side.
			n = normalize(vec3((h_l - h_r) * u_normal_strength,
					(h_u - h_d) * u_normal_strength, 1.0));
		}

		vec3 lit = u_ambient * u_ambient_energy * out_col.rgb;

		vec3 sun = normalize(vec3(u_sun_dir, 0.62));
		lit += u_sun_col * u_sun_energy * max(dot(n, sun), 0.0) * out_col.rgb;

		// The view vector is straight out of the screen: this is a 2D scene and
		// there is no perspective to speak of.
		vec3 view = vec3(0.0, 0.0, 1.0);
		vec3 spec = u_sun_col * u_sun_energy
				* pow(max(dot(n, normalize(sun + view)), 0.0), u_spec_power);

		for (int i = 0; i < MAX_LIGHTS; i++) {
			if (i >= u_light_n) {
				break;
			}
			// VERTEX is a vec3 in Godot's canvas dialect; the light arithmetic
			// is two-dimensional. The component was implied and the offline
			// compiler refuses implied — see tools/check-shader.py.
			vec2 d = u_light_pos[i] - VERTEX.xy;
			float dist = length(d);
			float radius = max(u_light_radius[i], 0.001);
			if (dist >= radius) {
				continue;
			}
			// Squared falloff, and raised off the surface so a light that is
			// level with the hull still grazes it instead of going dark.
			float att = 1.0 - dist / radius;
			att *= att;
			vec3 l = normalize(vec3(d, 0.55));
			lit += u_light_col[i] * att * max(dot(n, l), 0.0) * out_col.rgb;
			spec += u_light_col[i] * att
					* pow(max(dot(n, normalize(l + view)), 0.0), u_spec_power);
		}

		// Environment reflection: what the hull would show of the sky at this
		// angle. Cheap, but it moves with the surface, which is the whole point.
		vec3 reflected = reflect(-view, n);
		vec3 env = mix(u_env_low, u_env_high, clamp(reflected.y * 0.5 + 0.5, 0.0, 1.0));
		lit += env * u_env_energy * out_col.rgb;

		// The blast, flooding the whole hull. Scaled down with distance so a
		// capital going up lights the ships around it and not the far side of
		// the field, and it lands on the hull's own colour for the same reason
		// the hit flash does: light is reflected by the surface it lands on.
		if (u_wash.w > 0.5) {
			float reach = 220.0 + 260.0 * u_wash.z;
			float d = length(u_wash.xy - VERTEX.xy);
			float flood = clamp(1.0 - d / reach, 0.0, 1.0);
			lit += u_wash_col * (flood * flood * u_wash.z * 0.55) * (0.30 + 0.70 * out_col.rgb);
		}

		// The lit panels: the brightest paint on the hull emits a little of its
		// own colour. Scaled by how much of the ship is left, so a wreck does not
		// still have its windows on, and added after the lighting rather than
		// multiplied into it, because a light does not get darker when the room
		// does.
		if (u_emissive) {
			float lu = dot(out_col.rgb, vec3(0.299, 0.587, 0.114));
			float hot = smoothstep(0.34, 0.62, lu) * u_hull;
			lit += out_col.rgb * hot * u_emissive_gain * u_emissive_lift;
		}

		lit += spec * u_spec_energy;
		// The hit flash rides on the ship's own colour instead of replacing it.
		//
		// It used to be a flat `u_flash_col * u_flash * 1.5` added on top, and
		// that is a white silhouette: measured on a pirate capital under fire
		// from the duel bot, 49.5% of the hull's box sat above luma 210, and
		// the same hull with nobody shooting it had no blown pixels at all.
		// The more a ship is shot, the less of it there is to see — in a game
		// whose whole subject is watching a hull come apart, and with modules
		// now flying off it, that is backwards. Light landing on a surface is
		// reflected by that surface, which is also why a flash on the albedo
		// picks out the seams and the holes instead of erasing them.
		lit += u_flash_col * u_flash * (0.22 + 0.80 * out_col.rgb);

		// ── the module the pixel belongs to ──
		//
		// Sampled with an explicit LOD of zero. The grid is one texel per module
		// and the cells are sixteen pixels across, so a mipmapped fetch would
		// blend a wounded module with its healthy neighbour and the boundary
		// between them — which is the whole thing being drawn — would arrive as a
		// gradient instead of an edge.
		if (u_has_mask && u_hurt) {
			// VERTEX is a vec3 in Godot's canvas dialect and the arithmetic
			// here is two-dimensional: the third component is zero and taking
			// .xy of it is what makes the types meet. Found by compiling the
			// shader offline rather than by launching the game — see
			// tools/check-shader.py.
			cell = (VERTEX.xy - u_mask_origin) / u_mask_scale;
			m = textureLod(u_mask_tex, (cell + 0.5) / u_grid, 0.0);
			bool inside = cell.x >= 0.0 && cell.y >= 0.0 && cell.x < u_grid.x && cell.y < u_grid.y;
			cell_known = inside;
			// The pristine copy is *not* mixed back in, and it was, twice.
			//
			// The first version brought the clean plate back for a wounded
			// module and erased it for a dead one. Measured against C on four
			// wounded hulls: erasing removed 537, 171 and 167 pixels C still
			// paints, and the restore replaced thousands more. The reason is the
			// same for both — C paints a wound *over* what is already there and
			// takes away whatever it takes away, and the cell-level numbers say
			// there is no rule to it: on one hull the dead modules lose a third
			// of their paint (42% against 74% clean), on another they lose
			// nothing at all (171 pixels against 171). A renderer cannot invent
			// what a module's absence means in pixels when the bake does not know
			// either.
			//
			// So C's pixels are drawn as they are and the grid is used only for
			// what it can answer: which pixels are a wounded module, so the soot
			// and the embers land on the right plate. The `u_before_tex` uniform
			// stays — the port of C's damage passes needs it, and it costs one
			// texture to keep it bound.
			// `m.r > 0` is not decoration. A grid cell with no module in it
			// writes nothing, and the drawn hulls are irregular: a wedge tapers,
			// so most of the corners of the grid hold no module at all, and the
			// mask says zero for every one of them. Treating that zero as a hole
			// would erase the corners of the picture — measured, five cells of
			// the player's cruiser and twenty-seven of an interceptor's — which
			// is the mask deleting artwork the hull legitimately has.
			bool module = inside && m.r > 0.0;
			// A dead module is *not* erased here, and that is a measured decision
			// rather than an omission.
			//
			// The first version discarded every pixel of a module the mask calls
			// dead, on the reasoning that the artifact is the truth about holes.
			// Measured against what C painted on three wounded hulls out of a
			// live fight: 537, 171 and 167 pixels erased that C still draws —
			// because C does not erase a module on death either. It repaints the
			// hull with that module's plating gone, and neighbouring plating and
			// the outline pass then cover much of the cell. The mask knows which
			// modules died; it does not know which of their pixels survived the
			// repaint, and on the evidence most of them do.
			//
			// So C's artwork stays the authority on where the holes are, and the
			// grid is used for what it can actually answer: which pixels belong
			// to a module that has been hit, and how badly. Making the shader the
			// authority on holes means porting C's five damage passes — the spike
			// did exactly that, byte for byte, and it is the rest of item 0.5.
			if (module && m.b > 0.02) {
				// The wound itself: soot where it has been hit, in proportion to
				// how much of the module is gone, and embers at the hottest end.
				// The live plume of a burning hull is added on top of this
				// because `u_burn` is the ship's own state and this is one plate.
				float gone = 1.0 - m.g;
				// The rim of the wound, in the module's own pixels: bright in the
				// last few texels before the cell boundary.
				vec2 in_cell = fract(cell);
				vec2 edge = min(in_cell, 1.0 - in_cell);
				float rim = 1.0 - smoothstep(0.0, 0.28, min(edge.x, edge.y));
				float heat = gone * gone;
				lit = mix(lit, u_soot * (0.5 + 0.5 * out_col.rgb), gone * 0.75);
				vec2 px = VERTEX.xy;
				float h1 = fract(sin(dot(px, vec2(12.9898, 78.233))) * 43758.5453);
				float h2 = fract(sin(dot(px, vec2(39.3468, 11.135))) * 24634.6345);
				float flick = smoothstep(0.45, 0.95, h1) * (0.4 + 0.6 * h2);
				lit += u_ember * (heat * (0.20 + 0.55 * rim) + u_burn * 0.35) * (0.5 + 1.2 * flick);
			}
		}

		// The charred edge: soot inside the rim of every hole, and a thin line
		// of embers along it. Drawn before the fuse, which is layered on top.
		//
		// The flicker is a hash of the fragment's own position in pixels, so it
		// is stable frame to frame and the same seed still draws the same PNG —
		// a TIME-driven flicker here would have broken the one rule this whole
		// renderer is built on.
		//
		// And it is scaled by the *damage* and not only by the fire, which was
		// the first version's mistake and the reason a hull with a section shot
		// away had no charring on the break at all. `u_burn` says how hard the
		// ship is burning; a hull that has just lost its bow is not burning
		// anywhere near as hard as one that is about to come apart, and the
		// break is exactly where the player looks. Where there is a mask, the
		// wound in the cell under this pixel is the right measure; where there is
		// not — a debris shard, an unclaimed cell — the ship's own burn is all
		// there is to go on, which is what it always was.
		if (u_charred && (u_burn > 0.02 || (u_hurt && cell_known && m.b > 0.02))) {
			float edge = edge_of(TEXTURE, UV, TEXTURE_PIXEL_SIZE, out_col.a);
			if (edge > 0.01) {
				float wound = (u_hurt && cell_known) ? max(1.0 - m.g, m.b) : 0.0;
				float wear = edge * max(u_burn, wound);
				// Soot first, and it darkens what it lands on rather than
				// covering it, so the ship's own colour still reads through.
				lit = mix(lit, u_soot * (0.55 + 0.45 * out_col.rgb), wear * 0.85);
				// Then the embers, on a narrower band again: a rim, not a glow.
				vec2 px = VERTEX.xy;
				float h1 = fract(sin(dot(px, vec2(12.9898, 78.233))) * 43758.5453);
				float h2 = fract(sin(dot(px, vec2(39.3468, 11.135))) * 24634.6345);
				float hot = smoothstep(0.35, 0.95, h1) * (0.35 + 0.65 * h2);
				lit += u_ember * (wear * wear * hot * (0.55 + 1.4 * max(u_burn, wound)));
			}
		}

		// The last second. `heat` is how far into the fuse the hull is, so the
		// light grows, whitens and quickens as the breakup approaches.
		if (u_fuse > 0.0) {
			float heat = 1.0 - u_fuse;
			// Phase rather than time: this is a function of the snapshot alone,
			// so the same seed still produces the same PNG. It starts at about
			// 1.4 Hz and ends near 11 Hz — a throb that turns into a stutter,
			// which is the difference between a warning and a countdown.
			float phase = u_fuse * (10.0 + 34.0 * heat);
			float pulse = 0.62 + 0.38 * sin(phase);
			// Where the light shows first. A flat texel has n.z = 1 and glows
			// least; a steep one is a plate edge, a seam or the rim of a hole,
			// and glows most. A hull lit evenly would just be a brightness
			// slider, so the seams carry most of the term.
			float seams = clamp((1.0 - n.z) * 2.5, 0.0, 1.0);
			float mask = mix(1.0, seams, 0.65) * out_col.a;
			lit += mix(u_fuse_cool, u_fuse_hot, heat) * ((0.35 + 0.75 * heat) * pulse * mask);
		}

		COLOR = vec4(lit, out_col.a);
	}
}
