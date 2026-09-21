# shield_fx.gd — what a shield bubble looks like, in one place.
#
# A shield is a bubble hugging the hull, and everything about it is carried by
# how it looks rather than by a number: the player should never have to look at
# the bar to know whether they still have one, whether it is nearly gone, where
# they are being hit from, or whether it is about to come back.
#
# Three things do that work:
#
#   * the colour, which runs cyan → amber → red with the charge left, so the
#     bubble's hue alone reads as shield health;
#   * the ripples, one per hit that landed on it, expanding from where it landed
#     and turning with the hull, because the C side records them in the hull's
#     frame rather than in world space;
#   * the break, which implodes the bubble, throws shards out of it and leaves a
#     dead ember rim behind. A shield that vanishes reads as a rendering bug; a
#     shield that collapses reads as a system failing.
#
# It lives in its own file because two callers need the same drawing: the world
# layer, which draws the live bubble out of the snapshot, and the shield
# comparison sheet (`--shields`), which draws the same states side by side from
# posed values so the set can be judged as a set. A second copy of this code for
# the sheet would be a second thing to keep in step, and the point of the
# comparison is that it shows what the game actually draws.
class_name HfShieldFx
extends RefCounted

# hf_shield_state, mirrored: the C enum is the authority and these names are how
# the drawing reads.
const UP := 0
const STRESSED := 1
const BROKEN := 2
const RISING := 3

# The ripple record: the four floats the snapshot writes per ripple
# (HF_SR_LX..HF_SR_POWER in ext/hf_bridge.h). Mirrored here because this file
# draws from a plain array and has no battle object to ask for the layout.
const RIPPLE_STRIDE := 4
const RIPPLE_LX := 0
const RIPPLE_LY := 1
const RIPPLE_AGE := 2
const RIPPLE_POWER := 3

const RIM_R := 0.42
# Shield health as a colour, cool at full and hot as it fails.
#
# Two obvious interpolations are both wrong. A straight RGB blend from cyan to
# amber passes through grey, and a grey bubble reads as a rendering fault. A hue
# blend passes through green, which breaks the one thing this colour has to say:
# cool means holding, hot means failing. Going through a pale, then a gold, keeps
# the progression monotonic — and the pale band doubles as the field visibly
# losing coherence before it starts to burn.
const RAMP := [
	[1.00, Color(0.36, 0.78, 1.00)], # cyan — holding
	[0.70, Color(0.40, 0.82, 1.00)],
	[0.55, Color(0.62, 0.86, 0.94)], # thinning — going pale, still cool
	[0.42, Color(1.00, 0.82, 0.45)], # the first real warning: gold
	[0.30, Color(1.00, 0.68, 0.24)], # amber
	[0.14, Color(1.00, 0.42, 0.16)], # orange — failing
	[0.00, Color(0.96, 0.20, 0.16)], # red — about to go
]

static func colour(frac: float, state: int) -> Color:
	var t := clampf(frac, 0.0, 1.0)
	var c: Color = RAMP[RAMP.size() - 1][1]
	for i in RAMP.size() - 1:
		var hi_t: float = RAMP[i][0]
		var lo_t: float = RAMP[i + 1][0]
		if t >= lo_t:
			var u := 0.0 if hi_t <= lo_t else clampf((t - lo_t) / (hi_t - lo_t), 0.0, 1.0)
			c = (RAMP[i + 1][1] as Color).lerp(RAMP[i][1] as Color, u)
			break
	# While the emitter is settling the colour runs hotter than the charge alone
	# would say: the hit is the event, the charge is the situation.
	if state == STRESSED:
		c = c.lerp(Color(1.0, 0.92, 0.80), 0.22)
	# A reforming shield is not the same thing as a healthy one at the same
	# charge: it is dim, cool and incomplete, and it must not be mistaken for a
	# bubble that is simply low.
	elif state == RISING:
		c = c.lerp(Color(0.30, 0.62, 0.86), 0.45).darkened(0.15)
	return c

# One lattice cell: a hexagon outline, drawn as a closed polyline because a
# six-segment draw_arc leaves visible gaps at this size.
static func _hexagon(c: CanvasItem, centre: Vector2, r: float, col: Color, width: float) -> void:
	var pts := PackedVector2Array()
	for i in 7:
		var a := TAU * float(i) / 6.0
		pts.append(centre + Vector2(cos(a), sin(a)) * r)
	c.draw_polyline(pts, col, width, true)

# Draws one bubble. `radius` is the bubble's radius in world units, `rot_deg` the
# hull's heading so the ripples can be turned out of its frame, and `f`/`rip_base`
# the ripple records for this hull: HF_SHIELD_RIPPLES records of
# {lx, ly, age, power}, written by the snapshot.
static func draw_bubble(c: CanvasItem, soft: Texture2D, pos: Vector2, radius: float, rot_deg: float,
		frac: float, state: int, hit: float, brk: float, f: PackedFloat32Array, rip_base: int,
		now: float) -> void:
	var col := colour(frac, state)
	var broken := state == BROKEN or state == RISING
	# How much of the lattice is there at all. A half-strength shield is a
	# half-drawn field; a reforming one grows back from the rim inwards, which
	# is `cover` climbing from nothing.
	var cover := frac
	if state == BROKEN:
		cover = 0.0
	elif state == RISING:
		cover = clampf(frac * 1.2, 0.0, 1.0)

	# The collapse owns the frame while it lasts, so the steady-state drawing is
	# scaled back under it rather than fighting it.
	var collapsing := brk > 0.0
	var r := radius
	# A break drags the field inward before it goes: the bubble is not switched
	# off, it is sucked into the emitter.
	if collapsing:
		r = radius * (0.10 + 0.90 * brk * brk)
	var rim_a := (0.30 + 0.46 * cover + hit * 0.55) * (1.0 - 0.55 * brk)

	# The lattice, skipped near the rim so the field does not look clipped.
	if cover > 0.10 and not collapsing:
		var hs := r * 0.30
		var step_x := hs * 1.5
		var step_y := hs * 1.7320508
		var limit := r * 0.86
		var la := 0.10 + 0.30 * cover + hit * 0.40
		for col_i in range(-4, 5):
			for row in range(-4, 5):
				var hx := float(col_i) * step_x
				var hy := float(row) * step_y + (step_y * 0.5 if col_i & 1 else 0.0)
				if Vector2(hx, hy).length() > limit:
					continue
				_hexagon(c, pos + Vector2(hx, hy), hs * 0.9, Color(col.r, col.g, col.b, la), 0.6)

	# Two rims, and the difference between them is the shield's charge. The full
	# circle is a ghost — enough to say there is a bubble here — and the bright
	# arc covers exactly as much of it as there is charge, so what is missing
	# from the ring is what is missing from the shield.
	if not collapsing:
		c.draw_arc(pos, r, 0.0, TAU, 56, Color(col.r, col.g, col.b, rim_a * 0.78), 0.8 + hit * 0.9, true)
		var span := TAU * clampf(cover, 0.0, 1.0)
		if span > 0.02:
			# Start at the top and open both ways, so a half shield reads as a
			# gap at the bottom rather than as an arbitrary slice.
			c.draw_arc(pos, r, -PI * 0.5 + (TAU - span) * 0.5, -PI * 0.5 + (TAU + span) * 0.5, 48,
					Color(col.r, col.g, col.b, minf(1.0, rim_a * 1.25)), 0.7 + 1.0 * cover, true)

	# A limb-brightened wash inside the rim. Several rings at falling alpha,
	# because a single flat disc reads as a circle drawn on the screen rather
	# than as a surface.
	if not collapsing:
		for k in 5:
			var u := float(k) / 4.0
			var rr := r * (0.42 + 0.55 * u)
			c.draw_arc(pos, rr, 0.0, TAU, 40, Color(col.r, col.g, col.b, (0.020 + 0.048 * u) * (0.4 + cover)),
					0.6 + 1.5 * u, true)

	# ── ripples ──
	# Each is a disturbance on the bubble surface around the point the round
	# landed on: a bright bloom at the point itself, a wave running inward, and
	# an arc spreading along the rim. The point is carried in the hull's frame,
	# so it turns with the ship instead of sliding across it.
	var cs := cos(rot_deg * PI / 180.0)
	var sn := sin(rot_deg * PI / 180.0)
	for k in 4:
		var o := rip_base + k * RIPPLE_STRIDE
		if o + RIPPLE_POWER >= f.size():
			break
		var age := f[o + RIPPLE_AGE]
		var power := f[o + RIPPLE_POWER]
		if age >= 1.0 or power <= 0.0:
			continue
		var lx := f[o + RIPPLE_LX]
		var ly := f[o + RIPPLE_LY]
		var local := Vector2(lx, ly)
		if local.length_squared() < 0.0001:
			local = Vector2(0.0, -1.0)
		var dir := local.normalized()
		var angle := atan2(lx * sn + ly * cs, lx * cs - ly * sn)
		var fade := 1.0 - age
		var strength := clampf(power, 0.0, 1.0) * fade
		# Where on the bubble it landed, pushed out to the rim so the ripple is
		# on the surface even when the round hit the hull inside it.
		var impact_local := dir * r
		var impact := pos + Vector2(impact_local.x * cs - impact_local.y * sn,
				impact_local.x * sn + impact_local.y * cs)

		# The bloom at the point of impact, brightest at birth.
		var bloom := r * (0.11 + 0.22 * age)
		c.draw_texture_rect(soft, Rect2(impact.x - bloom, impact.y - bloom, bloom * 2.0, bloom * 2.0), false,
				Color(1.0, 0.96, 0.88, strength * 0.50))
		c.draw_circle(impact, r * 0.045 * (1.0 - age * 0.4), Color(1.0, 1.0, 0.98, strength * 0.80))

		# The disturbance itself, running from the impact inwards along the
		# surface: a spoke that lengthens as the wave travels. An expanding ring
		# centred on the impact was the first attempt and it read as a hoop
		# floating outside the bubble, because half of it is outside the bubble.
		var inward := impact - Vector2(dir.x * cs - dir.y * sn, dir.x * sn + dir.y * cs) * r * (0.12 + 0.60 * age)
		c.draw_line(impact, inward, Color(0.90, 0.97, 1.0, strength * 0.46), maxf(1.4, 3.6 * fade), true)

		# And the same wave seen along the rim: an arc centred on the impact
		# angle whose span grows with the ripple, drawn in slices so it is
		# brightest where it started. Two passes per slice — a wide soft one and
		# a bright thin core — because a single arc in the bubble's own colour
		# disappears into the rim it is travelling along.
		if not broken:
			var span := 0.22 + 1.45 * age
			var slices := 9
			for sl in slices:
				var u0 := float(sl) / float(slices)
				var u1 := float(sl + 1) / float(slices)
				var a0 := angle - span * (1.0 - 2.0 * u0)
				var a1 := angle - span * (1.0 - 2.0 * u1)
				var edge := 1.0 - absf(u0 + u1 - 1.0) # 1 at the impact, 0 at the ends
				var lo := minf(a0, a1)
				var hi := maxf(a0, a1)
				if strength * edge > 0.004:
					c.draw_arc(pos, r, lo, hi, 6, Color(col.r, col.g, col.b, strength * 0.18 * edge),
							5.0 * fade, true)
				if strength * edge > 0.02:
					c.draw_arc(pos, r, lo, hi, 6, Color(0.94, 0.99, 1.0, strength * 0.90 * edge),
							maxf(1.2, 1.8 * fade), true)

	# ── the break ──
	# The shield failing is the one moment a player must not miss, so it is the
	# one moment the bubble is allowed to be loud: the rim fragments, the field
	# is dragged inward, and shards are thrown clear of it.
	if collapsing:
		var t := 1.0 - brk # 0 at the break, 1 when it is over
		var collapse_r := radius * (0.10 + 0.90 * brk * brk)
		# The ring breaks into fragments, in a colour running from the shield's
		# own toward white-hot: the emitter is failing, not fading.
		var hot_col := col.lerp(Color(1.0, 0.94, 0.88), 0.55 * brk)
		var segs := 9
		var gap := 0.10 + 1.5 * t
		for k in segs:
			var a0 := TAU * float(k) / float(segs) + gap * 0.5
			var a1 := TAU * float(k + 1) / float(segs) - gap * 0.5
			if a1 <= a0:
				continue
			c.draw_arc(pos, collapse_r, a0, a1, 8, Color(hot_col.r, hot_col.g, hot_col.b, brk * 0.95),
					1.6 + 1.6 * brk, true)
		# The field being dragged in: streaks from outside the bubble down to the
		# ring that is eating it. The shards below fly out, and the two together
		# are what makes this a collapse rather than a ring that was switched off.
		var streaks := 16
		for k in streaks:
			var a := TAU * float(k) / float(streaks) + 0.21 * float(k % 3)
			var d := Vector2(cos(a), sin(a))
			var outer := pos + d * radius * (1.05 + 0.35 * t)
			var inner := pos + d * collapse_r * 1.02
			c.draw_line(outer, inner, Color(hot_col.r, hot_col.g, hot_col.b, brk * 0.42),
					maxf(1.0, 2.4 * brk), true)
		# The wave of the emitter letting go, thrown clear of the wreck.
		c.draw_arc(pos, radius * (1.0 + t * 0.55), 0.0, TAU, 48, Color(1.0, 0.95, 0.88, brk * brk * 0.65),
				1.2 + 1.8 * brk, true)
		# Shards thrown outward, longest at the start.
		var shards := 14
		for k in shards:
			var a := TAU * float(k) / float(shards) + 0.13 * float(k % 3)
			var d := Vector2(cos(a), sin(a))
			var inner := pos + d * radius * (0.75 + 0.55 * t)
			var outer := inner + d * radius * (0.35 + 0.60 * t)
			c.draw_line(inner, outer, Color(1.0, 0.80, 0.68, brk * 0.85), maxf(1.0, 2.6 * brk), true)
		# The bloom of the collapse itself.
		var br := radius * (0.5 + 1.1 * t)
		c.draw_texture_rect(soft, Rect2(pos.x - br, pos.y - br, br * 2.0, br * 2.0), false,
				Color(1.0, 0.55, 0.42, brk * 0.30))

	# ── down, and coming back ──
	if state == BROKEN and not collapsing:
		# Nothing but an ember rim with a slow flicker: a dead shield still has
		# to say that it exists, or the player cannot tell it apart from a ship
		# that never had one.
		var flicker := 0.55 + 0.45 * sin(now * 5.3)
		c.draw_arc(pos, radius, 0.0, TAU, 40, Color(0.62, 0.18, 0.14, 0.26 + 0.14 * flicker), 1.2, true)
		for k in 6:
			var a := TAU * float(k) / 6.0 + now * 0.25
			var d := Vector2(cos(a), sin(a))
			c.draw_line(pos + d * radius * 0.94, pos + d * radius,
					Color(0.80, 0.26, 0.18, 0.45 * flicker), 1.4, true)
	elif state == RISING:
		# Reforming: a second, in-running rim follows the first, so the field
		# reads as being rebuilt rather than as merely faint.
		var inner := radius * (0.25 + 0.65 * cover)
		c.draw_arc(pos, inner, 0.0, TAU, 36, Color(0.66, 0.92, 1.0, 0.24 + 0.38 * cover), 0.9 + 1.1 * cover, true)
		for k in 6:
			var a := TAU * float(k) / 6.0
			var d := Vector2(cos(a), sin(a))
			c.draw_line(pos + d * inner, pos + d * radius * (0.72 + 0.24 * cover),
					Color(col.r, col.g, col.b, 0.16 + 0.30 * cover), 1.0)
