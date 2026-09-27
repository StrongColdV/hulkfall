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

# The generated snapshot layout, read here directly rather than through
# HulkfallBattle, for the reason shot_fx.gd gives: the re-export is a second
# place a constant can go missing from, and this file has already been bitten by
# a value that was in the header and not in the re-export.
const L := preload("res://scripts/hf_layout.gd")

enum Layer { BEHIND, DEBRIS, SHIPS, FRONT }

@export var layer: Layer = Layer.SHIPS

var battle: HulkfallBattle
var soft: Texture2D # a radial falloff, for every glowing round thing
# The same brush with a hotter middle, for the core of an explosion. Two
# textures rather than one because the difference between a puff and a flash is
# the falloff and not the size: see _make_core_texture.
var core: Texture2D
# Development only, reached through --no-wash. The light a blast throws on the
# sky around it, which has to be switchable or it can only be admired.
var wash := true
# Development only, reached through --no-shield: the whole shield pass off. See
# the note in battle.gd — an intact shield draws nothing, so the pass can only be
# measured against the same frame without it.
var shields := true
# Development only, reached through --no-plume: the engine plumes and the
# manoeuvring thrusters off, so the same frame can be rendered with and without
# them. The question "do the ships show fire out of the back" is a question about
# a difference, and a difference needs both halves of it.
var plumes := true
# The gun overlay: what each of the player's mounts covers, where its barrels are
# laid and how wide its pattern is — the arcs-and-dispersion picture, switched on
# and off with a key while flying (G), and reachable from the command line with
# --guns so a frame can be taken of it. It is a *reading* of the mount model
# rather than decoration: a gun that is silent because the turret is across its
# nest and a gun that is silent because it is still coming round look the same
# from outside, and this is the difference drawn.
var guns := false
var gun_buf := PackedInt32Array()
# Where the hull's engines, thrusters and guns are, straight from the drawing's
# own mount list. See _draw_player_drive.
var fix_buf := PackedInt32Array()
# How many fixture records the player's hull has this frame, and whether her
# drive is drawn from them rather than from the generic stern plume. A member
# rather than a local because the plume pass and the pass that draws them are in
# two different functions — which is what a scope error here looks like.
var player_fix := 0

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
	core = _make_core_texture(64)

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

# The same brush with a much tighter falloff, for the middle of a flash.
#
# A squared ramp is right for light in the air and wrong for the core of a
# blast: it puts most of the brightness at the edge of its disc, so a fireball
# drawn with it is a soft ball with no middle. The user described the result
# exactly — "небольшими вспышками" — and the fix is not a smaller disc but a
# hotter one: this ramp keeps half its alpha inside a quarter of the radius, so
# the same disc reads as a point of light with a halo rather than as a puff.
func _make_core_texture(size: int) -> Texture2D:
	var img := Image.create(size, size, false, Image.FORMAT_RGBA8)
	var c := (size - 1) * 0.5
	for y in size:
		for x in size:
			var d := Vector2(x - c, y - c).length() / c
			var a := clampf(1.0 - d, 0.0, 1.0)
			a = a * a * a * a
			img.set_pixel(x, y, Color(1.0, 1.0, 1.0, a))
	return ImageTexture.create_from_image(img)

func _draw() -> void:
	if battle == null or not battle.running:
		return
	match layer:
		Layer.BEHIND: _draw_behind()
		Layer.DEBRIS: _draw_debris()
		Layer.SHIPS: _draw_ships()
		Layer.FRONT:
			_draw_front()
			if guns:
				_draw_guns()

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

# Strike craft come after the ripples. The chain that says where is in battle.gd,
# which is the only copy of it: this had one of its own and forgot the ripple
# section, so the whole wing was drawn from another section's records at the
# world origin. See battle.gd's strike_at and the check that guards it.
func _strike_at(f: PackedFloat32Array) -> int:
	return battle.strike_at(f)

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
		#
		# Both the energy and the reach went up, which is the "улучши свет" half
		# of the request: at eleven bores and fifty-five units, a gun lit its own
		# barrel and very little else, so a broadside that fills the screen with
		# light left every hull around it unlit. Fourteen bores and seventy units
		# is the same light with a longer throw — measured on a staged broadside,
		# it is the difference between the flash being a decal on the ship that
		# fired it and the ship next to it being lit by it.
		cand.append([age * cal * 4.0,
				Vector2(f[b + HulkfallBattle.SM_X], f[b + HulkfallBattle.SM_Y]),
				Vector3(f[b + HulkfallBattle.SM_R], f[b + HulkfallBattle.SM_G], f[b + HulkfallBattle.SM_B]),
				cal * 14.0 + 70.0])

	var n_fx := int(f[HulkfallBattle.H_N_FX])
	var fx_at := _fx_at(f)
	for p in n_fx:
		var b := fx_at + p * HulkfallBattle.SH_FX
		var kind := i[battle.i_fx + p * HulkfallBattle.SFI_STRIDE]
		# Smoke and blood do not glow; a burning hull does. Neither does the
		# flare: it is the camera inventing light that is not there, and the
		# fireball underneath it is already in this list. Counting both lit every
		# explosion twice.
		if kind == HulkfallBattle.FX_SMOKE or kind == HulkfallBattle.FX_BLOOD \
				or kind == HulkfallBattle.FX_FLARE:
			continue
		var life := f[b + HulkfallBattle.SF_LIFE]
		if life <= 0.01:
			continue
		var size := f[b + HulkfallBattle.SF_SIZE]
		# A blast's light is not proportional to how far through its life it is.
		# An explosion is brightest on the tick it happens and drops away in a
		# fifth of a second, and a light that faded linearly over the flash's own
		# two-tenths of a second left every hull around it dark for the frame
		# that mattered. Squared, so the light arrives with the blast.
		var energy := life * life * size * 0.5
		var reach := size * 5.0 + 45.0
		if kind == HulkfallBattle.FX_FLASH:
			# The flash is the blast. It throws light an order of magnitude
			# further than a burning ember of the same radius, and a capital
			# going up has to light the ships that killed it.
			energy = life * life * size * 1.6
			reach = size * 11.0 + 120.0
		cand.append([energy,
				Vector2(f[b + HulkfallBattle.SF_X], f[b + HulkfallBattle.SF_Y]),
				Vector3(f[b + HulkfallBattle.SF_R], f[b + HulkfallBattle.SF_G], f[b + HulkfallBattle.SF_B]),
				reach])

	# Burning wreckage throws light too. A field of it after a big kill should be
	# warm, and until this was here the debris was drawn glowing and lit nothing.
	var n_debris := int(f[HulkfallBattle.H_N_DEBRIS])
	var debris_at := _debris_at(f)
	for d in n_debris:
		var b := debris_at + d * HulkfallBattle.SH_DEBRIS
		var burn := f[b + HulkfallBattle.SD_BURN]
		if burn <= 0.05:
			continue
		var size := maxf(f[b + HulkfallBattle.SD_W], f[b + HulkfallBattle.SD_H]) * 0.5
		cand.append([burn * size * 0.10,
				Vector2(f[b + HulkfallBattle.SD_X], f[b + HulkfallBattle.SD_Y]),
				Vector3(1.0, 0.55, 0.22),
				size * 2.2 + 60.0])

	var n_ships := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := _ships_at()
	for s in n_ships:
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		# The engine's own output, not the hull's speed: the light a drive throws
		# is the drive's, and a ship coasting with its throttle closed throws
		# none. See the plume pass below for why that distinction matters.
		var push := clampf(maxf(f[b + HulkfallBattle.SH_DRIVE], 0.0), 0.16, 1.0)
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

	# The shader declares twelve slots, so the arrays are always twelve long —
	# Godot rejects a uniform array whose size disagrees with the declaration.
	# The *count* is the profile's, though: `low` lights a hull with eight of
	# them and the four unused slots are zeroed, which costs a shader branch and
	# no light. See quality.gd.
	var n := mini(cand.size(), HFQuality.light_max)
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
	var i: PackedInt32Array = battle.ints

	# A blast front is not drawn.
	#
	# It used to be two concentric arcs expanding from the centre — a thin bright
	# ring and a fainter one inside it — and it was the single most cartoonish
	# thing on the screen: a perfect circle is the one shape an explosion never
	# is, and it read as a ripple in water rather than as a shock in vacuum. The
	# front itself stays in the simulation, where it is real: it pushes hulls and
	# wreckage off their line and sweeps incoming fire out of the air. What went
	# is the ring drawn on top of it, which said "something round happened here"
	# over the fireball that was already saying it properly.

	# Engine plumes: one per hull, behind it, scaled by how hard its engines are
	# working. The snapshot carries no per-module nozzle positions for a hull
	# without a mount list, so the plume hangs off the stern; what it is scaled by
	# is `drive`, the engine's own output, and not the hull's speed.
	#
	# That distinction is the whole of "the ship must be heavy". Drawn from speed,
	# the flame was identical for a hull under full power and one that had cut its
	# throttle an hour ago and was still coasting, and it appeared only *after* the
	# ship had already moved — a torch that follows the ship rather than one that
	# pushes it. Drawn from the engine's output, the flame comes up as the drive
	# winds up, before the hull has moved anywhere, and a coasting ship is dark.
	var n_ships := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := _ships_at()
	# The player's own drive is drawn from her mount list, further down, when the
	# drawing has one — which Filia's does, and every hull that came off a
	# generator does not.
	player_fix = 0
	if plumes and battle.sim != null:
		# Twenty-four records: the most engines and thrusters a drawn hull can
		# carry, plus a gun for every mount — the same sum the C side's own cap is
		# written as. A buffer one record short of it loses the *guns*, because
		# they are the records that come last.
		if fix_buf.size() < HulkfallBattle.FIX_STRIDE * 24:
			fix_buf.resize(HulkfallBattle.FIX_STRIDE * 24)
		player_fix = battle.sim.player_fixtures(fix_buf)
	for s in n_ships if plumes else 0:
		if s == 0 and player_fix > 0:
			continue
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		# The hull's artwork handle: the extent below is cached under it, and the
		# flame has to know where the hull it belongs to actually ends. This loop
		# did not need a handle until then.
		var handle := i[battle.i_ships + s * HulkfallBattle.SI_STRIDE + HulkfallBattle.SI_SPRITE]
		var rot := deg_to_rad(f[b + HulkfallBattle.SH_ROT])
		var length := f[b + HulkfallBattle.SH_LENGTH]
		var pos := Vector2(f[b + HulkfallBattle.SH_X], f[b + HulkfallBattle.SH_Y]) + \
				Vector2(0.0, length * 0.46).rotated(rot)
		# The engine's output, not the hull's speed. Floored a little rather than
		# at zero: a hull with its throttle closed and no drive at all still shows
		# a faint wash, which is the heat in the nozzles, and it is also what keeps
		# a formation of coasting ships from reading as dead.
		var drive := f[b + HulkfallBattle.SH_DRIVE]
		var push := clampf(absf(drive), 0.0, 1.0)
		if drive < 0.0:
			push = 0.0 # backing down is the retros, drawn as puffs, not as a plume
		var push_v := clampf(push, 0.16, 1.0)
		# Where the hull's own artwork ends, in world units: the half-width across
		# and the distance aft to the last opaque row. Not `length`: the sprite is
		# baked with a margin, so `length * 0.5` is outside the picture and
		# `length * 0.46` — where the flame used to sit — is *inside* the hull,
		# under the sprite, where it drew nothing at all. Both mistakes at once,
		# and the effect was invisible: measured with --no-plume, zero pixels.
		var ext := battle.hull_extent(handle)
		var half_w: float = ext.x if ext.x > 0.0 else length * 0.16
		var aft: float = ext.y if ext.y > 0.0 else length * 0.46
		# A nozzle's worth of flame, not the whole hull's: the size is a fraction
		# of the hull because that is what a plume is proportional to, and the
		# fraction was measured against the hull rather than guessed — a flame
		# that is a third of the ship's width reads as fire, and one the size of
		# the ship reads as an explosion.
		var size := maxf(half_w * 0.55, length * 0.055) * (0.75 + 0.85 * push_v)
		# Centred past the stern so that most of the flame is in open space: an
		# exhaust that only overlaps the hull it comes out of is a glow on the
		# plating, which is what the old one was.
		var at := pos + Vector2(0.0, aft - length * 0.46 + size * 0.45).rotated(rot)
		# Narrow across the hull and long along it, which is the one shape an
		# exhaust plume has; the length grows with how hard the ship is pushing.
		#
		# Three layers instead of two, and the third one is the "soft light" half
		# of the request. This layer is additive, so a wide dim disc is not a
		# shape on the screen — it is light spilling onto the plating around the
		# nozzle and into the space behind it, which is what makes a plume read as
		# a source rather than as a decal. The other two are brighter than they
		# were and narrower, so the glow pass picks the core up: at an alpha of
		# 0.34 the brightest thing in the flame never crossed a 0.92 threshold.
		draw_set_transform(at, rot, Vector2(1.15, 1.5 + 1.8 * push))
		draw_texture_rect(soft, Rect2(-size * 1.9, -size * 1.9, size * 3.8, size * 3.8), false,
				Color(1.0, 0.42, 0.13, 0.09 + 0.11 * push))
		draw_set_transform(at, rot, Vector2(0.55, 0.9 + 1.1 * push))
		draw_texture_rect(soft, Rect2(-size, -size, size * 2.0, size * 2.0), false,
				Color(1.0, 0.58, 0.20, 0.30 + 0.38 * push))
		draw_set_transform(at, rot, Vector2(0.34, 0.78 + 1.05 * push))
		draw_texture_rect(soft, Rect2(-size * 0.5, -size * 0.5, size, size), false,
				Color(1.0, 0.95, 0.82, 0.44 + 0.40 * push))
		draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

		# Manoeuvring thrusters. The user asked for them animated on the sides,
		# and a sideslip is the one thing about how a hull is being flown that a
		# single frame of the snapshot actually contains: turn rate is a
		# difference between two frames and reading it here would make the
		# picture depend on how many frames came before, which is the end of a
		# screenshot being evidence.
		#
		# So the tell is which thrusters are firing. A ship being pushed to
		# starboard has its port thrusters lit, because that is where the exhaust
		# goes, and the plume points the way the
		# exhaust goes — out of the side it is on. Two of them, fore and aft,
		# because one puff on the centreline reads as a glitch and two read as a
		# hull being steered.
		var rightv := Vector2(cos(rot), sin(rot))
		# The thrusters' own effort, not the hull's sideways velocity. Read from
		# the velocity, the puffs were the *result* of a slide and appeared after
		# it, and a hull that had been shoved sideways by a blast threw flame out
		# of its flank for as long as the shove lasted. Read from the helm, they
		# are the thrusters working: they come on as the nozzles wind up, and a
		# ship coasting or drifting shows none. See HF_SSH_STEER.
		var side := clampf(f[b + HulkfallBattle.SH_STEER], -1.0, 1.0)
		# How many of them are still there. The plumes are drawn from the hull's
		# own sideways velocity, so without this a ship whose manoeuvring
		# thrusters have all been shot off still throws flame out of its flanks
		# and still turns at half rate — the picture and the simulation
		# disagreeing about the same ship in the same frame.
		var authority := f[b + HulkfallBattle.SH_MANOEUVRE]
		var lit := clampf((authority - 0.5) * 2.0, 0.0, 1.0)
		if absf(side) > 0.06 and lit > 0.02:
			var lean := absf(side) * lit
			for k in 2:
				# Outside the flank, not on it: the same mistake the main plume
				# made, one axis over — a puff drawn `length * 0.15` off the
				# centreline is inside a hull whose half-width is more than that,
				# so a ship sliding sideways showed nothing at all.
				var rsize := maxf(half_w * 0.15, length * 0.017) * (0.45 + 0.85 * lean)
				# `puff_at`, not `at`: the main plume above declares `at` in the
				# same function, and GDScript refuses the second declaration —
				# with a parse error, which means the *whole* layer script fails
				# to load. The game then runs with no world drawn at all and
				# prints one error per frame, which is exactly what it did for
				# the whole of one evening while I looked for it in the plumes.
				var puff_at := pos + Vector2(0.0, length * (0.02 + 0.16 * float(k))).rotated(rot) 						- rightv * signf(side) * (half_w + rsize * 0.35)
				# Pointed along the exhaust: away from the hull, on the side the
				# thrust is pushing from.
				var aim := rot + signf(side) * PI * 0.5
				draw_set_transform(puff_at, aim, Vector2(1.0, 0.35 + 0.9 * lean))
				# Warm, like the main plume, and it used to be cold.
				#
				# `Color(0.72, 0.86, 1.0)` over `Color(0.94, 0.97, 1.0)` is ice
				# blue, drawn as two soft discs the width of a fist on the flank
				# of the hull. On a strafing enemy — and every orbiting enemy now
				# strafes, permanently — both are lit for the whole fight, and the
				# report was exactly that: "голубые пятна у врагов у корпуса,
				# убери, это, видимо, ошибка". It read as an error because a
				# drive plume that is not the colour of the drive plume in the
				# same frame is one. Same two layers, same shape, exhaust colours.
				draw_texture_rect(soft, Rect2(-rsize, -rsize, rsize * 2.0, rsize * 2.0), false,
						Color(1.0, 0.46, 0.15, (0.12 + 0.28 * lean) * (1.0 - 0.35 * float(k))))
				draw_texture_rect(soft, Rect2(-rsize * 0.45, -rsize * 0.45, rsize * 0.9, rsize * 0.9), false,
						Color(1.0, 0.80, 0.52, (0.16 + 0.30 * lean) * (1.0 - 0.35 * float(k))))
				draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

	if plumes and player_fix > 0:
		# The player's own drive, at the places her drawing puts it: two nozzles
		# either side of the stern grate, eight thrusters inside the hull, and a
		# flash at each gun. See _draw_player_drive.
		var pb := ships_at
		# Two numbers, and neither of them is the hull's speed: the engines'
		# output for the nozzles and the thrusters' for the puffs. A hull sliding
		# sideways with its engines cold is a hull throwing puffs and no flame,
		# which is what it looks like from outside.
		_draw_player_drive(
				Vector2(f[pb + HulkfallBattle.SH_X], f[pb + HulkfallBattle.SH_Y]),
				deg_to_rad(f[pb + HulkfallBattle.SH_ROT]),
				clampf(f[pb + HulkfallBattle.SH_DRIVE], -1.0, 1.0),
				f[pb + HulkfallBattle.SH_STEER],
				f[pb + HulkfallBattle.SH_LENGTH])

# ── wreckage ─────────────────────────────────────────────────────────────────

# On its own layer, under the living hulls. Wreckage is deliberately not lit: it
# is what the fight has already been through, and part of why it reads as
# wreckage is that it has gone dark.
func _draw_debris() -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints

	# The wreckage has its own field of nodes when the profile can afford one —
	# a shard's broken edge needs a material per piece, which a shared layer
	# cannot give it. See debris_field.gd. In the `low` profile this pass is
	# still what draws the wreckage, and it draws exactly what it always did.
	if HFQuality.charred_edges and battle.debris_field != null and battle.debris_field.visible:
		return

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

# ── small craft and matter ───────────────────────────────────────────────────

# Living hulls are not drawn here any more. Each is its own lit node — see
# hull_field.gd — because a material belongs to a canvas item, not to a draw
# call, so a shared layer can carry only one shader and that shader could not
# tell one hull's position from another's.
#
# What is left is everything about a ship that should not be lit: strike craft,
# which are drawn shapes rather than sprites and would only smear under a normal
# derived from luminance, and the smoke and blood that occlude.
#
# A boss has no health bar. It used to: a red strip over the hull, and the
# strip was the reason the ship under it did not have to say anything. What
# says it now is the ship — modules come off it, and a hull with its plating
# gone reads as a hull that is losing, which is a thing the player can see from
# anywhere on the field instead of a number they have to look up to read.
func _draw_ships() -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints

	# The player's own mounts, before anything else in this layer: a patch belongs
	# over the hull it was cut out of and under the smoke that drifts across it.
	_draw_mounts()

	# A ring around an elite, a red double ring around a boss. The C renderer
	# has drawn these since it existed and this one never did, which is the
	# reason the boss bar was the only thing in the game marking a boss at all —
	# and taking the bar away without this would have left a boss with no mark
	# of any kind. A ring is not a readout about the ship, it is a way to pick
	# the dangerous hull out of a swarm at a glance: without it an elite is just
	# another ship that inexplicably takes ten times as long to kill.
	#
	# Drawn in world units under the battle camera, so the radius grows with the
	# hull and the ring stays around it at any zoom.
	var n_ships := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := _ships_at()
	for s in n_ships:
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		var base := battle.i_ships + s * HulkfallBattle.SI_STRIDE
		var flags := i[base + HulkfallBattle.SI_FLAGS]
		var boss := (flags & HulkfallBattle.SHIPF_BOSS) != 0
		var elite := (flags & HulkfallBattle.SHIPF_ELITE) != 0
		if not (boss or elite):
			continue
		var pos := Vector2(f[b + HulkfallBattle.SH_X], f[b + HulkfallBattle.SH_Y])
		var length := f[b + HulkfallBattle.SH_LENGTH]
		var r := length * 0.5 + (22.0 if boss else 9.0)
		var col := Color(0.95, 0.22, 0.20, 0.9) if boss else Color(1.0, 0.59, 0.27, 0.63)
		draw_arc(pos, r, 0.0, TAU, 40, col, 2.0 if boss else 1.0, true)
		if boss:
			draw_arc(pos, r * 0.86, 0.0, TAU, 40, Color(0.95, 0.22, 0.20, 0.35), 1.0, true)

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

# A deterministic pseudo-random number in 0..1 from one float.
#
# The flecks inside a fireball and the wobble on a blast front both need sparse
# irregularity, and neither may read TIME: the same seed has to draw the same
# frame, which is the rule the whole project rests on. A hash of the particle's
# own position is stable across frames, so the flecks belong to the particle
# rather than to the moment it was drawn, and they do not shimmer as it moves.
func _noise(v: float) -> float:
	var x := sin(v * 12.9898 + 78.233) * 43758.5453
	return x - floor(x)


# ── front: everything made of light ──────────────────────────────────────────

func _draw_front() -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints

	_draw_shots(f, i)
	_draw_flashes(f)
	_draw_shocks(f)
	_draw_fx(f, i)

# The blast front the simulation has always computed and this renderer has
# never drawn.
#
# `hf_shock` is not decoration: it is what actually damages, pushes and sweeps
# the field, and it has a real radius that grows over a real lifetime. C drew it
# as a ring and the port dropped it, which is why an explosion here had no edge
# — the fireball was a bright shape that grew and the space around it did not
# know a front had gone past.
#
# Not a perfect circle, and that is the whole difficulty. The plan's own rule is
# that a blast is never a compass circle; the earlier attempt at this in the C
# renderer "read as a ripple in water", which is exactly what an evenly spaced
# ring on a dark field looks like. So the radius wobbles a few per cent around
# the true one — the true radius is what does the damage and is not negotiable,
# only its drawing is — and the wobble is a function of the angle alone, so the
# same frame still draws the same ring.
func _draw_shocks(f: PackedFloat32Array) -> void:
	var n := int(f[HulkfallBattle.H_N_SHOCKS])
	if n <= 0:
		return
	var at := _shocks_at(f)
	for k in n:
		var b := at + k * HulkfallBattle.SH_SHOCK
		var life := f[b + HulkfallBattle.SK_LIFE]
		var life_max := maxf(f[b + HulkfallBattle.SK_LIFE_MAX], 0.001)
		if life <= 0.0:
			continue
		var age := 1.0 - life / life_max
		var radius := f[b + HulkfallBattle.SK_RADIUS]
		if radius < 2.0:
			continue
		var pos := Vector2(f[b + HulkfallBattle.SK_X], f[b + HulkfallBattle.SK_Y])
		var flesh := f[b + HulkfallBattle.SK_FLESH] > 0.5
		var fade := life / life_max
		# A shock front is fastest at the start and thins as it goes: the ring
		# that is left of it is the ragged outer edge, not the front itself.
		var col := Color(0.95, 0.78, 0.55) if flesh else Color(0.62, 0.78, 1.0)
		var seg := 34
		var pts := PackedVector2Array()
		for s in seg + 1:
			var a := TAU * float(s) / float(seg)
			var wob := 1.0 + 0.045 * sin(a * 3.0 + float(k)) + 0.025 * sin(a * 7.0 - float(k) * 1.7)
			pts.append(pos + Vector2(cos(a), sin(a)) * radius * wob)
		draw_polyline(pts, Color(col.r, col.g, col.b, fade * fade * 0.30), maxf(1.0, radius * 0.030), true)
		if age < 0.18:
			# A bright thin leading edge for the first third of its life, which
			# is when a front is a front and not yet a fading ring.
			draw_polyline(pts, Color(1.0, 0.97, 0.92, (0.18 - age) * 2.6), 1.5, true)

# A single FX particle, drawn as what it is rather than as a soft disc.
#
# Extracted from _draw_front when the explosion was rebuilt. The loop and the
# section arithmetic are unchanged; what changed is that every branch now uses
# the two fields the snapshot gained — `life_max`, the seconds it lives, and
# `growth`, the radius it gains over that life — so a spark and a cloud are no
# longer drawn on the same curve. Before that, both faded over the same stretch
# of the fraction and a blast read as slow, which is what "очень маленькие
# взрывы" was describing from the other end.
func _draw_fx(f: PackedFloat32Array, i: PackedInt32Array) -> void:
	var n_fx := int(f[HulkfallBattle.H_N_FX])
	var fx_at := _fx_at(f)
	for p in n_fx:
		var b := fx_at + p * HulkfallBattle.SH_FX
		var kind := i[battle.i_fx + p * HulkfallBattle.SFI_STRIDE]
		if kind == HulkfallBattle.FX_SMOKE or kind == HulkfallBattle.FX_BLOOD:
			continue # handled in the ships pass
		var life := f[b + HulkfallBattle.SF_LIFE]
		var size := f[b + HulkfallBattle.SF_SIZE]
		var life_max := maxf(f[b + HulkfallBattle.SF_LIFE_MAX], 0.001)
		var pos := Vector2(f[b + HulkfallBattle.SF_X], f[b + HulkfallBattle.SF_Y])
		var col := Color(f[b + HulkfallBattle.SF_R], f[b + HulkfallBattle.SF_G], f[b + HulkfallBattle.SF_B], 1.0)
		match kind:
			HulkfallBattle.FX_SPARK:
				# A bright streak along its own velocity, and it keeps its
				# brightness for most of its life: a spark that fades linearly
				# from the tick it is born is a spark nobody sees, because the
				# frame that matters is the one after the blast went off.
				var vel := Vector2(f[b + HulkfallBattle.SF_VX], f[b + HulkfallBattle.SF_VY])
				var head := sqrt(life)
				var tail := pos - vel.normalized() * size * 2.4 * (0.4 + 0.6 * life)
				draw_line(tail, pos, Color(col.r, col.g, col.b, head), maxf(1.0, size * 0.5), true)
				# And a point of light at the head of it. The C renderer draws
				# the same dot; without it a fast spark is a line with no source.
				if size >= 1.4:
					draw_texture_rect(core, Rect2(pos.x - size, pos.y - size, size * 2.0, size * 2.0), false,
							Color(1.0, 0.96, 0.88, head * 0.9))
			HulkfallBattle.FX_EMBER:
				# A glowing dot that lingers and drifts.
				#
				# Drawn at `size * 1.6` and not the `size * 3.0` this had. An
				# ember is the smallest thing an explosion is made of — the C
				# renderer has always drawn it as a blob of exactly `size` — and
				# at three times that, every blast wore a cloud of soft discs the
				# size of a fighter. That is what "убери большие круглые искры"
				# was describing, and it was a divergence between the two
				# renderers rather than a choice.
				#
				# It fades on the square root of its life now, so it stays hot
				# while it is moving and dims as it cools, and the disc itself
				# shrinks with it: an ember is a piece of something burning, and
				# a piece of something burning gets smaller.
				var cool := sqrt(life)
				var r := maxf(1.0, size) * 1.6 * (0.35 + 0.65 * cool)
				draw_texture_rect(soft, Rect2(pos.x - r, pos.y - r, r * 2.0, r * 2.0), false,
						Color(col.r, col.g, col.b, life * 0.85))
				draw_texture_rect(core, Rect2(pos.x - r * 0.6, pos.y - r * 0.6, r * 1.2, r * 1.2), false,
						Color(1.0, 0.88, 0.66, cool))
			HulkfallBattle.FX_FIRE:
				# A tongue of fire standing in a plate that was torn off: the same
				# two discs the C renderer draws, on the same flicker. The phase is
				# a hash of the particle's position and its age, so both renderers
				# shake together and neither of them owns a random number.
				var fph := pos.x * 0.35 + pos.y * 0.7 + (1.0 - life) * 8.0
				var fwob := 0.84 + 0.16 * sin(fph)
				var fr := size * fwob * (0.45 + 0.55 * life)
				draw_texture_rect(soft, Rect2(pos.x - fr, pos.y - fr, fr * 2.0, fr * 2.0), false,
						Color(col.r, col.g, col.b, life))
				var fc := fr * 0.52
				draw_texture_rect(core, Rect2(pos.x - fc, pos.y - fc, fc * 2.0, fc * 2.0), false,
						Color(1.0, 0.84, 0.55, life * 0.95))
			HulkfallBattle.FX_FLASH:
				# What kind of death this is, read off the particle rather than
				# sent for it.
				#
				# The simulation already draws three different deaths and it
				# emits them differently: an explosion has a flare particle and a
				# cloud of sparks around it, a hull cracking apart has neither,
				# and a hull burning to death is mostly smoke and embers with no
				# hot core at all. So the classification costs nothing and needs
				# no new data — but it has to be a function of the particle's own
				# position and index, because the renderer may draw the same
				# frame twice and must draw the same thing twice.
				#
				# `phase` is that function: a fixed scatter per particle, stable
				# frame to frame, from the same hash the debris shader uses.
				var reach := maxf(size, 8.0)
				var phase := _noise(pos.x * 0.25 + pos.y * 0.17)
				var flavour := _noise(pos.x * 0.11 - pos.y * 0.07 + float(p) * 0.37)
				var detonation := false
				var cracking := false
				for q in n_fx:
					var ob := fx_at + q * HulkfallBattle.SH_FX
					var okind := i[battle.i_fx + q * HulkfallBattle.SFI_STRIDE]
					if okind != HulkfallBattle.FX_FLARE:
						continue
					if absf(f[ob + HulkfallBattle.SF_X] - pos.x) > reach * 2.0 or \
							absf(f[ob + HulkfallBattle.SF_Y] - pos.y) > reach * 2.0:
						continue
					detonation = true
					break
				for q in n_fx:
					var ob2 := fx_at + q * HulkfallBattle.SH_FX
					var okind2 := i[battle.i_fx + q * HulkfallBattle.SFI_STRIDE]
					if okind2 != HulkfallBattle.FX_SPARK:
						continue
					if absf(f[ob2 + HulkfallBattle.SF_X] - pos.x) < reach * 2.6:
						cracking = not detonation
						break
				# The core's temperature: a magazine going off is white and blue,
				# a hull cracking open is the colour of hot metal, and a burning
				# wreck is dull. This is the one place in the explosion that is
				# allowed to be non-linear, and it is what the eye reads first.
				var fcol := col
				if detonation:
					fcol = col.lerp(Color(0.86, 0.93, 1.0), 0.55 + 0.25 * phase)
				elif cracking:
					fcol = col.lerp(Color(1.0, 0.72, 0.42), 0.30 + 0.20 * flavour)
				else:
					fcol = col.lerp(Color(0.60, 0.34, 0.20), 0.30 * flavour)
				# A single hot puff, the core of an explosion. `size` has already
				# grown in the simulation — hf_fx_tick adds growth * dt every tick —
				# so the 1.5x this used to apply on top of that was a second growth
				# curve the other renderer did not have, and it is why the same
				# staged blast measured nearly twice as wide here as in C.
				var s := size
				# The space around it, lit by it, before the fireball itself.
				#
				# This is the one thing the reference does that we did not, and it
				# is most of what makes a big kill feel big: there, an explosion is
				# visible on the sky around it and on the hulls near it, not only
				# where it is. Without it a blast is a bright shape laid on a dark
				# field, and the field does not know anything happened.
				#
				# It hangs off FX_FLASH because that is the hot core of every
				# explosion in the game, from a fighter's puff to a capital's
				# fireball, so one term covers all of them. It is drawn on the front
				# layer, which is additive over everything — sky, wreckage and hulls
				# alike — because a blast does not politely light only the things
				# behind it.
				#
				# Twice the fireball's radius and seven per cent strength, and both
				# numbers came from a measurement rather than from taste. Three and
				# a half radii at eighteen per cent was the first attempt and it
				# changed ninety-three per cent of the frame with a mean channel
				# delta of a hundred and thirty-three: that is not light falling on
				# dust, it is a white-out with a fireball in it. Switched off by
				# --no-wash, because a term like this can only be tuned by
				# comparing two frames of the same seed and tick.
				if wash:
					# A little wider and a little stronger than it was: 2.0 radii
					# at 7 per cent was tuned against a white-out, and with the
					# round sparks now smaller the frame can afford the light.
					# This is the term that decides whether an explosion is an
					# event in the sky or a bright shape laid on top of it.
					var spread := s * 2.3
					draw_texture_rect(soft, Rect2(pos.x - spread, pos.y - spread, spread * 2.0, spread * 2.0),
							false, Color(fcol.r, fcol.g, fcol.b, life * 0.085))
				# The flash itself. It is the one particle in the game that is
				# allowed to be violently non-linear: two thirds of its light is
				# spent in the first fifth of its life, which is what makes it a
				# flash rather than a lamp. Everything else here — the sparks,
				# the embers, the smoke — is what is left after it has gone.
				var snap := pow(life, 1.0 + s / 16.0)
				draw_texture_rect(soft, Rect2(pos.x - s, pos.y - s, s * 2.0, s * 2.0), false,
						Color(fcol.r, fcol.g, fcol.b, snap * 0.9))
				# The hot centre, on the tight brush. It used to be a soft disc
				# at 30 per cent of the particle, which is the bright expanding
				# circle the player asked to stop seeing; a core that is a tenth
				# of the radius and twice as steep is a point of light with a
				# halo, which is what a blast is.
				var hot := s * 0.30
				var hot_a := sqrt(life) * 0.95
				if s > 22.0:
					hot_a *= 22.0 / s
				draw_texture_rect(core, Rect2(pos.x - hot, pos.y - hot, hot * 2.0, hot * 2.0), false,
						Color(1.0, 0.97, 0.90, hot_a))
				# And the flecks. A big fireball is not a disc: it is a handful
				# of hot pieces thrown apart, and they are what the eye follows
				# out of it. Deterministic in the particle's own position and
				# index, so the same frame still draws the same flecks.
				if s >= 10.0:
					for k in 11:
						var ph := float(k) * 2.3999632 + pos.x * 0.017 + pos.y * 0.011
						var rad := s * (0.30 + 0.85 * _noise(ph))
						var fl := Vector2(cos(ph), sin(ph)) * rad
						var fs := maxf(1.0, s * 0.05 * (0.5 + 1.1 * _noise(ph * 2.3)))
						draw_texture_rect(core, Rect2(pos.x + fl.x - fs, pos.y + fl.y - fs, fs * 2.0, fs * 2.0),
								false, Color(1.0, 0.94, 0.84, snap * 0.8))
			HulkfallBattle.FX_FLARE:
				# The camera failing to render a bright thing, not a bright thing.
				# Its own kind rather than a branch inside FLASH, because a blast is
				# several lobes and a flare on each of them is a pile of bars: this
				# is one particle per explosion, at the centre, drawn with the soft
				# radial sprite stretched along each axis so the streaks have edges
				# that fade instead of stopping.
				var half := size * 3.0 * (0.55 + 0.45 * life)
				var thick := maxf(1.5, size * 0.16)
				var fa := sqrt(life) * 0.60
				draw_texture_rect(soft, Rect2(pos.x - half, pos.y - thick, half * 2.0, thick * 2.0), false,
						Color(col.r, col.g, col.b, fa))
				var vh := half * 0.42
				var vth := maxf(1.5, size * 0.12)
				draw_texture_rect(soft, Rect2(pos.x - vth, pos.y - vh, vth * 2.0, vh * 2.0), false,
						Color(col.r, col.g, col.b, fa * 0.75))
				# No third disc behind the two streaks. There was one — a round
				# halo at a sixth of the alpha — and over a dark blue sky an
				# additive warm colour at low alpha is grey, so it read as a huge
				# flat grey ring around every explosion. A star flare is the two
				# streaks and nothing else.
			HulkfallBattle.FX_ICHOR:
				# The glowing kind, for the parts that were still alive. Same
				# correction as the ember above, and for the same reason: 3.6
				# times the size was a soft ball, and the C renderer draws it at
				# 1.3.
				var r2 := maxf(1.2, size) * 1.6
				draw_texture_rect(soft, Rect2(pos.x - r2, pos.y - r2, r2 * 2.0, r2 * 2.0), false,
						Color(col.r, col.g, col.b, life * 0.8))
				draw_circle(pos, r2 * 0.35, Color(col.r, col.g, col.b, life))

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
		var handle := i[battle.i_ships + s * HulkfallBattle.SI_STRIDE + HulkfallBattle.SI_SPRITE]
		var tex: Texture2D = battle.textures.get(handle)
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
		# Which hulls get their shield drawn. The dome test that used to sit here
		# — the player, and of the enemies only cruisers and up — existed because
		# a screen where every fighter wore a glowing bubble was a screen where
		# the bubble meant nothing. There are no glowing bubbles any more: what
		# is drawn is the flash where a round landed and the collapse when the
		# emitter lets go, and both are news on every hull that has a field,
		# however small. So all that is left of the filter is "does this hull have
		# a shield, and is there anything to say about it".
		var visible := f[b + HulkfallBattle.SH_SHIELD_MAX] > 0.0 and \
				(f[b + HulkfallBattle.SH_SHIELD_FRAC] > 0.0 or state == 3 or \
				f[b + HulkfallBattle.SH_SHIELD_BREAK] > 0.0)
		# A broken emitter is still drawn while it collapses: that is the one
		# moment in a fight the player must not miss. Once the collapse is over
		# the hull has no field at all and nothing is drawn — an ember rim that
		# never goes away is a light on every ship in the level, which is the
		# thing this pass just spent its whole shape getting rid of.
		if shields and visible and (state != 2 or f[b + HulkfallBattle.SH_SHIELD_BREAK] > 0.0):
			# The field is the hull's own outline, pushed a few pixels clear of
			# it — no longer a circle sized from the hull's length, which for a
			# fighter was mostly the constant and stood well outside the ship it
			# was supposed to be wrapped around. The outline is built from the
			# sprite once per design by battle.gd; the drawing lives in
			# shield_fx.gd, shared with the sheet.
			var membrane: PackedVector2Array = battle.shield_membrane(handle)
			if membrane.is_empty():
				continue
			SHIELD.draw_bubble(self, soft, pos, membrane,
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
	var fx := preload("res://scripts/shot_fx.gd")
	var n := int(f[HulkfallBattle.H_N_FLASH])
	var at := _flash_at(f)
	for k in n:
		var b := at + k * HulkfallBattle.SH_MUZZLE
		# One call per gun: the shape is chosen from the pattern the weapon
		# declared, and everything it needs comes out of the flash record. See
		# shot_fx.gd for why each of the eight patterns has a shape of its own.
		fx.flash(self, soft,
				Vector2(f[b + HulkfallBattle.SM_X], f[b + HulkfallBattle.SM_Y]),
				f[b + HulkfallBattle.SM_AIM], f[b + HulkfallBattle.SM_SIZE],
				Color(f[b + HulkfallBattle.SM_R], f[b + HulkfallBattle.SM_G], f[b + HulkfallBattle.SM_B]),
				f[b + HulkfallBattle.SM_T], int(f[b + HulkfallBattle.SM_PATTERN]),
				int(f[b + HulkfallBattle.SM_PELLETS]), f[b + HulkfallBattle.SM_SPREAD],
				f[b + HulkfallBattle.SM_FIRED] > 0.5)
	# The far end of the same subject: where the rounds that left those muzzles
	# landed, and what it cost. Drawn from the particle pool, which is the only
	# record of an arrival the snapshot carries.
	fx.impact_light(self, soft, f, battle.ints, _fx_at(f), battle.i_fx, int(f[HulkfallBattle.H_N_FX]))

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
	var fx := preload("res://scripts/shot_fx.gd")
	var n_shots := int(f[HulkfallBattle.H_N_SHOTS])
	var shots_at := _shots_at(f)

	for k in n_shots:
		var b := shots_at + k * HulkfallBattle.SH_SHOT
		var ib := battle.i_shots + k * HulkfallBattle.SPI_STRIDE
		var from_player := i[ib + HulkfallBattle.SPI_FROM_PLAYER] != 0
		var style := i[ib + HulkfallBattle.SPI_STYLE]
		var kind := i[ib + HulkfallBattle.SPI_KIND]

		var col := Color(f[b + HulkfallBattle.SP_R], f[b + HulkfallBattle.SP_G], f[b + HulkfallBattle.SP_B], 1.0)
		# Enemy fire is drawn cooler and dimmer than the player's, and in its own
		# colour: hostile() in shot_fx.gd explains why the transform that used to
		# stand here — which squeezed every enemy round towards a warm grey — paid
		# for the friend-or-foe cue with the only thing a round says about itself.
		if not from_player:
			col = fx.hostile(col)

		# In quickly out of the barrel, out slowly over the last of its flight.
		#
		# "Сделай плавное затухание стрельбы врагов": a round used to be drawn at
		# full brightness on the tick it was born and to disappear between two
		# frames when its life ran out, which is the one moment a stream of
		# incoming fire is most obviously not a stream of anything. The fraction
		# of its flight it has left comes from the simulation, so a slow shell and
		# a fast needle each fade over their own last fifth of the way rather than
		# over a fixed number of seconds. The birth fade is short and starts at a
		# third: a round that is invisible for the first tenth of its flight is a
		# gun that appears not to have fired.
		var flight := f[b + HulkfallBattle.SP_LIFE]
		col.a = minf(clampf(flight / 0.22, 0.0, 1.0),
				minf(1.0, 0.35 + 0.65 * clampf((1.0 - flight) / 0.06, 0.0, 1.0)))
		if col.a <= 0.01:
			continue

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

		fx.shot(self, soft, style, kind, pos, prev, u, sp, radius, spin, col)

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

# ── the guns: arcs, bearings, dispersion ─────────────────────────────────────
#
# StarSector's weapon-arc overlay, plus the one thing it does not draw: the cone
# each gun's own pattern spreads into. A mount's arc is what it *can* do; the
# dispersion is what it will actually do with it, and on a hull whose guns are
# laid by hand the second number is the one the player is really aiming with.
#
# Everything comes from the bridge in the hull's own frame: `bearing` is where the
# mount's field is centred, `arc` is its half-width, `aim` is where the barrels
# are right now and `spread` is the half-angle of the volley. The colour is the
# state: green on target, amber still coming round, red masked by one of the
# ship's own mounts laid across it.
func _draw_guns() -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints
	var psi := HulkfallBattle.SH_HEADER + HulkfallBattle.SH_CAMERA + HulkfallBattle.SH_STATS
	# The player is the first ship in the list: the snapshot is built with the
	# player's own hull in front of everything else.
	var px := f[psi + HulkfallBattle.SH_X]
	var py := f[psi + HulkfallBattle.SH_Y]
	var rot := deg_to_rad(f[psi + HulkfallBattle.SH_ROT])
	var length := f[psi + HulkfallBattle.SH_LENGTH]
	# The buffer has to exist before the bridge can fill it: the extension writes
	# into the array's own storage, and an array of length zero is a null pointer
	# that comes back as "no guns" rather than as an error.
	# Eight, because eight is the most mounts a hull can declare and the buffer
	# has to hold all of them: the C side fills records until the cap is reached,
	# so a short buffer drops the last mount without saying anything.
	if gun_buf.size() < HulkfallBattle.GN_STRIDE * 8:
		gun_buf.resize(HulkfallBattle.GN_STRIDE * 8)
	var n := battle.sim.player_guns(gun_buf)
	if n <= 0:
		return
	# The nose, as a bearing: every angle the bridge sends is measured off it.
	var nose := rot - PI * 0.5
	var at := Vector2(px, py)
	var reach := length * 1.6
	for g in n:
		var b := g * HulkfallBattle.GN_STRIDE
		var side := gun_buf[b + 1]
		var masked := gun_buf[b + 2] != 0
		var bearing := float(gun_buf[b + 3]) * 0.001
		var arc := float(gun_buf[b + 4]) * 0.001
		var aim := float(gun_buf[b + 5]) * 0.001
		var spread := float(gun_buf[b + 6]) * 0.001
		var err := absf(angle_difference(nose + aim, nose + bearing))
		var col := Color(0.45, 1.0, 0.55) # on target
		if masked:
			col = Color(1.0, 0.35, 0.30)
		elif err > 0.08:
			col = Color(1.0, 0.78, 0.30)
		# What the mount covers: a wedge from the hull's centre out to its reach.
		_fan(at, nose + bearing - arc, nose + bearing + arc, reach,
				Color(col.r, col.g, col.b, 0.05))
		# What the volley will do inside it: the dispersion cone about the barrel.
		_fan(at, nose + aim - spread, nose + aim + spread, reach * 0.55,
				Color(col.r, col.g, col.b, 0.14))
		# And the barrel itself.
		var far := at + Vector2(cos(nose + aim), sin(nose + aim)) * reach
		draw_line(at, far, Color(col.r, col.g, col.b, 0.72), 1.2)
		# The nest's own mark, so which side a masked gun is on is readable.
		if side != 0:
			draw_circle(at + Vector2(cos(nose + bearing), sin(nose + bearing)) * (length * 0.5), 3.0, col)

# One wedge, as a fan of triangles. `from` and `to` are bearings, `radius` is how
# far the wedge reaches.
func _fan(at: Vector2, from: float, to: float, radius: float, col: Color) -> void:
	var steps := 10
	var pts := PackedVector2Array()
	pts.append(at)
	for s in steps + 1:
		var a := lerpf(from, to, float(s) / float(steps))
		pts.append(at + Vector2(cos(a), sin(a)) * radius)
	var cols := PackedColorArray()
	for p in pts.size():
		cols.append(col)
	draw_polygon(pts, cols)


# ── the player's mounts, drawn where they were cut from her drawing ──────────
#
# This lives in the ship layer and not in the drive pass below it, and that is not
# a detail of layout: the drive pass is the layer *under* the hulls, so a patch
# drawn there is a patch nobody can see. The hull underneath it has had that same
# rectangle cut out of it and filled with deck, which means the patch is hidden
# twice over — the first version of this drew them there, and the turret was
# simply absent from every frame while the plumes beside it drew perfectly. That
# is what a patch that is never drawn looks like from a screenshot: not a turret
# in the wrong place, but no turret at all.
func _draw_mounts() -> void:
	if not plumes or battle.sim == null:
		return
	# The player is the first ship in the snapshot — she is written before every
	# enemy — and her record is where a patch's pixels get their scale. She has to
	# be *checked* for rather than assumed, though: once she is destroyed she is
	# not in the list at all, ship zero is an enemy, and the mounts would be drawn
	# on top of it. That frame exists — a pirate flying Filia's turret — and the
	# flag is what makes it impossible.
	if int(battle.floats[HulkfallBattle.H_N_SHIPS]) < 1:
		return
	if (battle.ints[battle.i_ships + HulkfallBattle.SI_FLAGS] & HulkfallBattle.SHIPF_PLAYER) == 0:
		return
	var psi := HulkfallBattle.SH_HEADER + HulkfallBattle.SH_CAMERA + HulkfallBattle.SH_STATS
	var pos := Vector2(battle.floats[psi + HulkfallBattle.SH_X], battle.floats[psi + HulkfallBattle.SH_Y])
	var rot := deg_to_rad(battle.floats[psi + HulkfallBattle.SH_ROT])
	var length := battle.floats[psi + HulkfallBattle.SH_LENGTH]
	# Sprite pixels to world units, which is the scale the hull is drawn at: a
	# patch cut out of the same drawing is drawn at the same scale, and the numbers
	# inside it — the pivot, the reach — are in its pixels.
	var wpp := battle.floats[psi + HulkfallBattle.SH_WORLD_PER_PX]
	if fix_buf.size() < HulkfallBattle.FIX_STRIDE * 24:
		fix_buf.resize(HulkfallBattle.FIX_STRIDE * 24)
	var n := battle.sim.player_fixtures(fix_buf)
	for g in n:
		var rec := g * HulkfallBattle.FIX_STRIDE
		if fix_buf[rec + 0] != 2:
			continue
		# No handle is a mount that was not cut out of the drawing, or one that has
		# been shot off: the module under it died and the handle went with it, which
		# is how a wrecked mount leaves the ship instead of staying drawn on it.
		var handle := fix_buf[rec + 7]
		if handle <= 0:
			continue
		battle.touch_sprite(handle, wpp)
		var patch: Texture2D = battle.textures.get(handle)
		if patch == null:
			continue
		# How far the barrels have come round from the way they were drawn. Not the
		# laid bearing itself: a mount's art is painted laid on its own bearing, so
		# a stern nest's patch is drawn facing aft-outward and turning it by the
		# bearing alone would swing it through the middle of the ship.
		# Индексы здесь идут подряд и читаются по числам, поэтому сдвиг одного поля
		# в мосте обязан сопровождаться сдвигом всех, что за ним. Именно на этом
		# башня «перестала крутиться»: угол читался с индекса, где теперь лежит
		# полоса стволов (84), то есть постоянные 0.084 радиана вместо наведения.
		var art := float(fix_buf[rec + 11]) * 0.001
		var pivot := Vector2(float(fix_buf[rec + 8]), float(fix_buf[rec + 9]))
		# The barrels have run back out of their mount, and the *barrels* move with
		# them — not the mount. A gun recoils inside its turret: the body, the
		# barbette and the pocket stay where they are, and only the tube slides.
		# Drawing the whole patch back made the turret itself jump, which is what
		# "the recoil is on all the turrets" was.
		#
		# `barrel_px` is signed: +N means the patch's top N rows are barrels, −N the
		# bottom N, 0 a mount whose barrels cannot be told from its body. The loader
		# measures it off the drawing (barrel_rows in hull_art.c).
		var run := float(fix_buf[rec + 2]) * 0.001
		var barrels := int(fix_buf[rec + 10])
		var at := pos + Vector2(float(fix_buf[rec + 4]) * 0.001, float(fix_buf[rec + 5]) * 0.001).rotated(rot)
		# The scale goes in the *rect* and not in the transform, and that is not
		# a style choice: a patch is drawn at a twelfth of its pixels (a hull of a
		# hundred units is eight hundred pixels long), and Godot draws nothing at
		# all for a `draw_texture` whose transform carries that scale — measured,
		# the same texture at 0.12 through the transform is invisible while 0.35
		# and 1.0 are fine, and the same 0.12 through a scaled rect is there. The
		# turret was missing from the game for two days over it.
		var px := patch.get_size()
		var full := Rect2(-pivot * wpp, px * wpp)
		var kick := Vector2(0.0, 1.0).rotated(art).rotated(rot) * run
		var barrel_n: int = clampi(abs(barrels), 0, int(px.y) - 1)
		if barrels > 0 and run > 0.0:
			# The body, then the barrels over it, shifted back along their own axis.
			draw_set_transform(at, rot + art, Vector2.ONE)
			draw_texture_rect_region(patch, Rect2(full.position + Vector2(0.0, float(barrel_n)) * wpp,
					Vector2(px.x, px.y - float(barrel_n)) * wpp),
					Rect2(Vector2(0.0, float(barrel_n)), Vector2(px.x, px.y - float(barrel_n))))
			draw_set_transform(at + kick, rot + art, Vector2.ONE)
			draw_texture_rect_region(patch, Rect2(full.position, Vector2(px.x, float(barrel_n)) * wpp),
					Rect2(Vector2.ZERO, Vector2(px.x, float(barrel_n))))
		elif barrels < 0 and run > 0.0:
			draw_set_transform(at, rot + art, Vector2.ONE)
			draw_texture_rect_region(patch, Rect2(full.position, Vector2(px.x, px.y - float(barrel_n)) * wpp),
					Rect2(Vector2.ZERO, Vector2(px.x, px.y - float(barrel_n))))
			draw_set_transform(at + kick, rot + art, Vector2.ONE)
			draw_texture_rect_region(patch, Rect2(full.position + Vector2(0.0, px.y - float(barrel_n)) * wpp,
					Vector2(px.x, float(barrel_n)) * wpp),
					Rect2(Vector2(0.0, px.y - float(barrel_n)), Vector2(px.x, float(barrel_n))))
		else:
			draw_set_transform(at, rot + art, Vector2.ONE)
			draw_texture_rect(patch, full, false)
		draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

# ── the player's own drive, at the places the drawing puts it ────────────────
#
# The plume used to hang off the stern of the sprite and the manoeuvring puffs
# off its outline, because the renderer had no idea where the engines were: the
# snapshot carried no mount positions at all. On Filia that is visibly wrong —
# her two nozzles sit either side of a stern grate, so the flame came out of the
# middle of the transom, and her thrusters are *inside* the hull, so the puffs
# appeared in empty space behind her. The player reported all three.
#
# Everything here comes from the hull's own JSON: engines, manoeuvring thrusters
# and gun mounts, in world units in the hull's frame. Only the first two are
# drawn here — a mount's *art* belongs over the hull and is drawn by
# `_draw_mounts`, in the layer above it, for the reason given there.
func _draw_player_drive(pos: Vector2, rot: float, drive: float, steer: float, length: float) -> void:
	var n := battle.sim.player_fixtures(fix_buf)
	for g in n:
		var rec := g * HulkfallBattle.FIX_STRIDE
		var kind := fix_buf[rec + 0]
		# Guns are not drawn here: what is left of a gun in this pass is nothing at
		# all, because its flash comes from the simulation's own flash section and
		# its art from the layer above. See _draw_mounts.
		if kind != 0 and kind != 1:
			continue
		# In the hull's own frame as well as in the world: which thruster is
		# firing depends on whether it is forward of the pivot or aft of it, and
		# that only reads off the mount's own coordinates.
		var local := Vector2(float(fix_buf[rec + 4]) * 0.001, float(fix_buf[rec + 5]) * 0.001)
		var at := pos + local.rotated(rot)
		var r := float(fix_buf[rec + 6]) * 0.001
		if kind == 0:
			# An engine: three layers, narrow across and long aft, sized from the
			# nozzle the drawing shows rather than from the hull's width.
			# The main drive only, and only when it is pushing forward: a hull
			# backing down on its retros throws puffs at the bow and no flame at
			# the stern, which is the difference between astern and reverse.
			var thrust := maxf(drive, 0.0)
			if thrust > 0.01:
				# The flame's *length* is the engine's output, and it is measured in
				# hull lengths because that is how the reference measures it: a
				# plume a tenth of the ship at a whisper and four tenths at full
				# power. It used to be a fixed size with the alpha carrying the
				# thrust, which is a flame that brightens without getting longer —
				# and the whole of "the engine pushes the ship" is that the flame
				# grows when the engine works.
				#
				# It leaves the nozzle rather than straddling it: with `ex` pointing
				# aft, local -Y is aft, so the rects run from the nozzle backwards
				# and nothing is drawn inside the hull.
				var plume := length * (0.12 + 0.30 * thrust)
				var wide := maxf(r * 1.05, length * 0.03)
				var ex := rot + PI # aft, in world
				draw_set_transform(at, ex, Vector2(1.0, 1.0))
				draw_texture_rect(soft, Rect2(-wide * 1.7, -plume * 1.05, wide * 3.4, plume * 1.05), false,
						Color(1.0, 0.42, 0.13, 0.10 + 0.12 * thrust))
				draw_texture_rect(soft, Rect2(-wide * 0.80, -plume * 0.80, wide * 1.6, plume * 0.80), false,
						Color(1.0, 0.58, 0.20, 0.28 + 0.34 * thrust))
				draw_texture_rect(soft, Rect2(-wide * 0.38, -plume * 0.55, wide * 0.76, plume * 0.55), false,
						Color(1.0, 0.95, 0.82, 0.40 + 0.40 * thrust))
		elif kind == 1:
			# A manoeuvring thruster, drawing out of the hull's own flank: the
			# exhaust leaves along the radius the mount sits on, so a thruster on
			# the port bow pushes the bow to starboard, which is what the
			# simulation does with it.
			# Which thruster fires, and how hard, comes from the helm's own
			# transverse effort: a hull coming round to starboard fires the
			# nozzles forward of the pivot to port and those aft of it to
			# starboard, and they light up as the thrusters wind up. Backing down
			# is the same nozzles pushing the other way, so the drive's negative
			# half lights the ones forward of the pivot.
			var outward := atan2(at.y - pos.y, at.x - pos.x)
			var bow_side := local.y < 0.0
			var effort := steer if bow_side else -steer
			if drive < 0.0:
				effort = (drive * -1.0) if bow_side else 0.0
			var lean := clampf(absf(effort), 0.0, 1.0)
			if lean <= 0.02:
				continue
			var psize := maxf(r * 0.9, length * 0.012) * (0.7 + 0.7 * lean)
			draw_set_transform(at, outward, Vector2(0.7, 0.45 + 0.75 * lean))
			draw_texture_rect(soft, Rect2(-psize, -psize, psize * 2.0, psize * 2.0), false,
					Color(1.0, 0.72, 0.42, 0.16 + 0.30 * lean))
	draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)
