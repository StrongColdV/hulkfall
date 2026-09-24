extends Node2D

# One piece of wreckage, with the break at its edge drawn as a break.
#
# The whole of this file is here because a shader cannot be applied to a draw
# call: `draw_texture_rect` on the shared debris layer would have to wear the
# layer's material, and that material would then be the same for every shard on
# the field. A piece's own burn — which decides how hot its broken edge still is
# — is per piece, so the piece needs its own canvas item.
#
# Draw-only. The simulation owns where a shard is, how fast it is turning and how
# much life it has left; this reads those from the snapshot once a frame and
# draws them. Nothing here writes anything back.

const SHADER := preload("res://shaders/debris.gdshader")

var battle: HulkfallBattle
var mat := ShaderMaterial.new()
var _tex: Texture2D
var _span := Vector2.ZERO
var _tint := Color.WHITE
var _burn := 0.0

func _init() -> void:
	mat.shader = SHADER
	material = mat

# `fade` is how much life the piece has left, 1 for a shard that has just come
# off. The tint it produces is the same one the single-call pass applied, so
# wreckage that has been drifting does not change colour merely because it moved
# onto a node.
func place(t: Texture2D, at: Vector2, rot_deg: float, world_per_px: float, fade: float, burn: float) -> void:
	position = at
	rotation = deg_to_rad(rot_deg)
	scale = Vector2(world_per_px, world_per_px)
	var want := Color(1.0, 0.72 + 0.28 * fade, 0.62 + 0.38 * fade, minf(1.0, fade * 2.2))
	if t != _tex:
		_tex = t
		_span = Vector2(t.get_width(), t.get_height())
		queue_redraw()
	if not want.is_equal_approx(_tint):
		_tint = want
		mat.set_shader_parameter("u_modulate", _tint)
	if not is_equal_approx(burn, _burn):
		_burn = burn
		mat.set_shader_parameter("u_burn", clampf(burn, 0.0, 1.0))

func _draw() -> void:
	if _tex == null:
		return
	# White: the tint is the material's `u_modulate`, and it is applied there
	# because the glow the shader adds has to survive it. A tint passed to this
	# call would multiply the embers away along with everything else.
	draw_texture_rect(_tex, Rect2(-_span * 0.5, _span), false, Color.WHITE)
