# card_icons.gd — one drawn icon per weapon and per passive module.
#
# The upgrade card used to be text: a name, a type line, a description and a row
# of pips. That is enough to make a choice with, and not enough to make it
# quickly, which matters because a card screen interrupts a fight and the three
# options have to be told apart in the half second before the player reads
# anything. So every card and every chest row carries a picture of the module.
#
# The pictures are drawn, not shipped. The whole project generates its art —
# hulls, sky, UI plates, the application icon — and a folder of PNGs would be
# the one thing in it that could disagree with the code. These are Godot's 2D
# primitives, so an icon is a few dozen draw calls and no asset at all.
#
# The visual language is deliberately narrow, because 33 icons that each invent
# their own framing read as noise:
#
#   * a chamfered frame in the rarity's colour, with an inner hairline in the
#     module's own colour — the same corner-cut plate the HUD is made of;
#   * a silhouette that says what the thing does, drawn in the module's colour:
#     guns point up with the breech at the bottom, systems are drawn as the part
#     rather than as a symbol (a coil is a coil, a die is a die);
#   * evolved weapons keep their parent's silhouette and gain a second frame
#     outline plus a tier mark, so GATLING reads as the autocannon let off the
#     leash rather than as a gun nobody has seen before.
#
# The colour is not decoration either: it is the same `rgb` the weapon table
# carries, so a card's icon, a card's accent bar and the round that leaves the
# barrel are all one colour. That is what ties the picture to the thing.
#
# All art is drawn in a 100×100 space centred on the origin and the caller's
# transform does the scaling, so an icon is the same drawing at 40 px in a chest
# row and at 120 px on a card.
class_name HfCardIcons
extends RefCounted

const CARD_WEAPON_NEW := 0
const CARD_WEAPON_UP := 1
const CARD_PASSIVE := 2
const CARD_WEAPON_MOD := 3

# The weapon table, as the C side numbers it: eighteen base weapons and sixteen
# evolved forms on top of them. It was twelve and twelve while the table was
# twelve rows long, and it went stale the moment the kinetic family was added —
# which draws a twin autocannon as a railgun and, worse, puts the evolved tier
# marks on a base weapon because the arithmetic that decides "is this an
# evolution" was being done with the wrong modulus.
const WPN_BASE := 18
const N_WEAPONS := 34

# Which drawing each of the later base weapons uses. A gatling is an autocannon
# with more barrels and a machine gun is an autocannon with fewer; a twin heavy
# is the pair of barrels the autocannon already draws; a blaster is the ion gun's
# bolt. Named here rather than left to a modulo, because a modulo cannot tell a
# machine gun from a point-defence laser and that is exactly what it did.
const WPN_ICON := {
	12: 0, # gatling   -> autocannon
	13: 0, # twin heavy -> autocannon
	14: 2, # rotary artillery -> mortar
	15: 1, # main gun -> railgun
	16: 0, # machine gun -> autocannon
	17: 5, # blaster -> beam
}
const N_PASSIVES := 9
const N_MODS := 5

const RARITY := [
	Color(0.62, 0.65, 0.70), # common — steel
	Color(0.35, 0.85, 0.45), # uncommon — green
	Color(0.36, 0.72, 1.00), # rare — blue
	Color(1.00, 0.72, 0.28), # the good one — amber
]

# ── entry point ──────────────────────────────────────────────────────────────

# Draws one module's icon, centred on `centre`, `size` pixels across.
#
# `kind` and `id` are the card's own fields, straight out of the snapshot: the
# icon is chosen from the id, never from the name, so two modules cannot end up
# sharing a picture because a string was shortened.
static func draw_module(c: CanvasItem, centre: Vector2, size: float, kind: int, id: int, col: Color,
		rarity: int, dim: bool = false) -> void:
	var k := size / 100.0
	c.draw_set_transform(centre, 0.0, Vector2(k, k))
	_frame(c, col, RARITY[clampi(rarity, 0, 3)], dim)
	if kind == CARD_PASSIVE:
		if id >= 0 and id < N_PASSIVES:
			_passive(c, id, col)
		else:
			_unknown(c, col)
	elif kind == CARD_WEAPON_MOD:
		if id >= 0 and id < N_MODS:
			_mod(c, id, col)
		else:
			_unknown(c, col)
	elif id >= 0 and id < N_WEAPONS:
		var family := int(WPN_ICON.get(id, id % WPN_BASE))
		_weapon(c, family, col, id >= WPN_BASE)
	else:
		_unknown(c, col)
	c.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

# ── primitives ───────────────────────────────────────────────────────────────
#
# Thin wrappers so the shapes below read as shapes. They all take absolute icon
# coordinates in the 100×100 space.

static func _rect(c: CanvasItem, x0: float, y0: float, x1: float, y1: float, col: Color) -> void:
	c.draw_rect(Rect2(x0, y0, x1 - x0, y1 - y0), col, true)

static func _line(c: CanvasItem, x0: float, y0: float, x1: float, y1: float, col: Color, w: float = 2.0) -> void:
	c.draw_line(Vector2(x0, y0), Vector2(x1, y1), col, w, true)

static func _poly(c: CanvasItem, pts: Array, col: Color) -> void:
	var p := PackedVector2Array()
	for v in pts:
		p.append(v)
	c.draw_colored_polygon(p, col)

static func _ring(c: CanvasItem, cx: float, cy: float, r: float, col: Color, w: float = 2.0) -> void:
	c.draw_arc(Vector2(cx, cy), r, 0.0, TAU, 32, col, w, true)

static func _arc(c: CanvasItem, cx: float, cy: float, r: float, a0: float, a1: float, col: Color,
		w: float = 2.0) -> void:
	c.draw_arc(Vector2(cx, cy), r, a0, a1, 32, col, w, true)

# An ellipse outline, as a closed polyline. Godot's draw_arc is circular only,
# and a squashed circle is what makes a coil read as a coil rather than as a
# stack of rings.
static func _oval(c: CanvasItem, cx: float, cy: float, rx: float, ry: float, col: Color, w: float = 2.0,
		segs: int = 24) -> void:
	var pts := PackedVector2Array()
	for i in segs + 1:
		var a := TAU * float(i) / float(segs)
		pts.append(Vector2(cx + cos(a) * rx, cy + sin(a) * ry))
	c.draw_polyline(pts, col, w, true)

static func _dot(c: CanvasItem, cx: float, cy: float, r: float, col: Color) -> void:
	c.draw_circle(Vector2(cx, cy), r, col)

# A small four-point sparkle, for the two icons that are about something
# happening rather than something being.
static func _sparkle(c: CanvasItem, cx: float, cy: float, r: float, col: Color) -> void:
	_poly(c, [Vector2(cx, cy - r), Vector2(cx + r * 0.28, cy - r * 0.28), Vector2(cx + r, cy),
			Vector2(cx + r * 0.28, cy + r * 0.28), Vector2(cx, cy + r),
			Vector2(cx - r * 0.28, cy + r * 0.28), Vector2(cx - r, cy),
			Vector2(cx - r * 0.28, cy - r * 0.28)], col)

static func _chevron(c: CanvasItem, cx: float, cy: float, w: float, h: float, col: Color, lw: float = 2.5) -> void:
	c.draw_polyline(PackedVector2Array([Vector2(cx - w, cy - h * 0.5), Vector2(cx, cy + h * 0.5),
			Vector2(cx + w, cy - h * 0.5)]), col, lw, true)

# ── the frame ────────────────────────────────────────────────────────────────
#
# The one thing every icon has in common. A chamfered plate in the rarity's
# colour with a hairline inside it in the module's own colour; an evolved weapon
# gets a second outline and a tier diamond, so "this is a step above" is visible
# before the silhouette is even read.
static func _frame(c: CanvasItem, col: Color, rarity_col: Color, dim: bool) -> void:
	var fade := 0.55 if dim else 1.0
	var outer := PackedVector2Array([
		Vector2(-32, -44), Vector2(32, -44), Vector2(44, -32), Vector2(44, 32),
		Vector2(32, 44), Vector2(-32, 44), Vector2(-44, 32), Vector2(-44, -32),
		Vector2(-32, -44),
	])
	c.draw_colored_polygon(outer, Color(0.028, 0.033, 0.047, 0.90 * fade))
	c.draw_polyline(outer, Color(rarity_col.r, rarity_col.g, rarity_col.b, 0.90 * fade), 2.0, true)

	var inner := PackedVector2Array()
	for v in outer:
		inner.append(v * 0.90)
	c.draw_polyline(inner, Color(col.r, col.g, col.b, 0.34 * fade), 1.0, true)

# The two marks that say "evolved": a second frame outline, and a diamond sitting
# on the top edge. Both are edge furniture, so they can never collide with the
# silhouette inside.
static func _tier_marks(c: CanvasItem, col: Color) -> void:
	var outer := PackedVector2Array([
		Vector2(-32, -44), Vector2(32, -44), Vector2(44, -32), Vector2(44, 32),
		Vector2(32, 44), Vector2(-32, 44), Vector2(-44, 32), Vector2(-44, -32),
		Vector2(-32, -44),
	])
	var second := PackedVector2Array()
	for v in outer:
		second.append(v * 0.965)
	c.draw_polyline(second, Color(col.r, col.g, col.b, 0.55), 1.0, true)
	_poly(c, [Vector2(0, -50), Vector2(7, -43), Vector2(0, -36), Vector2(-7, -43)], Color(0.03, 0.035, 0.05, 1.0))
	c.draw_polyline(PackedVector2Array([Vector2(0, -50), Vector2(7, -43), Vector2(0, -36), Vector2(-7, -43),
			Vector2(0, -50)]), Color(col.r, col.g, col.b, 0.95), 1.6, true)

# ── weapons ──────────────────────────────────────────────────────────────────
#
# Everything here is drawn as the gun: barrels up, breech down, in the weapon's
# own colour. `family` is the base weapon id, so an evolved form passes its
# parent's family and then adds to it — which is what makes the two read as the
# same gun at two points in its life.
static func _weapon(c: CanvasItem, family: int, col: Color, evolved: bool) -> void:
	var dark := Color(col.r * 0.45, col.g * 0.45, col.b * 0.45, 1.0)
	var mid := Color(col.r * 0.70, col.g * 0.70, col.b * 0.70, 1.0)
	var hot := Color(1.0, 0.96, 0.88, 0.95)
	match family:
		0: _w_autocannon(c, col, dark, mid, hot, evolved)
		1: _w_railgun(c, col, dark, mid, hot, evolved)
		2: _w_mortar(c, col, dark, mid, hot, evolved)
		3: _w_missiles(c, col, dark, mid, hot, evolved)
		4: _w_pd_laser(c, col, dark, mid, hot, evolved)
		5: _w_beam(c, col, dark, mid, hot, evolved)
		6: _w_flak(c, col, dark, mid, hot, evolved)
		7: _w_plasma(c, col, dark, mid, hot, evolved)
		8: _w_ion(c, col, dark, mid, hot, evolved)
		9: _w_arc(c, col, dark, mid, hot, evolved)
		10: _w_mines(c, col, dark, mid, hot, evolved)
		11: _w_drones(c, col, dark, mid, hot, evolved)
		_: _unknown(c, col)
	if evolved:
		_tier_marks(c, col)

# AUTOCANNON / GATLING BATTERY — a block of three barrels over a receiver. The
# gatling keeps the block and doubles it into six, which is the whole joke of
# the evolution.
static func _w_autocannon(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	var n := 6 if evolved else 3
	var w := 7.0 if evolved else 9.0
	var span := 26.0
	_rect(c, -24, 4, 24, 26, dark)
	for i in n:
		var x := -span + float(i) * (span * 2.0 / float(n - 1)) - w * 0.5
		_rect(c, x, -30, x + w, 6, mid)
		_rect(c, x, -35, x + w, -28, hot)
	# Ammo feed: the one asymmetrical element, so the silhouette is not a comb.
	_rect(c, -16, 26, 16, 34, mid)
	if evolved:
		_rect(c, -28, 8, 28, 30, mid)
		_line(c, -30, 20, 30, 20, Color(1.0, 0.9, 0.7, 0.85), 2.0)

# RAILGUN / LANCE BATTERY — a pair of rails with the slug already accelerating
# down them and the coils that drive it. The longest, thinnest silhouette in the
# set; the lance doubles the rails and the coils.
static func _w_railgun(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	var top := -42.0 if evolved else -38.0
	var rail := 15.0 if evolved else 12.0
	# Capacitor bank: three cells, because a railgun is mostly the thing that
	# charges it.
	_rect(c, -22, 22, 22, 38, dark)
	for i in 3:
		_rect(c, -18 + float(i) * 13.0, 25, -10 + float(i) * 13.0, 36, mid)
	# The rails themselves: a dark body with a lit edge, so they read as metal
	# carrying current rather than as two posts.
	for s in 2:
		var sx := -rail if s == 0 else rail
		_rect(c, sx - 5, top, sx + 5, 24, dark)
		_line(c, sx, top + 2, sx, 23, col, 2.0)
	if evolved:
		for s in 2:
			var sx := -rail - 11.0 if s == 0 else rail + 11.0
			_rect(c, sx - 4, top + 6, sx + 4, 24, dark)
			_line(c, sx, top + 8, sx, 23, col, 1.6)
	# Accelerator coils across the rails.
	for i in 2:
		_oval(c, 0, -20 + float(i) * 20, rail + 6, 5.0 if not evolved else 6.0,
				Color(col.r, col.g, col.b, 0.8), 2.2, 20)
	# The slug, with the trail of where it has been.
	_rect(c, -5, -20, 5, -4, hot)
	for i in 3:
		_dot(c, 0, -26 - float(i) * 7.0, 3.2 - 0.8 * float(i), Color(col.r, col.g, col.b, 0.65 - 0.18 * float(i)))
	_arc(c, 0, top, 10, PI * 1.12, PI * 1.88, Color(col.r, col.g, col.b, 0.7), 1.6)

# HE MORTAR / SIEGE MORTAR — a short tube angled off the vertical, a dotted arc
# and a burst where the shell lands. The only diagonal in the weapon set.
static func _w_mortar(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	_line(c, -22, 22, 6, -16, dark, 20.0 if evolved else 16.0)
	_line(c, -22, 22, 6, -16, mid, 7.0)
	_rect(c, -30, 18, -12, 34, dark)
	_rect(c, -30, 18, -12, 22, mid)
	# The arc, dotted: four points along the flight path.
	var pts := [Vector2(6, -22), Vector2(16, -30), Vector2(26, -30), Vector2(33, -24)]
	for i in pts.size():
		_dot(c, pts[i].x, pts[i].y, 2.6 - 0.4 * float(i), Color(col.r, col.g, col.b, 0.85))
	# The burst.
	var by := -22.0
	_dot(c, 36, by, 7.0 if evolved else 5.5, Color(col.r, col.g, col.b, 0.55))
	_dot(c, 36, by, 3.0, hot)
	for i in 8:
		var a := TAU * float(i) / 8.0 + 0.2
		_line(c, 36 + cos(a) * 5.0, by + sin(a) * 5.0, 36 + cos(a) * (11.0 if evolved else 9.0),
				by + sin(a) * (11.0 if evolved else 9.0), Color(col.r, col.g, col.b, 0.8), 1.8)

# MISSILE SALVO / SWARM POD — a cluster of missiles on their fins. The swarm pod
# is the same missile nine times, which is exactly what it is in the game.
static func _w_missiles(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	var slots := [[-15.0, -12.0], [15.0, -12.0], [-15.0, 14.0], [15.0, 14.0]]
	var r := 11.0
	if evolved:
		slots = [[-26.0, -14.0], [0.0, -14.0], [26.0, -14.0], [-26.0, 12.0], [0.0, 12.0], [26.0, 12.0]]
		r = 9.0
	for s in slots:
		var cx: float = s[0]
		var cy: float = s[1]
		_poly(c, [Vector2(cx - r * 0.55, cy - r * 0.5), Vector2(cx, cy - r * 1.5),
				Vector2(cx + r * 0.55, cy - r * 0.5)], col)
		_rect(c, cx - r * 0.55, cy - r * 0.6, cx + r * 0.55, cy + r * 0.7, mid)
		_poly(c, [Vector2(cx - r * 0.55, cy + r * 0.3), Vector2(cx - r, cy + r),
				Vector2(cx - r * 0.55, cy + r)], dark)
		_poly(c, [Vector2(cx + r * 0.55, cy + r * 0.3), Vector2(cx + r, cy + r),
				Vector2(cx + r * 0.55, cy + r)], dark)
		_dot(c, cx, cy + r * 0.95, r * 0.22, hot)

# PD LASER / INTERCEPTOR GRID — a small turret firing a dashed beam. Short and
# frantic: one barrel, a beam broken into dashes, sparks coming off the sides.
static func _w_pd_laser(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	_rect(c, -22, 18, 22, 32, dark)
	_rect(c, -22, 18, 22, 21, mid)
	_dot(c, 0, 16, 14.0, dark)
	_arc(c, 0, 16, 14.0, PI, TAU, col, 2.4)
	_rect(c, -7, -12, 7, 18, mid)
	_rect(c, -7, -12, 7, -6, col)
	if evolved:
		# A grid of emitters rather than one turret.
		for s in 2:
			var sx := -30.0 if s == 0 else 30.0
			_rect(c, sx - 7, 8, sx + 7, 30, dark)
			_rect(c, sx - 7, 8, sx + 7, 11, mid)
			_rect(c, sx - 3, -10, sx + 3, 8, mid)
			_rect(c, sx - 3, -10, sx + 3, -6, col)
	# The beam, as dashes: a laser that is on and off faster than the eye.
	for i in 4:
		var y := -20.0 - float(i) * 8.0
		var w := 5.0 - 0.6 * float(i)
		_rect(c, -w, y - 5.0, w, y, col)
	for i in 3:
		var y := -22.0 - float(i) * 9.0
		_dot(c, -14.0 + float(i), y, 2.4 - 0.5 * float(i), Color(1.0, 1.0, 1.0, 0.85 - 0.2 * float(i)))
		_dot(c, 14.0 - float(i), y, 2.4 - 0.5 * float(i), Color(1.0, 1.0, 1.0, 0.85 - 0.2 * float(i)))

# MINING BEAM / CUTTING LANCE — an emitter head under a solid wedge of light. The
# only filled light shape in the set: everything else is a barrel or a bolt.
static func _w_beam(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	_poly(c, [Vector2(-24, 30), Vector2(24, 30), Vector2(14, 14), Vector2(-14, 14)], dark)
	_poly(c, [Vector2(-9, 14), Vector2(9, 14), Vector2(13, 0), Vector2(-13, 0)], mid)
	var top := -44.0 if evolved else -40.0
	var wide := 20.0 if evolved else 15.0
	var narrow := 10.0 if evolved else 7.0
	_poly(c, [Vector2(-5, 0), Vector2(5, 0), Vector2(wide, top), Vector2(-wide, top)],
			Color(col.r, col.g, col.b, 0.30))
	_poly(c, [Vector2(-3, 0), Vector2(3, 0), Vector2(narrow, top), Vector2(-narrow, top)],
			Color(col.r, col.g, col.b, 0.55))
	_line(c, 0, 0, 0, top, Color(1.0, 1.0, 1.0, 0.9), 2.0)
	_dot(c, 0, top, 4.0, hot)

# FLAK BURST / SHRAPNEL STORM — a stubby barrel and a cone of shrapnel. The cone
# is the whole identity: wide, weak against one hull and lethal against a swarm.
static func _w_flak(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	_poly(c, [Vector2(-18, 32), Vector2(18, 32), Vector2(12, 14), Vector2(-12, 14)], dark)
	_poly(c, [Vector2(-12, 14), Vector2(12, 14), Vector2(8, 4), Vector2(-8, 4)], mid)
	_rect(c, -8, 0, 8, 6, col)
	var rays := 9 if evolved else 7
	var reach := 40.0 if evolved else 34.0
	for i in rays:
		var a := -PI * 0.5 + (float(i) - float(rays - 1) * 0.5) * (0.30 if evolved else 0.25)
		var d := Vector2(cos(a), sin(a))
		# Dashes rather than dots: a cone of fragments reads as a cone only if
		# the eye can follow the lines out of the barrel.
		for j in 3:
			var t0 := 6.0 + float(j) * (reach - 6.0) / 3.0
			var t1 := t0 + (reach - 6.0) / 6.0
			_line(c, d.x * t0, d.y * t0, d.x * t1, d.y * t1,
					Color(col.r, col.g, col.b, 0.85 - 0.18 * float(j)), 2.6 - 0.5 * float(j))
	# The burst at the end of the cone.
	for i in 6:
		var a := TAU * float(i) / 6.0 + 0.3
		_dot(c, cos(a) * reach * 0.95, sin(a) * reach * 0.95, 2.0, Color(col.r, col.g, col.b, 0.6))

# PLASMA CANNON / SUNFIRE CANNON — a finned barrel with the shot already formed
# at the muzzle. The only icon whose payload is bigger than the gun.
static func _w_plasma(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	_rect(c, -20, 6, 20, 34, dark)
	for i in 3:
		_line(c, -22, 12 + float(i) * 8, 22, 12 + float(i) * 8, mid, 3.0)
	_rect(c, -9, -14, 9, 10, mid)
	var r := 18.0 if evolved else 14.0
	var cy := -24.0
	_dot(c, 0, cy, r, Color(col.r, col.g, col.b, 0.22))
	_dot(c, 0, cy, r * 0.7, Color(col.r, col.g, col.b, 0.45))
	_dot(c, 0, cy, r * 0.34, hot)
	_ring(c, 0, cy, r * 0.86, Color(col.r, col.g, col.b, 0.85), 1.6)
	for i in 6:
		var a := TAU * float(i) / 6.0 + 0.3
		_line(c, cos(a) * r * 0.9, cy + sin(a) * r * 0.9, cos(a) * r * 1.35, cy + sin(a) * r * 1.35,
				Color(col.r, col.g, col.b, 0.7), 1.6)

# ION CANNON / DISRUPTOR ARRAY — a coil-wrapped barrel firing through a ring,
# with the discharge drawn inside it. Read against the arc emitter: this one is
# a gun with a ring, that one is a bolt between two posts.
static func _w_ion(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	_rect(c, -16, 2, 16, 34, dark)
	_rect(c, -9, -18, 9, 6, mid)
	for i in 3:
		_oval(c, 0, -4 + float(i) * 9, 18, 5.5, Color(col.r, col.g, col.b, 0.85), 2.0, 20)
	var ry := -30.0
	var rr := 15.0 if evolved else 12.0
	_ring(c, 0, ry, rr, Color(col.r, col.g, col.b, 0.9), 2.2)
	if evolved:
		# A jammer, not just a bigger ion gun: the field it throws is the point,
		# so the discharge radiates as well as arcs.
		_ring(c, 0, ry, rr * 1.5, Color(col.r, col.g, col.b, 0.45), 1.4)
		for i in 6:
			var a := TAU * float(i) / 6.0 + 0.25
			var d := Vector2(cos(a), sin(a))
			_line(c, d.x * rr * 1.8, ry + d.y * rr * 1.8, d.x * rr * 2.5, ry + d.y * rr * 2.5,
					Color(col.r, col.g, col.b, 0.75), 2.0)
	c.draw_polyline(PackedVector2Array([Vector2(-rr * 0.45, ry - rr * 0.35), Vector2(-rr * 0.1, ry),
			Vector2(-rr * 0.3, ry + rr * 0.1), Vector2(rr * 0.2, ry + rr * 0.4), Vector2(rr * 0.45, ry - rr * 0.2)]),
			Color(1.0, 1.0, 1.0, 0.9), 1.6, true)
	# Ground straps, so the coil looks wired to something.
	_line(c, -18, 30, -26, 34, mid, 2.0)
	_line(c, 18, 30, 26, 34, mid, 2.0)

# ARC EMITTER / TESLA CROWN — a post, a bolt, and the node it jumps to. Two
# nodes rather than one, because the weapon's whole idea is the second jump.
static func _w_arc(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	_rect(c, -20, 18, 12, 36, dark)
	_dot(c, -4, 14, 9.0, mid)
	_dot(c, -4, 14, 4.0, Color(col.r, col.g, col.b, 0.6))
	var bolt := PackedVector2Array([Vector2(-4, 6), Vector2(-12, -6), Vector2(-2, -10), Vector2(-10, -22),
			Vector2(2, -26), Vector2(-2, -36)])
	c.draw_polyline(bolt, Color(1.0, 1.0, 1.0, 0.95), 2.2, true)
	_dot(c, -2, -38, 5.0, col)
	# The second node, and the jump to it.
	_dot(c, 30, -6, 6.0, col)
	c.draw_polyline(PackedVector2Array([Vector2(3, -34), Vector2(16, -24), Vector2(12, -16),
			Vector2(26, -10)]), Color(col.r, col.g, col.b, 0.8), 1.8, true)
	if evolved:
		# A crown of nodes: the same bolt, arcing three ways.
		for i in 3:
			var a := -PI * 0.75 + float(i) * 0.55
			var d := Vector2(cos(a), sin(a))
			c.draw_polyline(PackedVector2Array([Vector2(-2, -38), Vector2(d.x * 22, -38 + d.y * 22)]),
					Color(col.r, col.g, col.b, 0.6), 1.6, true)
			_dot(c, d.x * 26, -38 + d.y * 26, 3.5, col)
		_rect(c, -26, 20, -20, 38, mid)
		_rect(c, 14, 20, 20, 38, mid)

# MINE LAYER / MINEFIELD PROJECTOR — spiked charges, and the dotted trail they
# were dropped along. The mines are the silhouette; the trail is the tactic.
static func _w_mines(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	var slots := [[0.0, -14.0], [-17.0, 12.0], [17.0, 12.0]]
	var r := 9.0
	if evolved:
		slots = [[0.0, -12.0], [-20.0, 14.0], [20.0, 14.0], [-22.0, -22.0], [22.0, -22.0], [0.0, 30.0]]
		r = 7.0
	for s in slots:
		var cx: float = s[0]
		var cy: float = s[1]
		for i in 8:
			var a := TAU * float(i) / 8.0 + 0.39
			_line(c, cx + cos(a) * r * 0.7, cy + sin(a) * r * 0.7, cx + cos(a) * r * 1.7,
					cy + sin(a) * r * 1.7, Color(col.r, col.g, col.b, 0.9), 2.0)
		_dot(c, cx, cy, r, dark)
		_ring(c, cx, cy, r * 0.62, mid, 1.8)
		_dot(c, cx, cy, r * 0.26, hot)
	# The drop trail, off the stern.
	for i in 3:
		_dot(c, 34.0 + float(i) * 4.0, 40.0 - float(i) * 8.0, 2.2 - 0.4 * float(i),
				Color(col.r, col.g, col.b, 0.55 - 0.12 * float(i)))

# DRONE BAY / DRONE HIVE — a hangar with its escorts already out. The hive keeps
# the hangar and puts more of them in the air.
static func _w_drones(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color, evolved: bool) -> void:
	var top := 6.0
	_rect(c, -24, top, -17, 36, dark)
	_rect(c, 17, top, 24, 36, dark)
	_rect(c, -24, 30, 24, 36, dark)
	_rect(c, -17, 20, 17, 30, Color(col.r, col.g, col.b, 0.22))
	_rect(c, -17, 30, 17, 33, mid)
	# Drones: a delta with a lit nose.
	var slots := [[-30.0, -20.0, -1.0], [30.0, -20.0, 1.0]]
	if evolved:
		slots = [[-32.0, -14.0, -1.0], [32.0, -14.0, 1.0], [-32.0, 8.0, -1.0], [32.0, 8.0, 1.0]]
	for s in slots:
		var cx: float = s[0]
		var cy: float = s[1]
		var lean: float = s[2]
		_poly(c, [Vector2(cx + lean * 9.0, cy - 9.0), Vector2(cx + 8.0, cy + 7.0), Vector2(cx - 8.0, cy + 7.0)], mid)
		_poly(c, [Vector2(cx + lean * 9.0, cy - 9.0), Vector2(cx + 3.0, cy + 2.0), Vector2(cx - 3.0, cy + 2.0)], col)
		_line(c, cx - 7, cy + 7, cx + 7, cy + 7, Color(col.r, col.g, col.b, 0.8), 2.0)
		_dot(c, cx + lean * 5.0, cy - 3.0, 2.4, hot)
	if evolved:
		# A hive: the bay and more of them, close enough to read as a swarm
		# rather than as corner decoration.
		for i in 3:
			_dot(c, -12.0 + float(i) * 12.0, -22.0, 2.4, Color(col.r, col.g, col.b, 0.8))
		_arc(c, 0, 20, 30, PI * 1.15, PI * 1.85, Color(col.r, col.g, col.b, 0.45), 1.6)
		_arc(c, 0, 20, 30, PI * 0.15, PI * 0.85, Color(col.r, col.g, col.b, 0.30), 1.6)

# ── passives ─────────────────────────────────────────────────────────────────
#
# Nine systems. These are drawn as the part rather than as a symbol of the stat,
# because a symbol (an up arrow, a shield glyph) is exactly the generic icon the
# brief is trying to avoid: a bulkhead door and a plate of armour are different
# objects, and the icons should be different objects.
static func _passive(c: CanvasItem, id: int, col: Color) -> void:
	var dark := Color(col.r * 0.45, col.g * 0.45, col.b * 0.45, 1.0)
	var mid := Color(col.r * 0.70, col.g * 0.70, col.b * 0.70, 1.0)
	var hot := Color(1.0, 0.96, 0.88, 0.95)
	match id:
		0: _p_bulkhead(c, col, dark, mid, hot)
		1: _p_thrusters(c, col, dark, mid, hot)
		2: _p_flux(c, col, dark, mid, hot)
		3: _p_targeting(c, col, dark, mid, hot)
		4: _p_gantry(c, col, dark, mid, hot)
		5: _p_emitter(c, col, dark, mid, hot)
		6: _p_plating(c, col, dark, mid, hot)
		7: _p_hardened(c, col, dark, mid, hot)
		8: _p_fortune(c, col, dark, mid, hot)
		_: _unknown(c, col)

# REINFORCED BULKHEADS — a pressure door: a heavy rim, bolts, and the wheel in
# the middle. Nothing else in the set is a wheel.
static func _p_bulkhead(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	_rect(c, -30, -32, 30, 34, dark)
	_rect(c, -25, -27, 25, 29, Color(col.r * 0.34, col.g * 0.34, col.b * 0.34, 1.0))
	c.draw_rect(Rect2(-25, -27, 50, 56), Color(col.r, col.g, col.b, 0.35), false, 1.4)
	for i in 8:
		var a := TAU * float(i) / 8.0 + 0.39
		_dot(c, cos(a) * 27.0, sin(a) * 29.0, 2.2, mid)
	_ring(c, 0, 1, 15, col, 2.8)
	_ring(c, 0, 1, 5, mid, 2.0)
	for i in 4:
		var a := TAU * float(i) / 4.0 + PI * 0.25
		_line(c, cos(a) * 5, 1 + sin(a) * 5, cos(a) * 15, 1 + sin(a) * 15, col, 2.4)
	_dot(c, 0, 1, 2.0, hot)

# AUXILIARY THRUSTERS — a nozzle and its plume. The plume is three chevrons,
# which is the one shape nothing else in the set uses.
static func _p_thrusters(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	_poly(c, [Vector2(-14, -28), Vector2(14, -28), Vector2(23, -2), Vector2(-23, -2)], dark)
	_poly(c, [Vector2(-11, -28), Vector2(11, -28), Vector2(17, -4), Vector2(-17, -4)], mid)
	_rect(c, -9, -36, 9, -26, Color(col.r * 0.3, col.g * 0.3, col.b * 0.3, 1.0))
	_dot(c, 0, -30, 5.0, hot)
	for i in 3:
		var t := float(i)
		var w := 18.0 - t * 4.0
		_chevron(c, 0, 8 + t * 12.0, w, 10.0, Color(col.r, col.g, col.b, 0.95 - 0.24 * t), 3.0 - 0.5 * t)

# FLUX COIL — a coil. Three windings round a core, two leads, and the spark
# across them.
static func _p_flux(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	_rect(c, -8, -26, 8, 26, dark)
	for i in 3:
		_oval(c, 0, -16 + float(i) * 16, 22, 8, col, 2.6)
	_line(c, -8, 26, -20, 36, mid, 3.0)
	_line(c, 8, 26, 20, 36, mid, 3.0)
	# The discharge: a kinked gap between the leads.
	c.draw_polyline(PackedVector2Array([Vector2(-16, 34), Vector2(-7, 30), Vector2(-2, 38), Vector2(4, 31),
			Vector2(10, 37), Vector2(17, 33)]), Color(1.0, 0.98, 0.9, 0.95), 2.0, true)
	_rect(c, -14, -38, 14, -30, mid)

# TARGETING UPLINK — a reticle with its brackets. Circle, cross, centre dot; the
# only icon in the set that is purely an instrument.
static func _p_targeting(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	_ring(c, 0, 0, 20, col, 2.4)
	_ring(c, 0, 0, 20, Color(col.r, col.g, col.b, 0.25), 7.0)
	for i in 4:
		var a := TAU * float(i) / 4.0
		_line(c, cos(a) * 22, sin(a) * 22, cos(a) * 32, sin(a) * 32, col, 2.6)
	for i in 4:
		var a := TAU * float(i) / 4.0 + PI * 0.25
		_arc(c, cos(a) * 32, sin(a) * 32, 5.0, a + PI * 0.75, a + PI * 1.25, mid, 2.0)
	_dot(c, 0, 0, 3.5, hot)
	_line(c, -7, 0, 7, 0, Color(col.r, col.g, col.b, 0.55), 1.2)
	_line(c, 0, -7, 0, 7, Color(col.r, col.g, col.b, 0.55), 1.2)

# SALVAGE GANTRY — a crane: rail, trolley, cables, magnet, and the scrap it is
# lifting. The only icon with a load under it.
static func _p_gantry(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	_rect(c, -32, -32, 32, -24, dark)
	_rect(c, -32, -32, 32, -29, mid)
	for i in 5:
		_dot(c, -24 + float(i) * 12, -28, 1.8, Color(col.r, col.g, col.b, 0.7))
	_rect(c, -7, -24, 7, -15, mid)
	_line(c, -4, -15, -11, 2, col, 2.0)
	_line(c, 4, -15, 11, 2, col, 2.0)
	_rect(c, -20, 0, 20, 7, mid)
	_rect(c, -20, 7, -12, 19, col)
	_rect(c, 12, 7, 20, 19, col)
	# The load: two pieces of scrap coming up to meet it.
	for i in 2:
		var cx := -12.0 + float(i) * 24.0
		_poly(c, [Vector2(cx, 22), Vector2(cx + 9, 28), Vector2(cx, 34), Vector2(cx - 9, 28)], mid)
		_line(c, cx - 4, 28, cx + 4, 28, Color(col.r, col.g, col.b, 0.6), 1.4)

# SHIELD EMITTER — a projector under the field it makes: a dome, two arcs above
# it, a base. Distinct from the armour plate by being round.
static func _p_emitter(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	_rect(c, -24, 20, 24, 32, dark)
	_rect(c, -24, 20, 24, 24, mid)
	_rect(c, -5, 6, 5, 22, mid)
	_arc(c, 0, 8, 17, PI, TAU, col, 2.6)
	_dot(c, 0, 6, 4.0, hot)
	for i in 2:
		var r := 26.0 + float(i) * 9.0
		_arc(c, 0, 8, r, PI * 1.08, PI * 1.92, Color(col.r, col.g, col.b, 0.75 - 0.28 * float(i)),
				2.2 - 0.4 * float(i))
	for i in 2:
		var sx := -18.0 + float(i) * 36.0
		_line(c, sx, 20, sx * 1.35, 34, mid, 2.0)

# ARMOUR PLATING — three overlapped slanted plates. Slanted is the point: these
# are bolted on over the hull, not built into it.
static func _p_plating(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	for i in 3:
		var y := -30.0 + float(i) * 20.0
		var shade := 1.0 - 0.16 * float(i)
		_poly(c, [Vector2(-28, y + 14), Vector2(28, y), Vector2(28, y + 13), Vector2(-28, y + 27)],
				Color(col.r * 0.55 * shade, col.g * 0.55 * shade, col.b * 0.55 * shade, 1.0))
		_line(c, -28, y + 14, 28, y, Color(col.r, col.g, col.b, 0.95), 2.4)
		for j in 3:
			_dot(c, -18.0 + float(j) * 18.0, y + 20.0 - float(j) * 2.0, 2.0, mid)

# HARDENED SUBSYSTEMS — a solid block. The cube is the stat: a thing with mass
# and faces, as opposed to the plate, which is a thing bolted on.
static func _p_hardened(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	_poly(c, [Vector2(0, -34), Vector2(30, -18), Vector2(0, -2), Vector2(-30, -18)], mid)
	_poly(c, [Vector2(-30, -18), Vector2(0, -2), Vector2(0, 32), Vector2(-30, 16)],
			Color(col.r * 0.5, col.g * 0.5, col.b * 0.5, 1.0))
	_poly(c, [Vector2(30, -18), Vector2(0, -2), Vector2(0, 32), Vector2(30, 16)],
			Color(col.r * 0.34, col.g * 0.34, col.b * 0.34, 1.0))
	c.draw_polyline(PackedVector2Array([Vector2(0, -34), Vector2(30, -18), Vector2(30, 16), Vector2(0, 32),
			Vector2(-30, 16), Vector2(-30, -18), Vector2(0, -34)]), col, 2.2, true)
	c.draw_polyline(PackedVector2Array([Vector2(0, -2), Vector2(0, 32)]), Color(col.r, col.g, col.b, 0.7), 1.4, true)
	_dot(c, 0, 10, 4.0, hot)

# FORTUNE MODULE — a die, showing five. Nothing else in the set is a die, and
# the pips read at any size.
static func _p_fortune(c: CanvasItem, col: Color, dark: Color, mid: Color, hot: Color) -> void:
	var r := 30.0
	_poly(c, [Vector2(-r + 8, -r), Vector2(r - 8, -r), Vector2(r, -r + 8), Vector2(r, r - 8),
			Vector2(r - 8, r), Vector2(-r + 8, r), Vector2(-r, r - 8), Vector2(-r, -r + 8)],
			Color(col.r * 0.42, col.g * 0.42, col.b * 0.42, 1.0))
	c.draw_polyline(PackedVector2Array([Vector2(-r + 8, -r), Vector2(r - 8, -r), Vector2(r, -r + 8),
			Vector2(r, r - 8), Vector2(r - 8, r), Vector2(-r + 8, r), Vector2(-r, r - 8), Vector2(-r, -r + 8),
			Vector2(-r + 8, -r)]), col, 2.4, true)
	var pip := [[-15.0, -15.0], [15.0, -15.0], [0.0, 0.0], [-15.0, 15.0], [15.0, 15.0]]
	for p in pip:
		_dot(c, p[0], p[1], 5.2, Color(0.04, 0.045, 0.06, 1.0))
		_dot(c, p[0], p[1], 3.6, hot)
	_sparkle(c, -34, -30, 9.0, Color(1.0, 0.98, 0.85, 0.9))
	_sparkle(c, 34, 30, 6.5, Color(1.0, 0.98, 0.85, 0.7))

# ── elemental mods ───────────────────────────────────────────────────────────
#
# Five glyphs for five mods, all from the same two ideas: the round the gun fires
# and what happens to it. It bursts, it passes through, it burns, it breaks up,
# and it carries a current.
static func _mod(c: CanvasItem, id: int, col: Color) -> void:
	var dark := Color(col.r * 0.45, col.g * 0.45, col.b * 0.45, 1.0)
	var hot := Color(1.0, 0.96, 0.88, 0.95)
	match id:
		0: _m_blast(c, col, hot)
		1: _m_penetrator(c, col, dark, hot)
		2: _m_incendiary(c, col, dark, hot)
		3: _m_shrapnel(c, col, dark, hot)
		4: _m_electric(c, col, dark, hot)
		_: _unknown(c, col)

static func _m_blast(c: CanvasItem, col: Color, hot: Color) -> void:
	c.draw_circle(Vector2(0, 0), 7.0, hot)
	_ring(c, 0.0, 0.0, 14.0, col, 3.0)
	for i in 8:
		var a := TAU * float(i) / 8.0
		_line(c, cos(a) * 22.0, sin(a) * 22.0, cos(a) * 36.0, sin(a) * 36.0, col, 3.0)

static func _m_penetrator(c: CanvasItem, col: Color, dark: Color, hot: Color) -> void:
	# Two plates and the round through both of them, trail and all.
	_rect(c, -34, -30, -22, 30, dark)
	_rect(c, 12, -30, 24, 30, dark)
	_line(c, -46, 0, 30, 0, col, 5.0)
	_poly(c, [Vector2(36, 0), Vector2(20, -12), Vector2(20, 12)], hot)

static func _m_incendiary(c: CanvasItem, col: Color, dark: Color, hot: Color) -> void:
	# A flame with the round still inside it.
	_poly(c, [Vector2(0, -42), Vector2(22, -6), Vector2(15, 26), Vector2(-15, 26), Vector2(-22, -6)], col)
	_poly(c, [Vector2(0, -16), Vector2(11, 6), Vector2(7, 24), Vector2(-7, 24), Vector2(-11, 6)], dark)
	c.draw_circle(Vector2(0, 9), 7.0, hot)

static func _m_shrapnel(c: CanvasItem, col: Color, dark: Color, hot: Color) -> void:
	c.draw_circle(Vector2(0, 0), 9.0, hot)
	_ring(c, 0.0, 0.0, 15.0, dark, 2.0)
	for i in 10:
		var a := TAU * float(i) / 10.0 + 0.3
		var r1 := 38.0 if i % 2 == 0 else 28.0
		_line(c, cos(a) * 17.0, sin(a) * 17.0, cos(a) * r1, sin(a) * r1, col, 3.0)

static func _m_electric(c: CanvasItem, col: Color, dark: Color, hot: Color) -> void:
	# One bolt, drawn twice: a bright core inside a wider sheath.
	var bolt := PackedVector2Array([Vector2(-6, -46), Vector2(10, -14), Vector2(-4, -8), Vector2(16, 22)])
	c.draw_polyline(bolt, col, 8.0, true)
	c.draw_polyline(bolt, hot, 3.0, true)
	_ring(c, 0.0, 0.0, 30.0, dark, 2.0)

# An id the table does not know. Should not happen — the bridge only ever hands
# over rows from its own table — but a card with no icon is worse than a card
# with a placeholder, and this makes the failure visible instead of empty.
static func _unknown(c: CanvasItem, col: Color) -> void:
	_rect(c, -20, -20, 20, 20, Color(col.r, col.g, col.b, 0.25))
	_line(c, -20, -20, 20, 20, Color(col.r, col.g, col.b, 0.9), 3.0)
	_line(c, -20, 20, 20, -20, Color(col.r, col.g, col.b, 0.9), 3.0)
