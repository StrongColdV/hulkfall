shader_type canvas_item;

// Wreckage: a piece cut out of a hull, with a glowing broken edge.
//
// The C renderer cuts a shard out of the damaged hull's own pixels, which means
// the break it leaves is whatever the cut happened to cross — a clean slice
// through plating, with no sign that anything broke. On a field full of shards
// that reads as debris someone scattered rather than as a ship that came apart,
// and it is half of what the player described as "куски просто разбиваются".
//
// The other half is that a shard is *hot*. It was inside a ship that was burning
// when it left, and the flight from the wreck to where it drifts is a second or
// two long, so the edge of the break should still be glowing by the time the
// player sees it. That glow is the only thing on screen that says how long ago
// the piece came off.
//
// Two effects, then, and both of them want the same piece of knowledge: which
// pixels are the break. Nothing crosses the bridge to say so — a shard has no
// module grid, and it does not need one, because the break is exactly the pixels
// that are *not* there. The alpha channel is the cut.
//
// Deliberately unlit, like everything else on the wreckage layer: a shard that
// caught the sun would compete with the living hulls for attention, and half the
// point of wreckage going dark is that the fight moves on.

// How hot the piece still is, from the snapshot's own burn counter, and the
// tint the debris layer already applies for cooling. The tint could not carry
// the glow on its own: it multiplies, so a shard that is already dark stays dark
// however red it is made.
uniform float u_burn : hint_range(0.0, 1.0) = 0.0;
uniform vec4 u_modulate : source_color = vec4(1.0, 1.0, 1.0, 1.0);
uniform vec3 u_soot : source_color = vec3(0.16, 0.12, 0.11);
uniform vec3 u_ember : source_color = vec3(1.0, 0.38, 0.08);

// How much of the neighbourhood is missing, weighted towards the near
// neighbours. The sampler is handed in because TEXTURE exists only inside
// fragment(); a helper that reaches for it does not compile.
float brokenness(sampler2D src, vec2 uv, vec2 texel, float own) {
	float a1 = texture(src, uv + vec2(texel.x, 0.0)).a;
	float a2 = texture(src, uv - vec2(texel.x, 0.0)).a;
	float a3 = texture(src, uv + vec2(0.0, texel.y)).a;
	float a4 = texture(src, uv - vec2(0.0, texel.y)).a;
	float a5 = texture(src, uv + vec2(texel.x, texel.y)).a;
	float a6 = texture(src, uv - vec2(texel.x, texel.y)).a;
	float a7 = texture(src, uv + vec2(texel.x, -texel.y)).a;
	float a8 = texture(src, uv - vec2(texel.x, -texel.y)).a;
	// The four edge neighbours decide whether this is a boundary at all; the
	// diagonals only make the boundary ragged, which is what stops the break
	// from being a one-pixel outline.
	float edge = 4.0 - (a1 + a2 + a3 + a4);
	float diag = 4.0 - (a5 + a6 + a7 + a8);
	return clamp((edge + diag * 0.35) * own * 0.35, 0.0, 1.0);
}

void fragment() {
	vec4 tex = texture(TEXTURE, UV);
	vec4 out_col = tex * u_modulate;
	if (out_col.a <= 0.02) {
		COLOR = out_col;
	} else {
		float cut = brokenness(TEXTURE, UV, TEXTURE_PIXEL_SIZE, tex.a);
		if (cut > 0.01) {
			// Soot inside the cut, scaled by how hot the piece still is: a cold
			// shard is simply dark there, a fresh one is blackened and lit.
			float heat = clamp(u_burn * 1.4, 0.0, 1.0);
			out_col.rgb = mix(out_col.rgb, u_soot, cut * (0.35 + 0.45 * heat));
			// And the embers, on a narrower band again, with a per-fragment
			// hash for a flicker that is stable frame to frame: the same seed
			// still has to draw the same PNG.
			vec2 px = VERTEX.xy;
			float h1 = fract(sin(dot(px, vec2(12.9898, 78.233))) * 43758.5453);
			float h2 = fract(sin(dot(px, vec2(39.3468, 11.135))) * 24634.6345);
			float fleck = smoothstep(0.55, 0.98, h1) * (0.45 + 0.55 * h2);
			float glow = cut * cut * heat * (0.35 + 0.9 * fleck);
			// Added rather than mixed, so it reads on a shard that is already
			// bright and does not merely tint one that is not.
			out_col.rgb += u_ember * glow;
			out_col.a = min(1.0, out_col.a + glow * 0.35);
		}
		COLOR = out_col;
	}
}
