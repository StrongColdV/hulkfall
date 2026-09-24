extends Node2D

# The wreckage field, one node per shard.
#
# Wreckage used to be drawn from the shared debris layer with a single call per
# piece, which is the cheapest possible thing and cannot carry a shader: a
# material belongs to a canvas item, and one canvas item cannot wear two. The
# break at the edge of a shard, though, is a per-pixel property of that shard's
# own alpha — there is nowhere to put it except a material, and no way to have a
# material per call.
#
# So each piece gets a node. Thirty-two bytes of node and one draw call per
# shard is a real cost and it is paid deliberately: a shard has to look like
# something that came off a ship rather than a piece of a photograph, and that
# costs one material and one node.
#
# Pooled, like the hulls and for the same reason: a capital coming apart releases
# dozens of pieces in a second, and a node built and freed per piece would put an
# allocation on the frame at the exact moment the frame is already busy. The pool
# never shrinks, and a fight that once had two hundred pieces on the field keeps
# two hundred nodes for the rest of the run.
#
# Off in the `low` quality profile: it is the same picture minus the glow on the
# breaks, and the profile exists for machines where the picture is the expensive
# part.

const SHARD := preload("res://scripts/debris_node.gd")

var battle: HulkfallBattle
var _pool: Array = []

func _ready() -> void:
	if battle == null:
		battle = get_tree().get_first_node_in_group("battle")
	visible = HFQuality.charred_edges

# Called once a frame, after the snapshot has been read and its sprites fetched.
func sync() -> void:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints
	var n := int(f[HulkfallBattle.H_N_DEBRIS])
	# Typed explicitly: `battle` is held as the layout class, so the call's
	# return type is not known here and `:=` cannot infer it.
	var at: int = battle.debris_at(f)

	var used := 0
	for d in n:
		var b := at + d * HulkfallBattle.SH_DEBRIS
		var tex: Texture2D = battle.textures.get(i[battle.i_debris + d * HulkfallBattle.SDI_STRIDE])
		if tex == null:
			continue
		var life_max := f[b + HulkfallBattle.SD_LIFE_MAX]
		var fade := 1.0 if life_max <= 0.0 else clampf(f[b + HulkfallBattle.SD_LIFE] / life_max, 0.0, 1.0)
		var node: Node2D = _at(used)
		used += 1
		node.place(tex,
				Vector2(f[b + HulkfallBattle.SD_X], f[b + HulkfallBattle.SD_Y]),
				f[b + HulkfallBattle.SD_ROT],
				f[b + HulkfallBattle.SD_SCALE],
				fade,
				f[b + HulkfallBattle.SD_BURN])
		node.visible = true

	for k in range(used, _pool.size()):
		_pool[k].visible = false

func _at(k: int) -> Node2D:
	while _pool.size() <= k:
		var node: Node2D = SHARD.new()
		node.name = "Shard%d" % _pool.size()
		node.battle = battle
		add_child(node)
		_pool.append(node)
	return _pool[k]
