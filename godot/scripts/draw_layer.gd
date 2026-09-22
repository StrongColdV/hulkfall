# draw_layer.gd — one pass over the snapshot.
#
# The world is drawn as three CanvasItems rather than one, because Godot's blend
# mode is a property of the item, not of a draw call. The original SDL renderer
# flipped blend mode between individual draws; here the split is by what the
# light does:
#
#   behind   additive, under the hulls — engine plumes and blast fronts
#   ships    ordinary alpha — hulls, wreckage, and the two particle kinds that
#            are made of matter rather than light (smoke and blood, which are
#            dark and would vanish under an additive blend)
#   front    additive, over the hulls — tracers, sparks, embers, muzzle flashes,
#            beams, shield bubbles, and the white flash of a fresh hit
#
# Splitting the particles by kind rather than dumping them all in one additive
# pass is not decoration: a dark smoke puff added to the framebuffer is a no-op,
# which is exactly the bug that made blood invisible in the C renderer until it
# got a pass of its own.
#
# Every field offset comes from HulkfallBattle rather than being written out
# again here. That is not tidiness. An earlier revision of this file hard-coded
# the offsets, drifted from the writer by one float, and the misread projectile
# radius drew a seven-thousand-pixel glow quad that washed out the entire frame.
extends Node2D

const SHIELD := preload("res://scripts/shield_fx.gd")

enum Layer { BEHIND, DEBRIS, SHIPS, FRONT }

@export var layer: Layer = Layer.SHIPS

var battle: HulkfallBattle
var soft: Texture2D # a radial falloff, for every glowing round thing

# What the hulls are lit by, in world space, refilled by gather_lights(). Held
# here rather than in the lighting code because building the list means reading
# the snapshot's sections, and the offsets for those live in this file.
var light_pos := PackedVector2Array()
var light_col := PackedVector3Array()
var light_radius := PackedFloat32Array()

func _ready() -> void:
	# battle is normally assigned by the node that creates this layer; the
	# group lookup is the fallback for a layer placed by hand in a scene.
	if battle == null:
		battle = get_tree().get_first_node_in_group("battle")
	soft = _make_soft_texture(64)

# Generates the radial sprite everything soft is drawn with. Doing it in code
# rather than shipping a PNG keeps the promise the rest of the project makes:
# the art is generated, so there is no asset to lose or to license.
func _make_soft_texture(size: int) -> Texture2D:
	var img := Image.create(size, size, false, Image.FORMAT_RGBA8)
	var c := (size - 1) * 0.5
	for y in size:
		for x in size:
			var d := Vector2(x - c, y - c).length() / c
			var a := clampf(1.0 - d, 0.0, 1.0)
			# Squared falloff: a linear ramp reads as a flat disc with a hard
			# edge once it is blended additively.
			a = a * a
			img.set_pixel(x, y, Color(1.0, 1.0, 1.0, a))
	return ImageTexture.create_from_image(img)

func _draw() -> void:
	if battle == null or not battle.running:
		return
	match layer:
		Layer.BEHIND: _draw_behind()
		Layer.DEBRIS: _draw_debris()
		Layer.SHIPS: _draw_ships()
		Layer.FRONT: _draw_front()

# Where each float section begins. The header, camera and stats sections have
# fixed sizes; everything after them is a running sum of the counts in the
# header times each section's stride.
func _ships_at() -> int:
	return HulkfallBattle.SH_HEADER + HulkfallBattle.SH_CAMERA + HulkfallBattle.SH_STATS

func _shots_at(f: PackedFloat32Array) -> int:
	return _ships_at() + int(f[HulkfallBattle.H_N_SHIPS]) * HulkfallBattle.SH_SHIP

# Muzzle flashes sit between the shots and the particles, matching the order the
# writer fills the buffer in. Every offset below is a running sum, so inserting a
# section means every later one moves: that is exactly the arithmetic that has
# bitten this project twice, which is why the strides come from HulkfallBattle
# and the layout from the generated file rather than from memory.
func _flash_at(f: PackedFloat32Array) -> int:
	return _shots_at(f) + int(f[HulkfallBattle.H_N_SHOTS]) * HulkfallBattle.SH_SHOT

func _fx_at(f: PackedFloat32Array) -> int:
	return _flash_at(f) + int(f[HulkfallBattle.H_N_FLASH]) * HulkfallBattle.SH_MUZZLE

func _debris_at(f: PackedFloat32Array) -> int:
	return _fx_at(f) + int(f[HulkfallBattle.H_N_FX]) * HulkfallBattle.SH_FX

func _shocks_at(f: PackedFloat32Array) -> int:
	return _debris_at(f) + int(f[HulkfallBattle.H_N_DEBRIS]) * HulkfallBattle.SH_DEBRIS

func _shotfx_at(f: PackedFloat32Array) -> int:
	return _shocks_at(f) + int(f[HulkfallBattle.H_N_SHOCKS]) * HulkfallBattle.SH_SHOCK

func _strike_at(f: PackedFloat32Array) -> int:
	return _loot_at(f) + int(f[HulkfallBattle.H_N_LOOT]) * HulkfallBattle.SH_LOOT

func _loot_at(f: PackedFloat32Array) -> int:
	return _shotfx_at(f) + int(f[HulkfallBattle.H_N_SHOTFX]) * HulkfallBattle.SH_SHOTFX + \
			int(f[HulkfallBattle.H_N_DRONES]) * HulkfallBattle.SH_DRONE

# ── what lights the hulls ────────────────────────────────────────────────────

# The hull shader takes a fixed number of lights. A busy frame has more flashes
# than that, so the list is cut to the brightest: what gets dropped is what was
# already lost in something brighter.
const LIGHT_MAX := 12

# Gathers every source of light on the field, in world space.
#
# These are read from the same sections, with the same offsets, that this file
# already draws its glow from. That is the point: a light worked out from its own
# copy of the section arithmetic is a light that will one day sit somewhere the
# flash is not, and this project has already paid for that mistake twice.
#
# An engine plume is included per hull, so ships light each other as they pass.
# It hangs off the stern at the same place _draw_behind puts the plume.
func gather_lights() -> int:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints
	var cand := [] # [energy, position, colour, radius]

	var n_flash := int(f[HulkfallBattle.H_N_FLASH])
	var flash_at := _flash_at(f)
	for k in n_flash:
		var b := flash_at + k * HulkfallBattle.SH_MUZZLE
		var age := f[b + HulkfallBattle.SM_T]
		if age <= 0.01:
			continue
		var cal := f[b + HulkfallBattle.SM_SIZE]
		# A gun going off is the brightest thing on the field, and the radius it
		# throws is a few times the bore rather than a fixed size, so a capital
		# ship's broadside lights more of the fight than a fighter's pea-shooter.
		cand.append([age * cal * 3.0,
				Vector2(f[b + HulkfallBattle.SM_X], f[b + HulkfallBattle.SM_Y]),
				Vector3(f[b + HulkfallBattle.SM_R], f[b + HulkfallBattle.SM_G], f[b + HulkfallBattle.SM_B]),
				cal * 11.0 + 55.0])

	var n_fx := int(f[HulkfallBattle.H_N_FX])
	var fx_at := _fx_at(f)
	for p in n_fx:
		var b := fx_at + p * HulkfallBattle.SH_FX
		var kind := i[battle.i_fx + p * HulkfallBattle.SFI_STRIDE]
		# Smoke and blood do not glow; a burning hull does.
		if kind == HulkfallBattle.FX_SMOKE or kind == HulkfallBattle.FX_BLOOD:
			continue
		var life := f[b + HulkfallBattle.SF_LIFE]
		if life <= 0.01:
			continue
		var size := f[b + HulkfallBattle.SF_SIZE]
		cand.append([life * size * 0.5,
				Vector2(f[b + HulkfallBattle.SF_X], f[b + HulkfallBattle.SF_Y]),
				Vector3(f[b + HulkfallBattle.SF_R], f[b + HulkfallBattle.SF_G], f[b + HulkfallBattle.SF_B]),
				size * 5.0 + 45.0])

	var n_ships := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := _ships_at()
	for s in n_ships:
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		var vx := f[b + HulkfallBattle.SH_VX]
		var vy := f[b + HulkfallBattle.SH_VY]
		var push := clampf(sqrt(vx * vx + vy * vy) / 240.0, 0.16, 1.0)
		if push <= 0.2:
			continue
		var rot := deg_to_rad(f[b + HulkfallBattle.SH_ROT])
		var length := f[b + HulkfallBattle.SH_LENGTH]
		cand.append([push * length * 0.02,
				Vector2(f[b + HulkfallBattle.SH_X], f[b + HulkfallBattle.SH_Y]) + \
						Vector2(0.0, length * 0.46).rotated(rot),
				Vector3(1.0, 0.62, 0.22),
				length * 0.55 + 40.0])

	cand.sort_custom(func(a, b): return a[0] > b[0])

	var n := mini(cand.size(), LIGHT_MAX)
	# The arrays are padded to the shader's declared length: Godot rejects a
	# uniform array whose size does not match what the shader declares.
	light_pos.resize(LIGHT_MAX)
	light_col.resize(LIGHT_MAX)
	light_radius.resize(LIGHT_MAX)
	for k in LIGHT_MAX:
		if k < n:
			light_pos[k] = cand[k][1]
			light_col[k] = cand[k][2]
			light_radius[k] = cand[k][3]
		else:
			light_pos[k] = Vector2.ZERO
			light_col[k] = Vector3.ZERO
			light_radius[k] = 0.0
	return n

# ── behind: engine plumes and blast fronts ───────────────────────────────────

func _draw_behind() -> void:
	var f: PackedFloat32Array = battle.floats

	var n_shocks := int(f[HulkfallBattle.H_N_SHOCKS])
	var shock_at := _shocks_at(f)
	for k in n_shocks:
		var b := shock_at + k * HulkfallBattle.SH_SHOCK
		if f[b + HulkfallBattle.SK_MAX_RADIUS] <= 0.0:
			continue
		var centre := Vector2(f[b + HulkfallBattle.SK_X], f[b + HulkfallBattle.SK_Y])
		var radius := f[b + HulkfallBattle.SK_RADIUS]
		var life := f[b + HulkfallBattle.SK_LIFE_MAX]
		# Bright while it is young and thin, fading as it spreads — a ring that
		# keeps its brightness as it grows reads as a bubble, not as a front.
		var a := life * life
		var col := Color(0.95, 0.35, 0.42) if f[b + HulkfallBattle.SK_FLESH] > 0.5 else Color(1.0, 0.72, 0.36)
		draw_arc(centre, radius, 0.0, TAU, 72, Color(col.r, col.g, col.b, a * 0.55), maxf(2.0, 26.0 * life), true)
		draw_arc(centre, radius * 0.86, 0.0, TAU, 48, Color(col.r, col.g, col.b, a * 0.16),
				maxf(1.0, 14.0 * life), true)

	# Engine plumes: one per hull, behind it, scaled by how hard it is pushing.
	# The snapshot carries no per-module engine positions, so the plume hangs off
	# the stern and grows with speed. From above, a ship under thrust with a
	# bright tail reads correctly even where the nozzle is not exactly right.
	var n_ships := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := _ships_at()
	for s in n_ships:
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		var vx := f[b + HulkfallBattle.SH_VX]
		var vy := f[b + HulkfallBattle.SH_VY]
		var speed := sqrt(vx * vx + vy * vy)
		var rot := deg_to_rad(f[b + HulkfallBattle.SH_ROT])
		var length := f[b + HulkfallBattle.SH_LENGTH]
		var pos := Vector2(f[b + HulkfallBattle.SH_X], f[b + HulkfallBattle.SH_Y]) + \
				Vector2(0.0, length * 0.46).rotated(rot)
		var push := clampf(speed / 240.0, 0.16, 1.0)
		# Sized from a fraction of the hull, not the whole of it: a plume is a
		# nozzle's worth of flame. Sizing it off the full length instead put a
		# screen-filling additive wash behind every capital ship.
		var size := length * 0.045 * (0.7 + 0.9 * push)
		draw_set_transform(pos, rot, Vector2(1.0, 0.35 + 0.9 * push))
		draw_texture_rect(soft, Rect2(-size, -size, size * 2.0, size * 2.0), false,
				Color(1.0, 0.62, 0.22, 0.22 + 0.30 * push))
		draw_texture_rect(soft, Rect2(-size * 0.45, -size * 0.45, size * 0.9, size * 0.9), false,
				Color(1.0, 0.94, 0.80, 0.32 + 0.30 * push))
		draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

# ── wreckage ─────────────────────────────────────────────────────────────────

# On its own layer, under the living hulls. Wreckage is deliberately not lit: it
# is what the fight has already been through, and part of why it reads as
# wreckage is that it has gone dark.
func _draw_debris() -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints

	var n_debris := int(f[HulkfallBattle.H_N_DEBRIS])
	var debris_at := _debris_at(f)
	for d in n_debris:
		var b := debris_at + d * HulkfallBattle.SH_DEBRIS
		var tex: Texture2D = battle.textures.get(i[battle.i_debris + d * HulkfallBattle.SDI_STRIDE])
		if tex == null:
			continue
		var fade := 1.0 if f[b + HulkfallBattle.SD_LIFE_MAX] <= 0.0 else \
				clampf(f[b + HulkfallBattle.SD_LIFE] / f[b + HulkfallBattle.SD_LIFE_MAX], 0.0, 1.0)
		# Wreckage reddens and dims as it cools, then goes out.
		var tint := Color(1.0, 0.72 + 0.28 * fade, 0.62 + 0.38 * fade, minf(1.0, fade * 2.2))
		battle.draw_ship(self, tex, Vector2(f[b + HulkfallBattle.SD_X], f[b + HulkfallBattle.SD_Y]),
				f[b + HulkfallBattle.SD_ROT], f[b + HulkfallBattle.SD_SCALE], tint)

# ── small craft, matter, and the boss bar ────────────────────────────────────

# Living hulls are not drawn here any more. Each is its own lit node — see
# hull_field.gd — because a material belongs to a canvas item, not to a draw
# call, so a shared layer can carry only one shader and that shader could not
# tell one hull's position from another's.
#
# What is left is everything about a ship that should not be lit: strike craft,
# which are drawn shapes rather than sprites and would only smear under a normal
# derived from luminance, the smoke and blood that occlude, and the boss bar,
# which is a readout about the world rather than part of it.
func _draw_ships() -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints

	# A boss gets a health bar over it: the one fight in a level that is a fight
	# rather than a wave, and the player needs to see it ending.
	var n_ships := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := _ships_at()
	for s in n_ships:
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		var base := battle.i_ships + s * HulkfallBattle.SI_STRIDE
		if not (i[base + HulkfallBattle.SI_FLAGS] & HulkfallBattle.SHIPF_BOSS):
			continue
		var length := f[b + HulkfallBattle.SH_LENGTH]
		var bar_w := length * 0.9
		var bar := Rect2(f[b + HulkfallBattle.SH_X] - bar_w * 0.5,
				f[b + HulkfallBattle.SH_Y] - length * 0.85, bar_w, maxf(3.0, length * 0.055))
		draw_rect(bar, Color(0.05, 0.05, 0.07, 0.75), true)
		draw_rect(Rect2(bar.position, Vector2(bar.size.x * f[b + HulkfallBattle.SH_HULL_FRAC], bar.size.y)),
				Color(0.92, 0.28, 0.24, 0.95), true)

	# Matter particles are drawn over the hulls here rather than in the additive
	# pass, because smoke occludes and blood stains.
	# Hangar-launched craft, both sides. A filled arrowhead rather than a sprite:
	# they are small enough at game zoom that a drawn shape reads where a baked
	# hull would just be a smudge, and the two colours are the whole friend-or-foe
	# signal.
	var strike_at := _strike_at(f)
	var strike_i := battle.i_loot + int(f[HulkfallBattle.H_N_LOOT]) * HulkfallBattle.SLI_STRIDE
	for k in int(f[HulkfallBattle.H_N_STRIKE]):
		var b := strike_at + k * HulkfallBattle.SH_STRIKE
		var mine := i[strike_i + k * 2] != 0
		var col := Color(1.0, 0.78, 0.32) if mine else Color(0.95, 0.34, 0.30)
		# Dimmed as it takes damage, so a wing that is being shot up looks it.
		col = col.lerp(Color(0.25, 0.25, 0.28), 1.0 - clampf(f[b + HulkfallBattle.ST_HP], 0.0, 1.0))
		var pos := Vector2(f[b + HulkfallBattle.ST_X], f[b + HulkfallBattle.ST_Y])
		var rot := deg_to_rad(f[b + HulkfallBattle.ST_ROT])
		var nose := Vector2(0, -1).rotated(rot)
		var side := nose.orthogonal()
		var size := 9.0
		draw_colored_polygon(PackedVector2Array([
			pos + nose * size,
			pos - nose * size * 0.55 + side * size * 0.62,
			pos - nose * size * 0.25,
			pos - nose * size * 0.55 - side * size * 0.62,
		]), col)
		# A short engine trail, brighter while it is still accelerating off the
		# deck.
		var clear := f[b + HulkfallBattle.ST_CLEAR]
		var tail := pos - nose * size * (1.4 + 2.2 * (1.0 - clear))
		draw_line(tail, pos - nose * size * 0.5, Color(col.r, col.g, col.b, 0.35 + 0.35 * clear), 1.6, true)

	var n_fx := int(f[HulkfallBattle.H_N_FX])
	var fx_at := _fx_at(f)
	for p in n_fx:
		var b := fx_at + p * HulkfallBattle.SH_FX
		var kind := i[battle.i_fx + p * HulkfallBattle.SFI_STRIDE]
		if kind != HulkfallBattle.FX_SMOKE and kind != HulkfallBattle.FX_BLOOD:
			continue
		var life := f[b + HulkfallBattle.SF_LIFE]
		var size := f[b + HulkfallBattle.SF_SIZE]
		var pos := Vector2(f[b + HulkfallBattle.SF_X], f[b + HulkfallBattle.SF_Y])
		if kind == HulkfallBattle.FX_SMOKE:
			var grow := size * (1.6 - 0.6 * life)
			draw_texture_rect(soft, Rect2(pos.x - grow, pos.y - grow, grow * 2.0, grow * 2.0), false,
					Color(0.16, 0.15, 0.16, life * 0.55))
		else:
			# Arterial red, kept bright enough to read against near-black space.
			# The C renderer needed a second pass with a brighter red for the
			# same reason.
			draw_circle(pos, maxf(1.2, size * 0.9), Color(0.86, 0.14, 0.17, minf(1.0, life * 1.6)))

# ── front: everything made of light ──────────────────────────────────────────

func _draw_front() -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints

	_draw_shots(f, i)
	_draw_flashes(f)

	var n_fx := int(f[HulkfallBattle.H_N_FX])
	var fx_at := _fx_at(f)
	for p in n_fx:
		var b := fx_at + p * HulkfallBattle.SH_FX
		var kind := i[battle.i_fx + p * HulkfallBattle.SFI_STRIDE]
		if kind == HulkfallBattle.FX_SMOKE or kind == HulkfallBattle.FX_BLOOD:
			continue # handled in the ships pass
		var life := f[b + HulkfallBattle.SF_LIFE]
		var size := f[b + HulkfallBattle.SF_SIZE]
		var pos := Vector2(f[b + HulkfallBattle.SF_X], f[b + HulkfallBattle.SF_Y])
		var col := Color(f[b + HulkfallBattle.SF_R], f[b + HulkfallBattle.SF_G], f[b + HulkfallBattle.SF_B], 1.0)
		match kind:
			HulkfallBattle.FX_SPARK:
				# A bright streak along its own velocity.
				var vel := Vector2(f[b + HulkfallBattle.SF_VX], f[b + HulkfallBattle.SF_VY])
				draw_line(pos - vel.normalized() * size * 2.4, pos, Color(col.r, col.g, col.b, life),
						maxf(1.0, size * 0.5), true)
			HulkfallBattle.FX_EMBER:
				# A glowing dot that lingers and drifts.
				var r := maxf(1.0, size) * 3.0
				draw_texture_rect(soft, Rect2(pos.x - r, pos.y - r, r * 2.0, r * 2.0), false,
						Color(col.r, col.g, col.b, life * 0.85))
				draw_circle(pos, r * 0.27, Color(col.r, col.g, col.b, life))
			HulkfallBattle.FX_FLASH:
				# A single hot puff, the core of an explosion.
				var s := size * (0.6 + 0.9 * (1.0 - life))
				draw_texture_rect(soft, Rect2(pos.x - s, pos.y - s, s * 2.0, s * 2.0), false,
						Color(col.r, col.g, col.b, life * 0.9))
				draw_texture_rect(soft, Rect2(pos.x - s * 0.4, pos.y - s * 0.4, s * 0.8, s * 0.8), false,
						Color(1.0, 0.97, 0.9, life))
			HulkfallBattle.FX_ICHOR:
				# The glowing kind, for the parts that were still alive.
				var r2 := maxf(1.2, size * 0.9) * 4.0
				draw_texture_rect(soft, Rect2(pos.x - r2, pos.y - r2, r2 * 2.0, r2 * 2.0), false,
						Color(col.r, col.g, col.b, life * 0.8))
				draw_circle(pos, r2 * 0.25, Color(col.r, col.g, col.b, life))

	# Beams and arcs: traced for a single instant, gone in a fraction of a
	# second, and the brightest thing on screen while they last.
	var n_shotfx := int(f[HulkfallBattle.H_N_SHOTFX])
	var shotfx_at := _shotfx_at(f)
	for k in n_shotfx:
		var b := shotfx_at + k * HulkfallBattle.SH_SHOTFX
		var a := f[b + HulkfallBattle.SX_LIFE]
		var col := Color(f[b + HulkfallBattle.SX_R], f[b + HulkfallBattle.SX_G], f[b + HulkfallBattle.SX_B], 1.0)
		var p0 := Vector2(f[b + HulkfallBattle.SX_X0], f[b + HulkfallBattle.SX_Y0])
		var p1 := Vector2(f[b + HulkfallBattle.SX_X1], f[b + HulkfallBattle.SX_Y1])
		var width := f[b + HulkfallBattle.SX_WIDTH]
		if i[battle.i_shotfx + k * HulkfallBattle.SXI_STRIDE] == 0:
			# Beam: a hot core inside a wide soft sheath.
			draw_line(p0, p1, Color(col.r, col.g, col.b, a * 0.30), width * 3.2, true)
			draw_line(p0, p1, Color(col.r, col.g, col.b, a * 0.70), width * 1.5, true)
			draw_line(p0, p1, Color(1.0, 1.0, 1.0, a), width * 0.6, true)
		else:
			# Arc: jagged, because electricity does not travel in a straight line
			# and the kinks are what say so at a glance.
			var seg := 7
			var pts := PackedVector2Array()
			for sft in seg + 1:
				var u := float(sft) / float(seg)
				var pt := p0.lerp(p1, u)
				if sft > 0 and sft < seg:
					pt += (p1 - p0).normalized().orthogonal() * sin(u * 21.0 + float(k) * 3.1) * width * 2.4
				pts.append(pt)
			draw_polyline(pts, Color(col.r, col.g, col.b, a * 0.55), width * 2.4, true)
			draw_polyline(pts, Color(1.0, 1.0, 1.0, a * 0.9), width * 0.8, true)

	# Shields and the white flash of a fresh hit, both over the hull.
	var n_ships := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := _ships_at()
	# Where the per-ship ripple records start. One section for every hull, in
	# ship order, so a hull's ripples are found by indexing beside it.
	var ripple_at := battle.ripple_at(f)
	var now := f[HulkfallBattle.CAM + HulkfallBattle.C_TIME]
	for s in n_ships:
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		var tex: Texture2D = battle.textures.get(i[battle.i_ships + s * HulkfallBattle.SI_STRIDE + \
				HulkfallBattle.SI_SPRITE])
		if tex == null:
			continue
		var pos := Vector2(f[b + HulkfallBattle.SH_X], f[b + HulkfallBattle.SH_Y])
		var rot := f[b + HulkfallBattle.SH_ROT]
		var wpp := f[b + HulkfallBattle.SH_WORLD_PER_PX]
		# The hit flash is not drawn here any more. It used to be a second,
		# additive copy of the whole hull sprite at half alpha, which cost a full
		# draw for every flashing ship and flattened the hull into a white
		# silhouette at exactly the moment the player is trying to see what is
		# being hit. It is an emissive term in the hull shader now: it lights the
		# plate rather than replacing it, and costs no extra draw. See u_flash in
		# shaders/hull.gdshader.
		var state := int(f[b + HulkfallBattle.SH_SHIELD_STATE])
		# Which hulls get a bubble. Every ship in the simulation carries a
		# shield pool, so this is a drawing decision rather than a data one, and
		# it is the same decision the standalone renderer makes: the player
		# always, and of the enemies only the ones worth picking out of a crowd.
		# A screen where every fighter wears a glowing dome is a screen where
		# the dome means nothing — and it is also the screen this change
		# produced before the size test was added.
		var flags := i[battle.i_ships + s * HulkfallBattle.SI_STRIDE + HulkfallBattle.SI_FLAGS]
		var size_class := i[battle.i_ships + s * HulkfallBattle.SI_STRIDE + HulkfallBattle.SI_SIZE]
		var visible := f[b + HulkfallBattle.SH_SHIELD_MAX] > 0.0 and \
				(f[b + HulkfallBattle.SH_SHIELD_FRAC] > 0.0 or state == 3 or \
				f[b + HulkfallBattle.SH_SHIELD_BREAK] > 0.0)
		var worth := (flags & HulkfallBattle.SHIPF_PLAYER) != 0 or size_class >= HulkfallBattle.SIZE_CRUISER
		# A broken emitter is still drawn while it collapses: that is the one
		# moment in a fight the player must not miss, and after it a dead rim is
		# what tells them the bubble is not merely quiet.
		if visible and worth and (state != 2 or f[b + HulkfallBattle.SH_SHIELD_BREAK] > 0.0):
			# The bubble hugs the hull, a little clear of it. The radius is the
			# same formula the standalone renderer uses — length × 0.72 + 12 —
			# so the field is the same size relative to the ship in both builds;
			# the drawing itself lives in shield_fx.gd, shared with the sheet.
			SHIELD.draw_bubble(self, soft, pos, f[b + HulkfallBattle.SH_LENGTH] * 0.72 + 12.0,
					rot, f[b + HulkfallBattle.SH_SHIELD_FRAC], state, f[b + HulkfallBattle.SH_BEAM],
					f[b + HulkfallBattle.SH_SHIELD_BREAK], f, ripple_at + s * HulkfallBattle.SH_RIPPLES_ALL,
					now)

	# Salvage: small, warm, and pulsing, because it is the thing the player is
	# meant to fly toward.
	var n_loot := int(f[HulkfallBattle.H_N_LOOT])
	var loot_at := _loot_at(f)
	var pulse := 0.75 + 0.25 * sin(f[HulkfallBattle.CAM + HulkfallBattle.C_TIME] * 6.0)
	for k in n_loot:
		var b := loot_at + k * HulkfallBattle.SH_LOOT
		var pos := Vector2(f[b + HulkfallBattle.SL_X], f[b + HulkfallBattle.SL_Y])
		var col := Color(f[b + HulkfallBattle.SL_R], f[b + HulkfallBattle.SL_G], f[b + HulkfallBattle.SL_B], 1.0)
		draw_texture_rect(soft, Rect2(pos.x - 7.0, pos.y - 7.0, 14.0, 14.0), false,
				Color(col.r, col.g, col.b, 0.5 * pulse))
		draw_circle(pos, 2.0, col)


# ── muzzle flashes ───────────────────────────────────────────────────────────
#
# The shape of a gun's flash is decided by the pattern it fires, not by the gun:
# a shotgun blooms down its cone, a ring gun throws a ring, a lance draws a line
# down the barrel. So a player reads what is being fired at them from the flash
# as well as from the rounds, which matters most in the fraction of a second
# before the rounds arrive.
#
# The barrel that actually fired gets the full flash and its idle siblings get a
# quarter, so a two-gun hull reads as two guns rather than as one lamp with two
# bulbs. That split is made on the C side along with the position, because which
# hardpoint a volley left from is simulation knowledge — see HF_SNAP_FLASH.
func _draw_flashes(f: PackedFloat32Array) -> void:
	var n := int(f[HulkfallBattle.H_N_FLASH])
	var at := _flash_at(f)
	for k in n:
		var b := at + k * HulkfallBattle.SH_MUZZLE
		var pos := Vector2(f[b + HulkfallBattle.SM_X], f[b + HulkfallBattle.SM_Y])
		var aim := f[b + HulkfallBattle.SM_AIM]
		var cal := f[b + HulkfallBattle.SM_SIZE]
		var hot := Color(f[b + HulkfallBattle.SM_R], f[b + HulkfallBattle.SM_G], f[b + HulkfallBattle.SM_B])
		var t := f[b + HulkfallBattle.SM_T]
		var fwd := Vector2(cos(aim), sin(aim))

		# The flash grows as it fades, which is what sells it as an expansion
		# rather than as a lamp switching off.
		var r := cal + cal * 1.6 * t

		match int(f[b + HulkfallBattle.SM_PATTERN]):
			HulkfallBattle.SPREAD_CONE:
				if int(f[b + HulkfallBattle.SM_PELLETS]) > 1:
					# A fan of light down the cone the pellets just went down.
					var spread := f[b + HulkfallBattle.SM_SPREAD]
					for j in range(-1, 2):
						var a := aim + float(j) * spread * 0.75
						var rr := r if j == 0 else r * 0.62
						_blob(pos + Vector2(cos(a), sin(a)) * 7.0, rr, Color(hot.r, hot.g, hot.b, 0.75 * t))
				else:
					_blob(pos, r, Color(hot.r, hot.g, hot.b, 0.85 * t))
			HulkfallBattle.SPREAD_RING, HulkfallBattle.SPREAD_STAR:
				# The ring the rounds just left on.
				var count := 8 if int(f[b + HulkfallBattle.SM_PELLETS]) > 6 else 5
				for j in count:
					var a := TAU * float(j) / float(count) + aim
					_blob(pos + Vector2(cos(a), sin(a)) * r * 1.1, r * 0.45, Color(hot.r, hot.g, hot.b, 0.75 * t))
				_blob(pos, r * 0.8, Color(1.0, 1.0, 1.0, 1.0))
			HulkfallBattle.SPREAD_LANCE, HulkfallBattle.SPREAD_RIPPLE:
				# A lance, down the line the queue is already travelling.
				var len := r * (1.0 + float(int(f[b + HulkfallBattle.SM_PELLETS])) * 0.55)
				draw_line(pos, pos + fwd * len, Color(hot.r, hot.g, hot.b, 0.75 * t), _lw(0.6), true)
				_blob(pos, r, Color(1.0, 1.0, 1.0, 1.0))
			HulkfallBattle.SPREAD_SCATTER:
				# Crude: one big, off-centre flash. The offset walks with the
				# volley counter rather than with any random stream, because the
				# renderer must never draw from the simulation's RNG — doing so
				# would make the frame rate part of the simulation.
				var wob := sin(float(k) * 2.1) * r * 0.35
				_blob(pos + Vector2(wob, -wob * 0.6), r * 1.35, Color(hot.r, hot.g, hot.b, 0.8 * t))
			_:
				_blob(pos, r, Color(hot.r, hot.g, hot.b, 0.85 * t))

		if f[b + HulkfallBattle.SM_FIRED] > 0.5:
			_blob(pos, r * 0.42, Color(1.0, 250.0 / 255.0, 230.0 / 255.0, minf(1.0, 235.0 / 255.0 * t)))

# ── rounds in flight ─────────────────────────────────────────────────────────
#
# Every round used to be drawn identically here — one white tracer — while the
# SDL build drew seven distinct looks. That was the last known divergence
# between the two renderers, and it was the visible kind: in one build a player
# could tell a railgun from a plasma cannon by the shot, and in the other every
# barrel in the game looked the same.
#
# The style comes from the weapon that fired the round, not from the collision
# layer. `kind` says how a round is *treated* — a slug, a shell, a missile — and
# `style` says what the weapon declared itself to be. An ion bolt, a plasma bolt
# and a point-defence needle are all "a bullet" to the collision code and
# nothing alike to the eye, and telling them apart is most of what a player
# reads in a fight.
#
# Units: this layer draws in world coordinates under the battle camera, so a
# size written here in world units reaches the screen multiplied by the camera's
# zoom — which is exactly what the C renderer does by hand with its `zoom`
# factor. Nothing below multiplies by zoom. Line *widths* are the one thing that
# differs: SDL draws a one-pixel line at any zoom and Godot scales the width
# with the world, so a tracer is slightly heavier here and grows as the camera
# closes in. That reads as a physical object rather than a screen artefact,
# which is the better of the two, but it is a difference and not an accident.
func _draw_shots(f: PackedFloat32Array, i: PackedInt32Array) -> void:
	var n_shots := int(f[HulkfallBattle.H_N_SHOTS])
	var shots_at := _shots_at(f)

	for k in n_shots:
		var b := shots_at + k * HulkfallBattle.SH_SHOT
		var ib := battle.i_shots + k * HulkfallBattle.SPI_STRIDE
		var from_player := i[ib + HulkfallBattle.SPI_FROM_PLAYER] != 0
		var style := i[ib + HulkfallBattle.SPI_STYLE]
		var kind := i[ib + HulkfallBattle.SPI_KIND]

		var col := Color(f[b + HulkfallBattle.SP_R], f[b + HulkfallBattle.SP_G], f[b + HulkfallBattle.SP_B], 1.0)
		# Enemy fire is cooled off so the player can tell at a glance which
		# tracers are theirs and which are about to hit them. This has no
		# counterpart in the C renderer, which draws a round in its weapon's own
		# colour whoever fired it — one of the few places the Godot build is
		# deliberately ahead rather than behind.
		if not from_player:
			col = Color(col.r * 0.50 + 0.28, col.g * 0.40 + 0.10, col.b * 0.30 + 0.12)

		var pos := Vector2(f[b + HulkfallBattle.SP_X], f[b + HulkfallBattle.SP_Y])
		var prev := Vector2(f[b + HulkfallBattle.SP_PX], f[b + HulkfallBattle.SP_PY])
		var radius := f[b + HulkfallBattle.SP_RADIUS]
		var spin := f[b + HulkfallBattle.SP_SPIN]
		var vel := Vector2(f[b + HulkfallBattle.SP_VX], f[b + HulkfallBattle.SP_VY])
		# The direction of travel, and the speed the lance battery measures its
		# own streak against. Guarded against a round that has not moved yet,
		# which happens on the tick it spawns.
		var sp := vel.length()
		var u := vel / sp if sp > 0.0001 else Vector2.RIGHT

		match style:
			HulkfallBattle.PS_BLOOM:
				# Plasma: a ball of light that swells as it flies, not a streak.
				# The breathing is driven by the round's own spin, so it pulses
				# at a fixed rate rather than flickering with the frame rate.
				var pulse := 1.0 + 0.16 * sin(spin * 1.7)
				var r := radius * pulse
				_blob(pos, r * 2.6, Color(col.r, col.g, col.b, 0.22))
				_blob(pos, r * 1.5, Color(col.r, col.g, col.b, 0.45))
				_blob(pos, r * 0.7, Color(1.0, 1.0, 1.0, 1.0))

			HulkfallBattle.PS_ARC:
				# Ion: a bolt rather than a streak. Three short segments hung off
				# the line of travel and jittered by the round's spin, so it
				# crackles as it goes instead of sliding along like a tracer.
				var len := radius * 3.6
				var p := pos
				for seg in range(1, 4):
					var frac := float(seg) / 3.0
					var j := sin(spin * 2.7 + float(seg) * 2.1) * radius * 0.85
					var nx := pos - u * len * frac - Vector2(-u.y, u.x) * j
					draw_line(p, nx, Color(col.r, col.g, col.b, 0.80), _lw(0.35), true)
					p = nx
				_blob(pos, radius * 0.9, Color(1.0, 1.0, 1.0, 1.0))

			HulkfallBattle.PS_CHARGE:
				# A mine is matter, not light, so it is drawn solid — with a lamp
				# on it that blinks. The blink is the whole tell that the charge
				# is live and not a piece of someone's wreckage. The C renderer
				# switches blend mode mid-round for the dark body; here the body
				# is simply drawn dark under an additive layer, which is what the
				# blend switch was buying.
				var blink := 0.22 + 0.78 * maxf(0.0, sin(spin * 1.1))
				draw_circle(pos, radius * 0.85, Color(58.0 / 255.0, 54.0 / 255.0, 50.0 / 255.0, 240.0 / 255.0))
				_blob(pos, radius * 0.5, Color(col.r, col.g, col.b, 0.30 + 0.70 * blink))

			HulkfallBattle.PS_NEEDLE:
				# Thin, very fast, barely there: a long hairline and a small head.
				draw_line(pos, pos - u * 11.0, Color(col.r, col.g, col.b, 0.90), _lw(0.3), true)
				_blob(pos, radius * 1.4, Color(1.0, 1.0, 1.0, 1.0))

			HulkfallBattle.PS_DRONE:
				# An escort's gun: small, cool, green. Rounder and dimmer than a
				# needle, with the glow doing more of the work than the streak.
				draw_line(pos, pos - u * 9.0, Color(col.r, col.g, col.b, 0.85), _lw(0.4), true)
				_blob(pos, radius * 1.8, Color(col.r, col.g, col.b, 0.55))

			HulkfallBattle.PS_LANCE:
				# A lance is a line rather than a dot, and its length comes from
				# its own speed, so the lance battery draws a longer one than the
				# railgun without either of them stating a length.
				var llen := 18.0 + sp * 0.022
				draw_line(pos, pos - u * llen, Color(col.r, col.g, col.b, 0.95), _lw(0.5), true)
				draw_line(pos, pos - u * llen * 0.55, Color(1.0, 1.0, 1.0, 1.0), _lw(0.5), true)
				_blob(pos, radius * 1.7, Color(1.0, 1.0, 1.0, 1.0))

			_:
				# No style declared, so fall back on what the round is. Kind is
				# the older and coarser of the two questions, and it still has to
				# answer for anything the style list does not cover.
				match kind:
					HulkfallBattle.PK_SLUG:
						# A railgun round is a line, not a dot: the length is the
						# tell that it will go through whatever it meets.
						var slen := 26.0
						draw_line(pos, pos - u * slen, Color(col.r, col.g, col.b, 0.95), _lw(0.5), true)
						draw_line(pos, pos - u * slen * 0.5, Color(1.0, 1.0, 1.0, 1.0), _lw(0.5), true)
					HulkfallBattle.PK_SHELL:
						_blob(pos, radius * 1.5, Color(col.r, col.g, col.b, 0.95))
					HulkfallBattle.PK_MISSILE:
						draw_line(pos, pos - u * 12.0, Color(1.0, 150.0 / 255.0, 60.0 / 255.0, 150.0 / 255.0),
								_lw(0.4), true)
						_blob(pos, radius * 1.1, Color(1.0, 1.0, 1.0, 1.0))
					_:
						# Everything else is a tracer: the streak from last tick's
						# position to this one, which is what makes fast fire
						# legible.
						var tail := prev if prev.distance_squared_to(pos) > 0.01 else pos - u * 6.0
						draw_line(tail, pos, Color(col.r, col.g, col.b, 0.45), _lw(radius * 1.6), true)
						draw_line(tail, pos, col, _lw(radius * 0.8), true)
						_blob(pos, radius * 4.0, Color(col.r, col.g, col.b, 0.5))

# One glowing disc. The C renderer builds these as a triangle fan with the core
# colour at the hub and a transparent rim; this uses the same radial falloff
# sprite as everything else in this file, which is a squared ramp rather than
# the fan's linear one — slightly tighter in the middle and softer at the edge.
# That difference was already here before the styles were ported, and it reads
# better additively than a linear ramp does.
func _blob(centre: Vector2, r: float, col: Color) -> void:
	if r <= 0.01:
		return
	draw_texture_rect(soft, Rect2(centre.x - r, centre.y - r, r * 2.0, r * 2.0), false, col)

# A line width in world units, floored so that a hairline round stays visible.
func _lw(w: float) -> float:
	return maxf(0.7, w)