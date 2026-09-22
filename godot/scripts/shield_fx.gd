# shield_fx.gd — what a shield bubble looks like, in one place.
#
# **An intact shield is not drawn.** It has no glow, no rim, no wash and no
# lattice: the hull is the hull, and the only thing that says a field is there
# is what happens where a round lands on it. That is the user's own note — "make
# the shield invisible for the hero and the enemies; it should flash blue where
# the round hits, not glow all the time until it is broken". The field exists in
# the simulation either way; what changed is how much of it is worth drawing.
#
# So the events carry it, and there are four of them:
#
#   * the flash, one per hit that landed on the field: a blue bloom at the point
#     the round stopped, with a wave running away along the surface in both
#     directions. This is the whole of a healthy shield's appearance, and the
#     point of it is the same as it ever was — the flash says *which side* the
#     fire is coming from, in the hull's own frame, so it turns with the ship
#     instead of sliding across it;
#   * the break, which implodes the membrane, throws shards out of it and leaves
#     a dead ember rim behind. A shield that vanishes reads as a rendering bug; a
#     shield that collapses reads as a system failing. This is the moment the
#     bubble is allowed to be loud, and the one moment a player must not miss;
#   * coming back, which is drawn because a shield that is down has to be
#     distinguishable from a ship that never had one: an ember rim while it is
#     out, and a rim growing back from the bow while it reforms;
#   * the arcing, which is what a failing emitter does in the last third of its
#     charge: it flashes, in the shield's own blue, at points that move around
#     the hull. Blue rather than the ramp's amber, because the ramp is the
#     situation and the arc is the event.
#
# The membrane polygon is still built from the hull — `membrane_from_image`
# walks the baked sprite's own alpha and takes the farthest covered pixel along
# each of `BINS` rays, and the ripples are placed on that profile — because the
# flash has to land where the hull is, not on a circle drawn around it. Nothing
# is derived from the hull's length, so the field cannot drift away from the hull
# it belongs to, including on a hull whose sprite is not a circle, which is all
# of them.
#
# The colour ramp is now only read while the field is coming back or collapsing,
# and it is kept because both of those still have to say how much charge is
# behind them.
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

# How many vertices the membrane has, and they are evenly spaced in angle. That
# spacing is the whole reason a hit's direction can be turned into a vertex
# index with one multiply: the ripple record stores a point in the hull's frame,
# and `_bin` maps that direction straight onto the outline.
const BINS := 96

# How far clear of the hull the field sits, in sprite pixels. The hull's own
# baked contour is already two pixels of dilation, so this is three pixels of
# clean air outside that — enough that the glow and the hull's edge are two
# lines rather than one, small enough that the field is unmistakably worn.
const PAD_PX := 3.0

# The alpha at or above which a sprite pixel counts as hull. The bake is hard-
# edged, so anything between is a rounding artefact.
const ALPHA_HIT := 128

# The charge below which the emitter starts arcing, and the colour it arcs in.
# Blue on purpose, and blue rather than the ramp's own amber: the ramp is the
# situation, the arc is the event, and an event that is the same colour as the
# situation is not an event. This is the user's own note — "before it breaks,
# let it give off blue flashes".
const ARC_BAND := 0.36
const ARC_BLUE := Color(0.30, 0.70, 1.00)
const ARC_WHITE := Color(0.84, 0.94, 1.00)

# The flash where a round stops on the field. This is the one thing an intact
# shield ever draws, so it carries the whole of "you are being hit and from
# there" — which is why it is bright, and why it is blue: the user asked for the
# impact itself to be blue, and the health ramp is not read at all until the
# field is either collapsing or coming back.
const HIT_BLUE := Color(0.36, 0.74, 1.00)
const HIT_CORE := Color(0.90, 0.97, 1.00)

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

# ── the membrane ─────────────────────────────────────────────────────────────
#
# The vertices are evenly spaced in angle and each sits at the farthest distance
# the hull reaches in that direction. Two consequences, and both are wanted:
# the outline is star-shaped about the hull's own origin, so a hull with a deep
# notch between a wing and its fuselage gets a field that spans the notch rather
# than one that dives into it; and a direction maps to a vertex index by
# arithmetic, which is what the ripples need.

# The vertex index a hull-local direction falls in. A direction rather than an
# angle because every caller has one: the ripple records store a point.
static func _bin(a: float) -> int:
	var i := int(floor((a + PI) / TAU * float(BINS)))
	i %= BINS
	return i if i >= 0 else i + BINS

# The angle vertex `i` sits at. The half-step offset is what makes `_bin` of
# this angle return `i` again.
static func _angle(i: int) -> float:
	return -PI + (float(i) + 0.5) * TAU / float(BINS)

# How many vertices apart two bins are, the short way round.
static func _bin_dist(a: int, b: int) -> int:
	var d := absi(a - b)
	return mini(d, BINS - d)

# Turns a radius profile in sprite pixels into a closed outline in hull-local
# world units, `pad` clear of the hull.
#
# The profile is dilated by a bin first and then smoothed, and the smoothed
# value is floored at the dilated one: an outline that dips inside the hull
# because two neighbouring rays disagreed is a shield the ship is poking
# through, and no amount of smoothing is worth that.
static func _membrane(prof: PackedFloat32Array, world_per_px: float, pad: float) -> PackedVector2Array:
	var n := prof.size()
	if n < 8:
		return PackedVector2Array()
	# A bin whose ray missed the hull entirely — possible at the tip of a needle
	# bow, where the hull is thinner than the angle between two rays. Filled from
	# its neighbours, never from an average, so the field stays outside.
	for _pass in 3:
		for b in n:
			if prof[b] <= 0.0:
				prof[b] = maxf(prof[(b + n - 1) % n], prof[(b + 1) % n])
	var raw := prof.duplicate()
	var out := PackedVector2Array()
	out.resize(n)
	var reach := 0.0
	for b in n:
		var lo := raw[(b + n - 1) % n]
		var hi := raw[(b + 1) % n]
		var wide := maxf(raw[b], maxf(lo, hi))
		var smooth := (lo + 2.0 * raw[b] + hi) * 0.25
		var r := maxf(wide, smooth) + pad
		reach = maxf(reach, r)
		var a := _angle(b)
		out[b] = Vector2(cos(a), sin(a)) * (r * world_per_px)
	if reach <= pad:
		return PackedVector2Array()
	return out

# The membrane of a baked hull sprite, read off its own alpha.
#
# One ray per bin, marched inward from the edge of the sprite, so the cost is
# the number of bins times the sprite's radius rather than its area — a 276-pixel
# capital is about twenty thousand steps, and this runs once for the lifetime of
# the design rather than once a frame. `battle.gd` caches the result beside the
# texture it came from.
# Where the hull's artwork actually ends, in world units measured from the
# sprite's centre: x is the half-width, y is how far aft the last opaque row is.
#
# This exists because `length` cannot answer it. The sprite is baked with a
# margin around the hull for the outline and its dilation, so `length * 0.5` is
# outside the picture: a plume placed there hangs in space behind the ship, and
# one placed at `length * 0.46` — where it was — sits *inside* the hull and is
# covered by it. Both were true at once, and the effect was that the engine
# flames drew nothing at all: measured, the same frame with --no-plume and
# without it differed in zero pixels of 1,440,000.
static func hull_extent(img: Image, world_per_px: float) -> Vector2:
	if img == null or world_per_px <= 0.0:
		return Vector2.ZERO
	var w := img.get_width()
	var h := img.get_height()
	if w < 4 or h < 4:
		return Vector2.ZERO
	var data := img.get_data()
	if data.size() < w * h * 4:
		return Vector2.ZERO
	var min_x := w
	var max_x := -1
	var min_y := h
	var max_y := -1
	for y in h:
		var row := y * w * 4
		for x in w:
			if data[row + x * 4 + 3] < ALPHA_HIT:
				continue
			if x < min_x:
				min_x = x
			if x > max_x:
				max_x = x
			if y < min_y:
				min_y = y
			if y > max_y:
				max_y = y
	if max_x < 0 or max_y < 0:
		return Vector2.ZERO
	var cx := (float(w) - 1.0) * 0.5
	var cy := (float(h) - 1.0) * 0.5
	# The aft edge, not the half-height: a hull is not symmetric about its
	# centre — a nose is longer than a stern on most of these — and the flame
	# belongs at the stern it actually has.
	return Vector2(maxf(max_x - cx, cx - min_x) * world_per_px, (float(max_y) - cy) * world_per_px)

static func membrane_from_image(img: Image, world_per_px: float) -> PackedVector2Array:
	if img == null:
		return PackedVector2Array()
	var w := img.get_width()
	var h := img.get_height()
	if w < 4 or h < 4:
		return PackedVector2Array()
	var data := img.get_data()
	if data.size() < w * h * 4:
		return PackedVector2Array()
	var cx := (float(w) - 1.0) * 0.5
	var cy := (float(h) - 1.0) * 0.5
	var reach := sqrt(cx * cx + cy * cy)
	var prof := PackedFloat32Array()
	prof.resize(BINS)
	for b in BINS:
		var a := _angle(b)
		var dx := cos(a)
		var dy := sin(a)
		var r := reach
		var hit := 0.0
		# Coarse to fine. A hull's radius changes slowly from one ray to the
		# next, so the last few pixels are the only ones worth walking one at a
		# time: stepping the whole way at one pixel costs the sprite's diagonal
		# per ray, which on a capital is twenty thousand iterations — and this
		# runs inside a frame that can be spawning several new designs at once.
		# A feature thinner than the coarse stride could in principle be stepped
		# over; the one-bin dilation in `_membrane` is what stops that showing.
		var stride := 4.0
		while r > 0.5:
			var x := int(cx + dx * r)
			var y := int(cy + dy * r)
			if x >= 0 and x < w and y >= 0 and y < h and data[(y * w + x) * 4 + 3] >= ALPHA_HIT:
				if stride <= 1.0:
					hit = r
					break
				r += stride
				stride = 1.0
				continue
			r -= stride
		prof[b] = hit
	return _membrane(prof, world_per_px, PAD_PX)

# The membrane of a hand-drawn hull outline, for the sheet and for anything else
# that has a polygon rather than a sprite. Same construction, same guarantees;
# the ray is intersected with the polygon's edges instead of with pixels.
static func membrane_from_points(hull: PackedVector2Array, world_per_px: float, pad: float) -> PackedVector2Array:
	var m := hull.size()
	if m < 3:
		return PackedVector2Array()
	var prof := PackedFloat32Array()
	prof.resize(BINS)
	for b in BINS:
		var a := _angle(b)
		var dx := cos(a)
		var dy := sin(a)
		var best := 0.0
		for i in m:
			var p0 := hull[i]
			var p1 := hull[(i + 1) % m]
			var ex := p1.x - p0.x
			var ey := p1.y - p0.y
			var den := dx * ey - dy * ex
			if absf(den) < 1e-9:
				continue
			var s := (p0.x * ey - p0.y * ex) / den
			var t := (p0.x * dy - p0.y * dx) / den
			if t >= 0.0 and t <= 1.0 and s > best:
				best = s
		prof[b] = best
	return _membrane(prof, world_per_px, pad)

# ── drawing helpers ──────────────────────────────────────────────────────────

# A closed polyline: the first vertex repeated, so the outline has no gap.
static func _closed(pts: PackedVector2Array) -> PackedVector2Array:
	var out := pts.duplicate()
	out.append(pts[0])
	return out

# A run of vertices, wrapping, `count` of them either way from `from`.
static func _slice(pts: PackedVector2Array, from: int, count: int) -> PackedVector2Array:
	var n := pts.size()
	var out := PackedVector2Array()
	var step := 1 if count >= 0 else -1
	var k := 0
	while true:
		out.append(pts[((from + k * step) % n + n) % n])
		if absi(k) >= absi(count):
			break
		k += 1
	return out

# The membrane scaled about a point, for the collapse and for the field
# reforming inside the old one.
static func _scaled(pts: PackedVector2Array, about: Vector2, k: float) -> PackedVector2Array:
	var out := PackedVector2Array()
	out.resize(pts.size())
	for i in pts.size():
		out[i] = about + (pts[i] - about) * k
	return out

# A run of vertices displaced sideways by a standing wave. Nothing about a
# discharge is straight — an arc drawn as a clean segment of the hull's outline
# reads as a piece of the outline that changed colour, which is exactly what it
# must not read as. The wave is a function of the vertex index and a phase, so it
# is the same shape every time the same frame is drawn.
static func _crackle(run: PackedVector2Array, about: Vector2, amp: float, phase: float) -> PackedVector2Array:
	var out := PackedVector2Array()
	out.resize(run.size())
	for i in run.size():
		var d := run[i] - about
		var side := Vector2(-d.y, d.x)
		if side.length_squared() < 0.0001:
			out[i] = run[i]
			continue
		out[i] = run[i] + side.normalized() * amp * sin(float(i) * 2.7 + phase)
	return out

# Draws one bubble. `membrane` is the hull-local outline from
# `membrane_from_image` or `membrane_from_points`, `rot_deg` the hull's heading
# so the field can be turned out of its own frame, and `f`/`rip_base` the ripple
# records for this hull: HF_SHIELD_RIPPLES records of {lx, ly, age, power},
# written by the snapshot.
static func draw_bubble(c: CanvasItem, soft: Texture2D, pos: Vector2, membrane: PackedVector2Array,
		rot_deg: float, frac: float, state: int, hit: float, brk: float, f: PackedFloat32Array,
		rip_base: int, now: float) -> void:
	var n := membrane.size()
	if n < 8:
		return
	# `colour(frac, state)` is deliberately not read here any more: the ramp was
	# how the *bubble* reported its health, and nothing on a shield is drawn in it
	# now — not the field (deleted), not the flash (blue), not the arcs (blue),
	# not the collapse (blue). The function stays for the state sheet, which
	# still charts the ramp.
	var broken := state == BROKEN or state == RISING
	# How much of the field is there at all. A half-strength shield is a
	# half-drawn field; a reforming one grows back from the bow inwards, which
	# is `cover` climbing from nothing.
	var cover := frac
	if state == BROKEN:
		cover = 0.0
	elif state == RISING:
		cover = clampf(frac * 1.2, 0.0, 1.0)

	# The collapse owns the frame while it lasts, so the steady-state drawing is
	# scaled back under it rather than fighting it.
	var collapsing := brk > 0.0
	var radius := 0.0
	for i in n:
		radius = maxf(radius, membrane[i].length())
	if radius <= 0.0:
		return
	var cs := cos(rot_deg * PI / 180.0)
	var sn := sin(rot_deg * PI / 180.0)

	# ── the ripples, read before anything is drawn ──
	#
	# A hit is not a decal on the field: it is the field being pushed in at one
	# point and the push travelling outward from there. So the ripples are read
	# first and folded into the polygon below, and every layer after this one
	# traces the deformed surface without knowing anything about ripples.
	var rip_idx := PackedInt32Array([-1, -1, -1, -1])
	var rip_str := PackedFloat32Array([0.0, 0.0, 0.0, 0.0])
	var rip_age := PackedFloat32Array([0.0, 0.0, 0.0, 0.0])
	var rip_n := 0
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
		if lx * lx + ly * ly < 0.0001:
			lx = 0.0
			ly = -1.0
		rip_idx[rip_n] = _bin(atan2(ly, lx))
		rip_age[rip_n] = age
		rip_str[rip_n] = clampf(power, 0.0, 1.0) * (1.0 - age)
		rip_n += 1

	# ── the field itself ──
	var implode := 1.0
	if collapsing:
		# A break drags the field inward before it goes: the bubble is not
		# switched off, it is sucked into the emitter.
		implode = 0.10 + 0.90 * brk * brk
	var pts := PackedVector2Array()
	pts.resize(n)
	for i in n:
		var a := _angle(i)
		var r := membrane[i].length()
		for k in rip_n:
			# The bulge widens and weakens as the wave runs, which is what makes
			# a hit read as a wave rather than as a dent.
			var w := 1.0 + 6.0 * rip_age[k]
			var u := 1.0 - float(_bin_dist(i, rip_idx[k])) / w
			if u > 0.0:
				r += radius * 0.085 * rip_str[k] * u * u
		r *= implode
		pts[i] = pos + Vector2((cos(a) * r) * cs - (sin(a) * r) * sn,
				(cos(a) * r) * sn + (sin(a) * r) * cs)

	var lw := maxf(0.9, radius * 0.055) * (1.0 + 0.9 * hit)
	var closed := _closed(pts)

	# ── the field itself: not drawn ──
	#
	# A shield that is neither being hit nor collapsing draws *nothing*. There is
	# no wash inside it, no glow along the contour and no rim, and the reason is
	# the user's: "remove that red glow, it looks like an attempt at damaged
	# parts". It was. The outline was drawn in the health ramp's own colour, and
	# the ramp runs cyan → amber → *red* as the charge falls — so a hull whose
	# emitter was coming back wore a red glow along its whole silhouette for the
	# seconds the shield took to reform, which reads as damage, not as a shield.
	#
	# The ramp was how the *bubble* reported its health. The bubble is gone (an
	# intact field is invisible, see the head of this file), so the ramp has
	# nothing left to report: what says the field is there is the blue flash
	# where a round lands, the blue arcs when the emitter is failing, and the
	# blue rim running inward while it reforms.
	# ── the flash ──
	# Where the round landed and nowhere else. Each is a disturbance on the
	# surface around that point: a bright blue bloom where it stopped, and a wave
	# running away along the field in both directions. The wave is drawn on the
	# membrane rather than as a ring centred on the impact, because half of such
	# a ring is outside the field — that read as a hoop floating in space.
	#
	# With the field itself invisible this is the only thing a hit shield draws,
	# so it is much bigger and brighter than it was when it had a glowing bubble
	# to sit on: the bloom is the flash, and the run along the surface is what
	# says which part of the hull is being raked.
	#
	# The size is measured from the hit it has to survive, not from taste. The
	# first version of this — a bloom of `radius * 0.16` — was drawn, correct and
	# invisible: on a fighter the field's radius is about twenty world units and
	# the camera shows about one pixel per unit, so the whole flash was three
	# pixels across on a ship thirty pixels wide, and the shot taken to prove it
	# showed a hull with nothing on it. A flash that is the only feedback a
	# mechanic has cannot be a detail on the hull; it is roughly the hull.
	for k in rip_n:
		var i: int = rip_idx[k]
		var impact := pts[i]
		var strength: float = rip_str[k]
		var age: float = rip_age[k]
		var fade := 1.0 - age
		# Grows as it fades, which is what makes it a splash rather than a lamp.
		var bloom := radius * (0.45 + 0.60 * age)
		c.draw_texture_rect(soft, Rect2(impact.x - bloom, impact.y - bloom, bloom * 2.0, bloom * 2.0),
				false, Color(HIT_BLUE.r, HIT_BLUE.g, HIT_BLUE.b, strength * 0.70))
		c.draw_circle(impact, maxf(1.6, radius * (0.14 + 0.08 * age) * fade), Color(HIT_CORE.r, HIT_CORE.g,
				HIT_CORE.b, strength * 0.95))
		if broken:
			continue
		var span := 2 + int(round(11.0 * age))
		var wave := HIT_BLUE.lerp(HIT_CORE, 0.55)
		for sgn in [1, -1]:
			var run := _slice(pts, i, span * sgn)
			c.draw_polyline(run, Color(wave.r, wave.g, wave.b, strength * 0.34), maxf(3.4, lw * 5.0), true)
			c.draw_polyline(run, Color(wave.r, wave.g, wave.b, strength * 0.95), maxf(1.3, lw * 1.7), true)

	# ── the emitter arcing ──
	#
	# What a failing shield does in the last third of its charge. This says the
	# field is nearly out *now*, and the arcs are the one thing on a dying shield
	# allowed to be bright. Three arcs, each on its own fast cycle and each
	# drifting slowly around the hull, so at any instant something is flashing
	# somewhere and never in the same place twice. Every input is the snapshot's
	# own clock — no wall time, no random source — so a screenshot of a given
	# seed still lands on the same frame.
	#
	# There used to be a fourth pass here: the whole outline, stuttering at the
	# flicker's rate. It is gone, because it was the last thing that drew the
	# entire field on a shield that is supposed to be invisible. The arcs alone
	# say the same thing and they say it in one place at a time.
	if not collapsing and not broken:
		var danger := clampf((ARC_BAND - frac) / ARC_BAND, 0.0, 1.0)
		if danger > 0.0:
			for k in 3:
				# Powered so the flash is a spike rather than a throb: at the
				# seventh power three quarters of the cycle is dark.
				var s := maxf(0.0, sin(now * (6.3 + 2.9 * float(k)) + float(k) * 2.3))
				var spark := pow(s, 7.0)
				if spark < 0.02:
					continue
				var a := clampf(spark * (0.40 + 0.60 * danger), 0.0, 1.0)
				var wander := _bin(TAU * (fposmod(now * 0.21 + 0.37 * float(k) + 0.11, 1.0) - 0.5))
				# A short run at full brightness that stretches as the spark
				# dies: the discharge starts as a point and runs along the plate.
				# Both the run and the sideways throw are kept small, because the
				# field is only a few pixels clear of the hull — an arc big enough
				# to be unmistakable from across the screen is an arc lying over
				# the ship it is supposed to be protecting.
				var span := 2 + int(round(6.0 * (1.0 - a)))
				var run := PackedVector2Array()
				for j in range(-span, span + 1):
					run.append(pts[((wander + j) % n + n) % n])
				run = _crackle(run, pos, radius * (0.015 + 0.040 * a), now * 37.0 + float(k) * 1.9)
				var flash := ARC_BLUE.lerp(ARC_WHITE, a * a)
				# Three passes: a wide soft sheath, the arc itself, and a hot core.
				# One pass of any width would be a coloured stretch of the rim; the
				# sheath is what makes it read as light coming off the field.
				c.draw_polyline(run, Color(flash.r, flash.g, flash.b, a * 0.18), maxf(2.6, lw * 3.0), true)
				c.draw_polyline(run, Color(flash.r, flash.g, flash.b, a * 0.70), maxf(1.4, lw * 1.6), true)
				c.draw_polyline(run, Color(flash.r, flash.g, flash.b, a), maxf(0.7, lw * 0.75), true)
				var at: Vector2 = pts[wander]
				var br := radius * (0.10 + 0.16 * a)
				c.draw_texture_rect(soft, Rect2(at.x - br, at.y - br, br * 2.0, br * 2.0), false,
						Color(flash.r, flash.g, flash.b, a * 0.55))

	# ── the break ──
	# The shield failing has to be visible — it is the moment the player's buffer
	# is gone — but it is no longer allowed to be a *halo*. With the field itself
	# invisible, a screen-filling white discharge around the hull is the bubble
	# again by another route: it was 39,000 pixels of the death screen, and the
	# wreck it wrapped wore it for the second the break lasts. So the geometry
	# stays (the membrane fragments, the field dragged inward, shards thrown
	# clear) at about half the alpha, a third of the bloom, and half the reach.
	if collapsing:
		var t := 1.0 - brk # 0 at the break, 1 when it is over
		# The collapse is a *discharge*, and it is drawn in the shield's own blue.
		# It used to be tinted by the health ramp — which at the zero charge a
		# collapse happens at is red — so every ship that died did it inside a
		# pink-red halo, and the wreckage it left behind wore that halo for the
		# second the break lasts. On the death screen that is the whole picture:
		# measured there, the halo is 38,133 pixels, and `--no-shield` removes
		# every one of them.
		var hot_col := HIT_CORE.lerp(Color(0.72, 0.86, 1.0, 1.0), 0.45 * brk)
		var hot := Color(hot_col.r, hot_col.g, hot_col.b, 1.0)
		# The membrane breaks into fragments: the same vertices, in runs, with
		# the gaps between the runs eating further into them as the break runs.
		var segs := 9
		var per := maxi(3, n / segs)
		var drop := int(round(float(per) * (0.15 + 0.62 * t)))
		for k in segs:
			var i0 := k * per
			var i1 := mini(n - 1, i0 + per - drop)
			if i1 - i0 < 2:
				continue
			var frag := PackedVector2Array()
			for i in range(i0, i1 + 1):
				frag.append(pts[i])
			c.draw_polyline(frag, Color(hot.r, hot.g, hot.b, brk * 0.55), lw * (1.1 + 1.0 * brk), true)
		# The field being dragged in: streaks from outside down to the ring that
		# is eating it. The shards below fly out, and the two together are what
		# makes this a collapse rather than a ring that was switched off.
		var streaks := 16
		for k in streaks:
			var i := (k * n) / streaks
			var d := (pts[i] - pos)
			if d.length_squared() < 0.0001:
				continue
			c.draw_line(pos + d * (1.02 + 0.14 * t), pos + d * 1.01,
					Color(hot.r, hot.g, hot.b, brk * 0.22), maxf(1.0, 1.6 * brk), true)
		# The wave of the emitter letting go, thrown clear of the wreck.
		c.draw_polyline(_closed(_scaled(pts, pos, 1.0 + t * 0.22)),
				Color(0.84, 0.93, 1.0, brk * brk * 0.30), 1.0 + 1.2 * brk, true)
		# Shards thrown outward, longest at the start.
		var shards := 14
		for k in shards:
			var i := (k * n) / shards
			var d := (pts[i] - pos)
			if d.length_squared() < 0.0001:
				continue
			var inner := pos + d * (0.90 + 0.18 * t)
			var outer := inner + d.normalized() * radius * (0.12 + 0.22 * t)
			c.draw_line(inner, outer, Color(0.70, 0.85, 1.0, brk * 0.50), maxf(1.0, 1.8 * brk), true)
		# The bloom of the collapse itself.
		var br2 := radius * (0.35 + 0.45 * t)
		c.draw_texture_rect(soft, Rect2(pos.x - br2, pos.y - br2, br2 * 2.0, br2 * 2.0), false,
				Color(0.44, 0.72, 1.0, brk * 0.10))

	# ── down, and coming back ──
	if state == BROKEN and not collapsing:
		# Nothing but an ember rim with a slow flicker: a dead shield still has
		# to say that it exists, or the player cannot tell it apart from a ship
		# that never had one.
		var flicker := 0.55 + 0.45 * sin(now * 5.3)
		c.draw_polyline(closed, Color(0.42, 0.50, 0.62, 0.20 + 0.12 * flicker), maxf(1.0, lw), true)
		for k in 6:
			var i := (k * n) / 6
			var d := (pts[i] - pos)
			if d.length_squared() < 0.0001:
				continue
			c.draw_line(pos + d * 0.94, pos + d, Color(0.58, 0.68, 0.82, 0.40 * flicker), 1.4, true)
	elif state == RISING:
		# Coming back: a rim that runs inward from the hull's own outline to the
		# emitter, so the field reads as being rebuilt rather than as merely
		# faint. This is now the *whole* of the tell — with the field body gone
		# there is nothing else on screen saying a shield is returning — so it
		# carries a soft wide pass under the bright one. Blue, like the flash and
		# the arcs: the shield's colour is the shield's, and the hull's own
		# silhouette is not lit red for it.
		var inner := _scaled(pts, pos, 0.25 + 0.65 * cover)
		c.draw_polyline(_closed(inner), Color(0.45, 0.80, 1.0, 0.10 + 0.16 * cover),
				maxf(2.2, lw * 2.6), true)
		c.draw_polyline(_closed(inner), Color(0.68, 0.93, 1.0, 0.30 + 0.42 * cover),
				maxf(0.9, lw * (0.7 + 0.8 * cover)), true)
		for k in 6:
			var i := (k * n) / 6
			var d := (pts[i] - pos)
			if d.length_squared() < 0.0001:
				continue
			c.draw_line(pos + d * (0.25 + 0.65 * cover), pos + d * (0.72 + 0.24 * cover),
					Color(0.62, 0.90, 1.0, 0.18 + 0.32 * cover), 1.0)
