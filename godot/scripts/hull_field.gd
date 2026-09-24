extends Node2D

# The living hulls, one lit node each.
#
# This node sits between the wreckage and everything drawn over it, and owns one
# child per ship on screen. It is a container rather than a drawing routine
# because the lighting needs a material per hull, and materials live on nodes.

const HULL := preload("res://scripts/hull_node.gd")

var battle: HulkfallBattle
var _pool: Array = []
# Development only; see set_flat() in hull_node.gd. Held here as well so a hull
# created after the flag was parsed is still born flat.
var _flat := false

func set_flat(on: bool) -> void:
	_flat = on
	for node in _pool:
		node.set_flat(on)
		node.set_emissive(HFQuality.emissive and not on)

# Development only, reached through --no-normal. Puts every hull back on the
# luminance-derived normal, so the same seed and tick can be rendered with the
# baked relief and without it. A lighting model cannot be judged from one frame
# of itself, and this one's whole claim is comparative: that the relief comes
# from the ship's construction instead of from its paint.
var _normal := true

func set_normal_enabled(on: bool) -> void:
	_normal = on
	for node in _pool:
		node.use_normal(on)

func _ready() -> void:
	# battle is normally assigned by the scene that creates this node; the group
	# lookup is the fallback.
	if battle == null:
		battle = get_tree().get_first_node_in_group("battle")

# Called once a frame, after the snapshot has been read and its sprites fetched,
# and before the layers redraw.
#
# Hulls are pooled. The snapshot's ship list is in no particular order and a ship
# dying shuffles it, so building a node per ship per frame would allocate and
# free a texture-bearing node on every kill — and the point of the pool is that
# the fight's cost does not depend on how fast it is going.
func sync(lpos: PackedVector2Array, lcol: PackedVector3Array, lrad: PackedFloat32Array, n_lights: int,
		blast: Vector3 = Vector3.ZERO) -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints
	var n_ships := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := HulkfallBattle.SH_HEADER + HulkfallBattle.SH_CAMERA + HulkfallBattle.SH_STATS

	var used := 0
	for s in n_ships:
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		var base := battle.i_ships + s * HulkfallBattle.SI_STRIDE
		var tex: Texture2D = battle.textures.get(i[base + HulkfallBattle.SI_SPRITE])
		if tex == null:
			# The sprite has not been baked yet. Skipping without taking a node
			# keeps the pool packed, so the next ship still gets one.
			continue

		# A ship arriving fades up from nothing; the simulation scales the hull
		# from the same counter, so the fade matches the growth.
		var spawn := f[b + HulkfallBattle.SH_SPAWN]
		var tint := Color(1.0, 1.0, 1.0, 0.25 + 0.75 * (1.0 - spawn))
		var burn := f[b + HulkfallBattle.SH_BURN]
		if burn > 0.0:
			# A burning hull is not just darker; it is warmer, and its edges go
			# sooty first.
			tint = Color(1.0, 1.0 - 0.25 * burn, 1.0 - 0.45 * burn, tint.a)

		var node: Node2D = _at(used)
		used += 1
		# The relief, if this hull was baked with one. Set before `place` so the
		# first frame the hull is drawn is already lit by it rather than by the
		# luminance fallback for one frame and then switching.
		var nrm: Texture2D = battle.normals.get(i[base + HulkfallBattle.SI_SPRITE]) if _normal else null
		node.set_normal(nrm)
		# A hull that has been switched to the flat view draws the sprite and
		# nothing else, which by definition includes the lit panels.
		node.set_emissive(HFQuality.emissive and not _flat)
		# The module grid, where the simulation has one for this hull. Without it
		# the shader falls back to finding the edge in the sprite's own alpha,
		# which cannot tell a fresh wound from the ship's outline.
		var handle := i[base + HulkfallBattle.SI_SPRITE]
		var mtex: Texture2D = battle.masks.get(handle)
		var design_idx := i[base + HulkfallBattle.SI_DESIGN]
		var before: Texture2D = battle.pristine_sprite(design_idx) if mtex != null else null
		node.set_mask(mtex, battle.mask_geom.get(handle, Vector4.ZERO), before)
		node.place(tex, f[b + HulkfallBattle.SH_WORLD_PER_PX],
				Vector2(f[b + HulkfallBattle.SH_X], f[b + HulkfallBattle.SH_Y]),
				f[b + HulkfallBattle.SH_ROT])
		node.set_faction(i[base + HulkfallBattle.SI_FACTION])
		node.shade(tint)
		node.set_flash(f[b + HulkfallBattle.SH_FLASH])
		node.set_burn(f[b + HulkfallBattle.SH_BURN])
		battle.note_hull_alive(handle, int(i[base + HulkfallBattle.SI_MODS]))
		# Living modules over the design's total. The design's total is not in the
		# snapshot — the mask is where it would come from, and a hull at full
		# health carries no mask — so the count of living modules is used against
		# the highest count this hull has ever had, which the sprite's own version
		# history already tracks. Falling back to 1 is right for a hull nothing has
		# ever shot at.
		var alive := float(i[base + HulkfallBattle.SI_MODS])
		var peak := battle.hull_peak(handle)
		node.set_hull_frac(1.0 if peak <= 0.0 else clampf(alive / peak, 0.0, 1.0))
		node.set_fuse(f[b + HulkfallBattle.SH_FUSE])
		node.light_with(lpos, lcol, lrad, n_lights)
		node.wash_by(blast)
		node.visible = true

	for k in range(used, _pool.size()):
		_pool[k].visible = false

func _at(k: int) -> Node2D:
	while _pool.size() <= k:
		var node: Node2D = HULL.new()
		node.name = "Hull%d" % _pool.size()
		add_child(node)
		if _flat:
			node.set_flat(true)
		_pool.append(node)
	return _pool[k]
