shader_type canvas_item;
// damage.gdshader — the C renderer's damage passes, per pixel, on the GPU.
//
// Every formula here is transcribed from src/game/damage.c and every
// rasterisation rule from SDL 3.4.16's software renderer, because the picture
// has to match wreck_c.png and not merely resemble it. The pieces that matter:
//
//   * SDL_SW_FillTriangle snaps each vertex with (int) truncation, works in
//     1/16-pixel fixed point, tests the pixel centre against all three edges
//     with the top-left rule, and interpolates the colour with a truncating
//     integer division. All of that is integer arithmetic, so it is done here
//     in int, exactly.
//   * A filled triangle is drawn into a scratch surface and then blitted, so
//     the blend is ALPHA_BLEND_CHANNEL from SDL_blit.h, not a float mix.
//   * A "fan" is n separate triangles, each blended on its own.
//   * Lines go through SDL_BlendLines: truncate the endpoints, clip to the
//     sprite, Bresenham, and blend each pixel with DRAW_SETPIXEL_BLEND
//     (premultiply by alpha with a truncating /255).
//
// The passes are in damage.c's order, and the order is load-bearing: the
// erases in pass 3 destroy whatever is under them, and the splits in pass 4
// must not be cut in half by a neighbour's hole. A fragment can only be
// touched by a module within one cell of it, so the three-by-three cell
// neighbourhood is the whole world; the modules are sorted by index because
// that is the order the C renderer draws them in.

render_mode blend_disabled, unshaded;

// ── the hull's own numbers ──────────────────────────────────────────────────
uniform sampler2D hull_tex : filter_nearest, repeat_disable;
uniform sampler2D mods_tex : filter_nearest, repeat_disable;
uniform sampler2D hash_tex : filter_nearest, repeat_disable;
uniform sampler2D state_tex : filter_nearest, repeat_disable;

uniform vec2 sprite_size = vec2(76.0, 156.0);
uniform int grid_w = 7;
uniform int grid_h = 17;
uniform int px_per_cell = 8;
uniform int margin = 10;
uniform float rim_px = 1.4;
// material != HF_MAT_FLESH; false switches the palette to wounds.
uniform bool metal = true;
// Debug only: stop after this pass, so an intermediate state can be compared
// with the C model's per-pass dump. 4 is the finished picture.
uniform int stop_pass = 4;
// HF_WHITE_F, the tint hf_sprite_draw blits the clean hull through, in bytes:
// round(0.925*255) = 236, round(0.941*255) = 240, round(0.973*255) = 248.
uniform vec3 hull_mod = vec3(236.0, 240.0, 248.0);

// ── spike section 5's slot table ────────────────────────────────────────────
const int H_BORE = 0;    // 11
const int H_BITE = 11;   //  9
const int H_SPLIT_A = 20;
const int H_SPLIT_B = 21;
const int H_RIB = 22;
const int H_BEND_A = 23;
const int H_BEND_B = 24;
const int H_SOOT = 25;   //  9
const int H_SOOT2 = 34;  //  9
const int H_HEAT = 43;   //  9
// HF_SPIKE_SLOT_SCAR = 52: the raw hf_mod_hash(seed, idx), little-endian, four
// bytes. Two places use it directly instead of through a derived stream, so it
// is baked rather than hashed here.
const int H_SCAR = 52;

const int SEG_BORE = 11;
const int SEG_BITE = 9;
const int SEG_SOOT = 9;
// Fan point arrays are all this long so one function signature can take either.
const int SEG_MAX = 11;
const float SPIKE_TAU = 6.2831853;

// ── texture bytes ───────────────────────────────────────────────────────────
int fetch_byte(sampler2D tex, ivec2 at, int ch) {
	vec4 v = texelFetch(tex, at, 0);
	if (ch == 0) {
		return int(v.r * 255.0 + 0.5);
	} else if (ch == 1) {
		return int(v.g * 255.0 + 0.5);
	} else if (ch == 2) {
		return int(v.b * 255.0 + 0.5);
	}
	return int(v.a * 255.0 + 0.5);
}

// hash.png: slot o lives in texel o/4, channel o%4. Never recomputed here —
// hf_mod_hash is 64-bit and seeded with the design seed, which is not exported.
int h_slot(int m, int slot) {
	return fetch_byte(hash_tex, ivec2(slot >> 2, m), slot & 3);
}

// The raw per-module hash, as the C renderer's uint32_t.
uint scar_hash(int m) {
	// Godot's shader language wants the shift amount to be a uint as well.
	return uint(h_slot(m, H_SCAR)) | (uint(h_slot(m, H_SCAR + 1)) << uint(8)) |
		(uint(h_slot(m, H_SCAR + 2)) << uint(16)) | (uint(h_slot(m, H_SCAR + 3)) << uint(24));
}

int state_alive(int m) {
	return fetch_byte(state_tex, ivec2(m, 0), 0);
}
int state_vis(int m) {
	return fetch_byte(state_tex, ivec2(m, 0), 1);
}
int state_marks(int m) {
	return fetch_byte(state_tex, ivec2(m, 0), 2);
}

// mods.png: R = index + 1, 0 = no module. C's division truncates toward zero,
// which is also what puts a pixel in the margin into column 0 rather than -1.
int trunc_div(int a, int b) {
	return (a < 0) ? -((-a) / b) : (a / b);
}

int mod_at(ivec2 at) {
	int w = int(sprite_size.x);
	int h = int(sprite_size.y);
	if (at.x < 0 || at.y < 0 || at.x >= w || at.y >= h) {
		return -1;
	}
	return fetch_byte(mods_tex, at, 0) - 1;
}

int cell_module(ivec2 cell) {
	if (cell.x < 0 || cell.y < 0 || cell.x >= grid_w || cell.y >= grid_h) {
		return -1;
	}
	return mod_at(ivec2(margin + cell.x * px_per_cell, margin + cell.y * px_per_cell));
}

// spike section 2's neighbour order: NW N NE W E SW S SE.
int nbr_dx(int k) {
	return (k == 0 || k == 3 || k == 5) ? -1 : ((k == 2 || k == 4 || k == 7) ? 1 : 0);
}
int nbr_dy(int k) {
	return (k <= 2) ? -1 : ((k >= 5) ? 1 : 0);
}
int nbr_module(ivec2 cell, int k) {
	return cell_module(cell + ivec2(nbr_dx(k), nbr_dy(k)));
}
bool nbr_alive(ivec2 cell, int k) {
	int m = nbr_module(cell, k);
	return m >= 0 && state_alive(m) > 0;
}

// "pixel is living hull": damage.c's pixel_is_living_hull, through the map.
bool living_hull(float x, float y) {
	int m = mod_at(ivec2(int(x), int(y)));
	return m >= 0 && state_alive(m) > 0;
}

// ── SDL's arithmetic ────────────────────────────────────────────────────────
// ALPHA_BLEND_CHANNEL from SDL_blit.h.
int ab_channel(int sC, int dC, int sA) {
	int x = (sC - dC) * sA + dC * 255;
	x += 1;
	x += x >> 8;
	return x >> 8;
}

// The tmp->dst blit of one filled triangle.
void blend_over(inout ivec4 dst, ivec4 s) {
	if (s.a == 0) {
		return;
	}
	dst = ivec4(ab_channel(s.r, dst.r, s.a), ab_channel(s.g, dst.g, s.a),
		ab_channel(s.b, dst.b, s.a), ab_channel(255, dst.a, s.a));
}

// DRAW_MUL + DRAW_SETPIXEL_BLEND: SDL_BlendPoint / SDL_BlendLines.
void blend_point(inout ivec4 dst, ivec4 c) {
	int a = c.a;
	int pr = (c.r * a) / 255;
	int pg = (c.g * a) / 255;
	int pb = (c.b * a) / 255;
	int inva = 255 - a;
	dst = ivec4((inva * dst.r) / 255 + pr, (inva * dst.g) / 255 + pg,
		(inva * dst.b) / 255 + pb, (inva * dst.a) / 255 + a);
}

// ── SDL_SW_FillTriangle ─────────────────────────────────────────────────────
// SW_QueueGeometry: (int)(xy * scale), then trianglepoint_2_fixedpoint (<<4).
ivec2 f2fix(vec2 v) {
	return ivec2(int(v.x), int(v.y)) << 4;
}

int crossv(ivec2 a, ivec2 b, ivec2 p) {
	return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

bool top_left(ivec2 a, ivec2 b, bool clockwise) {
	if (clockwise) {
		if (a.y == b.y && a.x < b.x) {
			return true;
		}
		return b.y < a.y;
	}
	if (a.y == b.y && b.x < a.x) {
		return true;
	}
	return a.y < b.y;
}

// Covered? If so, the barycentric weights and the (positive) area come back.
bool triangle_w(ivec2 d0, ivec2 d1, ivec2 d2, ivec2 pt, out int area, out int w0,
		out int w1, out int w2) {
	area = crossv(d0, d1, d2);
	if (area == 0) {
		return false;
	}
	bool clockwise = area > 0;
	if (area < 0) {
		area = -area;
	}
	ivec2 t = (pt << 4) + ivec2(8); // the middle of the pixel
	w0 = crossv(d1, d2, t);
	w1 = crossv(d2, d0, t);
	w2 = crossv(d0, d1, t);
	if (!clockwise) {
		w0 = -w0;
		w1 = -w1;
		w2 = -w2;
	}
	int b0 = top_left(d1, d2, clockwise) ? 0 : -1;
	int b1 = top_left(d2, d0, clockwise) ? 0 : -1;
	int b2 = top_left(d0, d1, clockwise) ? 0 : -1;
	return w0 + b0 >= 0 && w1 + b1 >= 0 && w2 + b2 >= 0;
}

void fan_triangle(inout ivec4 dst, vec2 p0, vec2 p1, vec2 p2, ivec4 c0, ivec4 c1,
		ivec4 c2, ivec2 pt) {
	int area, w0, w1, w2;
	if (!triangle_w(f2fix(p0), f2fix(p1), f2fix(p2), pt, area, w0, w1, w2)) {
		return;
	}
	ivec4 c;
	if (c0 == c1 && c1 == c2) {
		c = c0;
	} else {
		c = ivec4((w0 * c0.r + w1 * c1.r + w2 * c2.r) / area,
			(w0 * c0.g + w1 * c1.g + w2 * c2.g) / area,
			(w0 * c0.b + w1 * c1.b + w2 * c2.b) / area,
			(w0 * c0.a + w1 * c1.a + w2 * c2.a) / area);
	}
	blend_over(dst, c);
}

// Pass 3 writes straight through: SDL_BLENDMODE_NONE, so a hole is a hole.
void erase_triangle(inout ivec4 dst, vec2 p0, vec2 p1, vec2 p2, ivec2 pt) {
	int area, w0, w1, w2;
	if (!triangle_w(f2fix(p0), f2fix(p1), f2fix(p2), pt, area, w0, w1, w2)) {
		return;
	}
	dst = ivec4(0);
}

// hf_fan: the hub is the centroid of the perimeter points, and each of the n
// triangles is drawn and blended on its own.
void fan_flat(inout ivec4 dst, vec2 pts[SEG_MAX], int n, ivec4 colour, ivec2 pt) {
	vec2 hub = vec2(0.0);
	for (int i = 0; i < n; i++) {
		hub += pts[i];
	}
	hub /= float(n);
	for (int i = 0; i < n; i++) {
		fan_triangle(dst, hub, pts[i], pts[(i + 1) % n], colour, colour, colour, pt);
	}
}

void fan_erase(inout ivec4 dst, vec2 pts[SEG_MAX], int n, ivec2 pt) {
	vec2 hub = vec2(0.0);
	for (int i = 0; i < n; i++) {
		hub += pts[i];
	}
	hub /= float(n);
	for (int i = 0; i < n; i++) {
		erase_triangle(dst, hub, pts[i], pts[(i + 1) % n], pt);
	}
}

// soot_patch: a ring of `edge` around a `core` hub, so every triangle is a
// radial gradient sampled by SDL's barycentric interpolation.
void soot_patch(inout ivec4 dst, int m, int slot0, float cx, float cy, float r,
		float squash, ivec4 core, ivec4 edge, ivec2 pt) {
	vec2 pts[SEG_SOOT];
	for (int i = 0; i < SEG_SOOT; i++) {
		float a = SPIKE_TAU * float(i) / float(SEG_SOOT);
		float k = 0.74 + 0.52 * float(h_slot(m, slot0 + i)) / 255.0;
		pts[i] = vec2(cx + cos(a) * r * k, cy + sin(a) * r * k * squash);
	}
	vec2 hub = vec2(0.0);
	for (int i = 0; i < SEG_SOOT; i++) {
		hub += pts[i];
	}
	hub /= float(SEG_SOOT);
	for (int i = 0; i < SEG_SOOT; i++) {
		fan_triangle(dst, hub, pts[i], pts[(i + 1) % SEG_SOOT], core, edge, edge, pt);
	}
}

// ── SDL_BlendLines ──────────────────────────────────────────────────────────
// SDL_GetRectAndLineIntersection against the whole sprite, in place.
bool clip_line(inout int x1, inout int y1, inout int x2, inout int y2) {
	int left = 0;
	int top = 0;
	int right = int(sprite_size.x) - 1;
	int bottom = int(sprite_size.y) - 1;
	if ((x1 < left && x2 < left) || (x1 > right && x2 > right) ||
			(y1 < top && y2 < top) || (y1 > bottom && y2 > bottom)) {
		return false;
	}
	if (x1 < left) {
		y1 += (y2 - y1) * (left - x1) / (x2 - x1);
		x1 = left;
	} else if (x1 > right) {
		y1 += (y2 - y1) * (right - x1) / (x2 - x1);
		x1 = right;
	}
	if (x2 < left) {
		y2 += (y1 - y2) * (left - x2) / (x1 - x2);
		x2 = left;
	} else if (x2 > right) {
		y2 += (y1 - y2) * (right - x2) / (x1 - x2);
		x2 = right;
	}
	if (y1 < top) {
		x1 += (x2 - x1) * (top - y1) / (y2 - y1);
		y1 = top;
	} else if (y1 > bottom) {
		x1 += (x2 - x1) * (bottom - y1) / (y2 - y1);
		y1 = bottom;
	}
	if (y2 < top) {
		x2 += (x1 - x2) * (top - y2) / (y1 - y2);
		y2 = top;
	} else if (y2 > bottom) {
		x2 += (x1 - x2) * (bottom - y2) / (y1 - y2);
		y2 = bottom;
	}
	return true;
}

// hf_line -> SDL_RenderLine -> SW_QueueDrawPoints ((int) truncation) ->
// SDL_BlendLines -> BLINE.
void draw_line(inout ivec4 dst, vec2 a, vec2 b, ivec4 c, ivec2 pt) {
	int x1 = int(a.x);
	int y1 = int(a.y);
	int x2 = int(b.x);
	int y2 = int(b.y);
	// The queued points are these, before clipping; SDL_BlendLines decides
	// whether to draw the last one again by comparing the two of them, so a
	// line whose endpoints truncate to the same pixel draws nothing at all.
	int sx = x1;
	int sy = y1;
	int ex = x2;
	int ey = y2;
	if (!clip_line(x1, y1, x2, y2)) {
		return;
	}
	// draw_end is true only when the line was clipped, in which case the
	// endpoint SDL_BlendLines draws afterwards is off-surface anyway.
	bool draw_end = (x2 != ex || y2 != ey);
	int deltax = abs(x2 - x1);
	int deltay = abs(y2 - y1);
	int numpixels, d, dinc1, dinc2, xinc1, xinc2, yinc1, yinc2;
	if (deltax >= deltay) {
		numpixels = deltax + 1;
		d = 2 * deltay - deltax;
		dinc1 = deltay * 2;
		dinc2 = (deltay - deltax) * 2;
		xinc1 = 1;
		xinc2 = 1;
		yinc1 = 0;
		yinc2 = 1;
	} else {
		numpixels = deltay + 1;
		d = 2 * deltax - deltay;
		dinc1 = deltax * 2;
		dinc2 = (deltax - deltay) * 2;
		xinc1 = 0;
		xinc2 = 1;
		yinc1 = 1;
		yinc2 = 1;
	}
	if (x1 > x2) {
		xinc1 = -xinc1;
		xinc2 = -xinc2;
	}
	if (y1 > y2) {
		yinc1 = -yinc1;
		yinc2 = -yinc2;
	}
	int x = x1;
	int y = y1;
	if (!draw_end) {
		numpixels -= 1;
	}
	for (int i = 0; i < numpixels; i++) {
		if (x == pt.x && y == pt.y) {
			blend_point(dst, c);
			break;
		}
		if (d < 0) {
			d += dinc1;
			x += xinc1;
			y += yinc1;
		} else {
			d += dinc2;
			x += xinc2;
			y += yinc2;
		}
	}
	// SDL_BlendLines draws the last point again with SDL_BlendPoint, but only
	// when the two queued points differ.
	if ((ex != sx || ey != sy) && ex == pt.x && ey == pt.y) {
		blend_point(dst, c);
	}
}

// ── damage.c, pass by pass ──────────────────────────────────────────────────
ivec4 icol(int r, int g, int b, int a) {
	return ivec4(r, g, b, a);
}

// module_hit_direction: where the hits came from, averaged.
int hit_direction(int m, int marks, out vec2 dir) {
	float x = 0.0;
	float y = 0.0;
	int marked = 0;
	for (int oct = 0; oct < 8; oct++) {
		if ((marks & (1 << oct)) == 0) {
			continue;
		}
		float a = -3.14159265 + (float(oct) + 0.5) * 0.78539816;
		x += cos(a);
		y += sin(a);
		marked++;
	}
	if (marked == 0) {
		// Hurt by a blast without ever being hit: burn from a hash direction,
		// so the plate still looks damaged instead of uniformly grey.
		float a = float(scar_hash(m) % 628u) * 0.01;
		x = cos(a);
		y = sin(a);
		marked = 1;
	}
	float len = sqrt(x * x + y * y);
	if (len > 1e-4) {
		x /= len;
		y /= len;
	}
	dir = vec2(x, y);
	return marked;
}

// draw_module_scar, the metal half.
void draw_module_scar(inout ivec4 dst, int m, ivec2 cell, int tier, int step,
		ivec2 pt) {
	if (tier <= 0 && step <= 0) {
		return;
	}
	float c = float(px_per_cell);
	vec2 dir;
	int marked = hit_direction(m, state_marks(m), dir);
	float cx = float(margin + cell.x * px_per_cell) + c * 0.5;
	float cy = float(margin + cell.y * px_per_cell) + c * 0.5;
	float surrounded = float(marked) / 8.0;

	if (metal) {
		// Soot: the quiet layer, drawn under everything else.
		int a = 88 + 26 * tier + 8 * step + int(22.0 * surrounded);
		float r = c * (0.28 + 0.05 * float(tier + step) + 0.05 * surrounded);
		soot_patch(dst, m, H_SOOT, cx + dir.x * c * 0.18, cy + dir.y * c * 0.18, r,
			0.86, icol(20, 14, 11, min(a, 165)), icol(20, 14, 11, 0), pt);
		// A hotter stain where the rounds went in.
		soot_patch(dst, m, H_SOOT2, cx + dir.x * c * 0.30, cy + dir.y * c * 0.30,
			c * (0.19 + 0.05 * float(step)), 0.9, icol(10, 7, 6, 96 + 18 * tier),
			icol(10, 7, 6, 0), pt);
	} else {
		int a = 118 + 30 * tier + 10 * step;
		float r = c * (0.28 + 0.06 * float(tier + step) + 0.05 * surrounded);
		soot_patch(dst, m, H_SOOT, cx + dir.x * c * 0.18, cy + dir.y * c * 0.18, r,
			0.8, icol(84, 10, 20, a), icol(52, 6, 14, 0), pt);
		draw_line(dst, vec2(cx + dir.x * c * 0.34 - 1.4, cy + dir.y * c * 0.34 - 1.6),
			vec2(cx + dir.x * c * 0.05 + 1.2, cy + dir.y * c * 0.05 - 1.8),
			icol(232, 168, 176, 120 + 22 * tier), pt);
		uint h = scar_hash(m);
		for (int k = 0; k < 1 + tier / 2; k++) {
			// Two runs sliding aft out of the wound. A wound that does not run
			// is a decal.
			float ox = ((k == 0) ? -1.6 : 1.5) + float((h >> uint(k * 5)) % 3u) - 1.0;
			float y0 = cy + dir.y * c * 0.22 + 1.0;
			draw_line(dst, vec2(cx + ox, y0), vec2(cx + ox + 0.4, y0 + 1.6 + 0.9 * float(step)),
				icol(120, 14, 26, 150), pt);
		}
		if (tier >= 2) {
			draw_line(dst, vec2(cx - dir.x * c * 0.30 - 1.0, cy - dir.y * c * 0.30),
				vec2(cx - dir.x * c * 0.30 + 1.0, cy - dir.y * c * 0.30 + 1.0),
				icol(196, 168, 170, 110), pt);
		}
	}
}

// bore_geometry: the hole a dead module leaves, and the charred lip around it.
void bore_points(int m, ivec2 cell, out vec2 bore[SEG_MAX], out vec2 charred[SEG_MAX]) {
	float cx = float(margin + cell.x * px_per_cell) + float(px_per_cell) * 0.5;
	float cy = float(margin + cell.y * px_per_cell) + float(px_per_cell) * 0.5;
	int dead_nbrs = 0;
	int live_nbrs = 0;
	for (int k = 0; k < 8; k++) {
		int nb = nbr_module(cell, k);
		if (nb < 0) {
			continue;
		}
		if (state_alive(nb) > 0) {
			live_nbrs++;
		} else {
			dead_nbrs++;
		}
	}
	int total = dead_nbrs + live_nbrs;
	float openness = total > 0 ? float(dead_nbrs) / float(total) : 0.0;
	for (int i = 0; i < SEG_BORE; i++) {
		float a = SPIKE_TAU * float(i) / float(SEG_BORE);
		float ca = cos(a);
		float sa = sin(a);
		float k = 0.90 + 0.22 * float(h_slot(m, H_BORE + i)) / 255.0;
		// An isolated hit is a round puncture; a surrounded cell removes itself.
		float circle_r = float(px_per_cell) * (0.42 + 0.10 * openness) * k;
		float square_r = float(px_per_cell) * 0.54 / max(abs(ca), abs(sa));
		float r = circle_r + (square_r - circle_r) * openness;
		float rc = r + rim_px;
		float rcx = cx + ca * rc;
		float rcy = cy + sa * rc;
		bore[i] = vec2(cx + ca * r, cy + sa * r);
		// Scorch goes on metal, not on vacuum.
		charred[i] = living_hull(rcx, rcy) ? vec2(rcx, rcy) : bore[i];
	}
}

// live_bite: what has been blown off a module that is still alive.
bool bite_points(int m, ivec2 cell, int tier, int step, out vec2 bite[SEG_MAX],
		out vec2 rim[SEG_MAX], out vec2 centre, out float radius) {
	centre = vec2(0.0);
	radius = 0.0;
	if (tier <= 0) {
		return false;
	}
	float c = float(px_per_cell);
	float ox = 0.0;
	float oy = 0.0;
	int open = 0;
	for (int k = 0; k < 8; k++) {
		if (nbr_module(cell, k) >= 0) {
			continue;
		}
		// damage.c's NX/NY: the eight unit steps, so an axis step is 1 and a
		// diagonal one is 0.7071.
		int dx = nbr_dx(k);
		int dy = nbr_dy(k);
		if (dx != 0) {
			ox += (dy != 0) ? ((dx < 0) ? -0.7071 : 0.7071) : ((dx < 0) ? -1.0 : 1.0);
		}
		if (dy != 0) {
			oy += (dx != 0) ? ((dy < 0) ? -0.7071 : 0.7071) : ((dy < 0) ? -1.0 : 1.0);
		}
		open++;
	}
	float push;
	float r;
	if (open > 0) {
		float l = sqrt(ox * ox + oy * oy) + 1e-4;
		ox /= l;
		oy /= l;
		push = c * 0.38;
		r = c * ((tier >= 3) ? 0.44 : ((tier >= 2) ? 0.30 : 0.17));
	} else {
		// Interior plate has to be opened further before it is worth a hole.
		if (tier < 2) {
			return false;
		}
		vec2 dir;
		hit_direction(m, state_marks(m), dir);
		ox = dir.x;
		oy = dir.y;
		push = c * 0.15;
		r = c * ((tier >= 3) ? 0.30 : 0.17);
	}
	float cx = float(margin + cell.x * px_per_cell) + c * 0.5 + ox * push;
	float cy = float(margin + cell.y * px_per_cell) + c * 0.5 + oy * push;
	float grow = 0.82 + 0.14 * float(step);
	for (int i = 0; i < SEG_BITE; i++) {
		float a = SPIKE_TAU * float(i) / float(SEG_BITE);
		float k = (0.76 + 0.48 * float(h_slot(m, H_BITE + i)) / 255.0) * grow;
		float bx = cx + cos(a) * r * k;
		float by = cy + sin(a) * r * k * 0.94;
		bite[i] = vec2(bx, by);
		float rx = cx + cos(a) * (r * k + rim_px);
		float ry = cy + sin(a) * (r * k * 0.94 + rim_px);
		rim[i] = living_hull(rx, ry) ? vec2(rx, ry) : bite[i];
	}
	centre = vec2(cx, cy);
	radius = r * grow;
	return true;
}

// draw_module_splits: ribs behind a bite, the splits, and the heat in them.
void draw_module_splits(inout ivec4 dst, int m, ivec2 cell, int tier, int step,
		bool bitten, vec2 bc, float br, ivec2 pt) {
	if (tier < 1 && step <= 0) {
		return;
	}
	float c = float(px_per_cell);
	float cx = float(margin + cell.x * px_per_cell) + c * 0.5;
	float cy = float(margin + cell.y * px_per_cell) + c * 0.5;
	float bx = bitten ? bc.x : cx;
	float by = bitten ? bc.y : cy;

	if (bitten) {
		// The frame behind a bite: a hole with ribs across it is a hull coming
		// apart rather than a puncture.
		ivec4 rib = metal ? icol(206, 214, 228, 150) : icol(214, 200, 178, 150);
		float a = SPIKE_TAU * float(h_slot(m, H_RIB)) / 255.0;
		float dx = cos(a);
		float dy = sin(a);
		for (int k = -1; k <= 1; k++) {
			float ox = -dy * float(k) * br * 0.42;
			float oy = dx * float(k) * br * 0.42;
			draw_line(dst, vec2(bx + ox - dx * br * 0.62, by + oy - dy * br * 0.62),
				vec2(bx + ox + dx * br * 0.62, by + oy + dy * br * 0.62), rib, pt);
		}
	}

	if (tier < 2 && step < 3) {
		return;
	}

	for (int k = 0; k < 2; k++) {
		float n = float(h_slot(m, k == 0 ? H_SPLIT_A : H_SPLIT_B));
		float a = SPIKE_TAU * n / 255.0;
		float dx = cos(a);
		float dy = sin(a);
		float ppx = -dy;
		float ppy = dx;
		float inner = bitten ? br * 0.7 : c * 0.10;
		float outer = c * (0.34 + 0.06 * float(tier + step));
		float bend = (float(h_slot(m, k == 0 ? H_BEND_A : H_BEND_B)) / 100.0 - 1.0) * c * 0.20;
		float x0 = bx + dx * inner;
		float y0 = by + dy * inner;
		float x1 = bx + dx * (inner + outer) * 0.5 + ppx * bend;
		float y1 = by + dy * (inner + outer) * 0.5 + ppy * bend;
		float x2 = bx + dx * outer;
		float y2 = by + dy * outer;
		if (tier >= 3) {
			// Light through the split: the one thing the player aims by.
			ivec4 glow = metal ? icol(255, 176, 74, 226) : icol(255, 104, 146, 226);
			draw_line(dst, vec2(x0 + ppx, y0 + ppy), vec2(x1 + ppx, y1 + ppy), icol(6, 5, 5, 220), pt);
			draw_line(dst, vec2(x0 - ppx, y0 - ppy), vec2(x1 - ppx, y1 - ppy), icol(6, 5, 5, 220), pt);
			draw_line(dst, vec2(x0, y0), vec2(x1, y1), glow, pt);
			draw_line(dst, vec2(x1, y1), vec2(x2, y2), glow, pt);
		} else {
			draw_line(dst, vec2(x0, y0), vec2(x1, y1), icol(8, 6, 6, 180), pt);
			draw_line(dst, vec2(x1, y1), vec2(x2, y2), icol(8, 6, 6, 180), pt);
		}
	}

	if (bitten) {
		bool critical = tier >= 3;
		ivec4 core = metal ? icol(255, 158, 62, critical ? 196 : 96)
			: icol(255, 88, 132, critical ? 186 : 92);
		ivec4 edge = metal ? icol(255, 104, 26, 0) : icol(220, 40, 100, 0);
		soot_patch(dst, m, H_HEAT, bx, by, br * 0.78 + c * 0.04, 1.0, core, edge, pt);
	}
}

// ── pass 0: the clean hull, blitted through HF_WHITE_F ──────────────────────
ivec4 base_layer(ivec2 pt) {
	ivec4 hull = ivec4(texelFetch(hull_tex, pt, 0) * 255.0 + 0.5);
	int mr = int(hull_mod.r + 0.5);
	int mg = int(hull_mod.g + 0.5);
	int mb = int(hull_mod.b + 0.5);
	ivec4 out_c;
	// The colour mod is a truncating (c * mod) / 255, measured against the
	// model's pass-00 dump.
	out_c.r = (hull.r * mr) / 255;
	out_c.g = (hull.g * mg) / 255;
	out_c.b = (hull.b * mb) / 255;
	out_c.a = 0;
	// Onto a transparent target with BLEND: rgb is scaled by alpha.
	out_c.r = ab_channel(out_c.r, 0, hull.a);
	out_c.g = ab_channel(out_c.g, 0, hull.a);
	out_c.b = ab_channel(out_c.b, 0, hull.a);
	out_c.a = ab_channel(255, 0, hull.a);
	return out_c;
}

void fragment() {
	ivec2 pt = ivec2(floor(UV * sprite_size));
	vec2 p = vec2(pt) + vec2(0.5);
	ivec4 dst = base_layer(pt);

	// The nine cells whose geometry can reach this pixel, in index order: the
	// C renderer draws module by module, and blending is not commutative.
	int idx[9];
	ivec2 cell[9];
	int own_gx = trunc_div(pt.x - margin, px_per_cell);
	int own_gy = trunc_div(pt.y - margin, px_per_cell);
	for (int k = 0; k < 9; k++) {
		ivec2 c = ivec2(own_gx + (k % 3) - 1, own_gy + (k / 3) - 1);
		idx[k] = cell_module(c);
		cell[k] = c;
	}
	for (int i = 1; i < 9; i++) {
		int key = idx[i];
		ivec2 keyc = cell[i];
		int j = i - 1;
		while (j >= 0 && idx[j] > key) {
			idx[j + 1] = idx[j];
			cell[j + 1] = cell[j];
			j--;
		}
		idx[j + 1] = key;
		cell[j + 1] = keyc;
	}

	// pass 1: soot and wounds, under everything.
	for (int k = 0; stop_pass >= 1 && k < 9; k++) {
		int m = idx[k];
		if (m < 0 || state_alive(m) <= 0) {
			continue;
		}
		int vis = state_vis(m);
		draw_module_scar(dst, m, cell[k], vis >> 6, (vis >> 4) & 3, pt);
	}

	// pass 2a: the charred rim of every dead module.
	for (int k = 0; stop_pass >= 2 && k < 9; k++) {
		int m = idx[k];
		if (m < 0 || state_alive(m) > 0) {
			continue;
		}
		vec2 bore[SEG_MAX];
		vec2 charred[SEG_MAX];
		bore_points(m, cell[k], bore, charred);
		fan_flat(dst, charred, SEG_BORE, icol(24, 18, 14, 195), pt);
	}

	// pass 2b: and of every bite on a module that is still there.
	for (int k = 0; stop_pass >= 2 && k < 9; k++) {
		int m = idx[k];
		if (m < 0 || state_alive(m) <= 0) {
			continue;
		}
		int vis = state_vis(m);
		vec2 bite[SEG_MAX];
		vec2 rim[SEG_MAX];
		vec2 bc;
		float br;
		if (!bite_points(m, cell[k], vis >> 6, (vis >> 4) & 3, bite, rim, bc, br)) {
			continue;
		}
		fan_flat(dst, rim, SEG_BITE, metal ? icol(24, 18, 14, 200) : icol(58, 8, 16, 200), pt);
	}

	// pass 3: the holes, written straight through.
	for (int k = 0; stop_pass >= 3 && k < 9; k++) {
		int m = idx[k];
		if (m < 0 || state_alive(m) > 0) {
			continue;
		}
		vec2 bore[SEG_MAX];
		vec2 charred[SEG_MAX];
		bore_points(m, cell[k], bore, charred);
		fan_erase(dst, bore, SEG_BORE, pt);
	}
	for (int k = 0; stop_pass >= 3 && k < 9; k++) {
		int m = idx[k];
		if (m < 0 || state_alive(m) <= 0) {
			continue;
		}
		int vis = state_vis(m);
		vec2 bite[SEG_MAX];
		vec2 rim[SEG_MAX];
		vec2 bc;
		float br;
		if (!bite_points(m, cell[k], vis >> 6, (vis >> 4) & 3, bite, rim, bc, br)) {
			continue;
		}
		fan_erase(dst, bite, SEG_BITE, pt);
	}

	// pass 4: ribs, splits, and the light through them.
	for (int k = 0; stop_pass >= 4 && k < 9; k++) {
		int m = idx[k];
		if (m < 0 || state_alive(m) <= 0) {
			continue;
		}
		int vis = state_vis(m);
		int tier = vis >> 6;
		int step = (vis >> 4) & 3;
		vec2 bite[SEG_MAX];
		vec2 rim[SEG_MAX];
		vec2 bc;
		float br;
		bool bitten = bite_points(m, cell[k], tier, step, bite, rim, bc, br);
		draw_module_splits(dst, m, cell[k], tier, step, bitten, bc, br, pt);
	}

	COLOR = vec4(dst) / 255.0;
}
