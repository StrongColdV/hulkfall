extends Node2D

# One living hull on screen, lit.
#
# A node per hull rather than a draw command inside a shared layer, because a
# material belongs to the canvas item and not to a draw call: a shared layer can
# carry only one shader, and that shader would have no way to tell which hull it
# was currently shading. Its own node gives each hull its own material, and with
# it a light list already turned into the hull's own frame.
#
# The hull itself is still the sprite C bakes. Nothing about the simulation
# changes here; this only decides what the sprite is lit by.

# Fixed in world space, so the whole battlefield is lit from one direction and a
# hull that turns visibly turns through the light.
const SUN_DIR := Vector2(-0.55, -0.83)

var mat: ShaderMaterial
var tex: Texture2D
var span := Vector2.ZERO
var _tex_normal: Texture2D
var _use_normal := true
# Which faction's grade this hull wears, or -1 for a hull with no faction.
var _grade := -1

# The grade itself, by faction index.
#
# Every ship in the game is painted by the same generator from the same palette
# under the same light, so a Hegemony frigate and a pirate frigate read as the
# same object in two colours — and the player's job is to tell at a glance which
# of the six things on screen is about to shoot them. Warmth and dirt for the
# scavengers, cold and clean for the navy, sick green for the living hulls.
#
# Deliberately small: within a tenth of one, multiplying the artwork rather than
# replacing it, and a hull with no faction gets exactly the tint it always got.
const GRADES := [
	Vector3(1.06, 0.97, 0.90),   # 0 PIRATE: warm, rusty, scavenged
	Vector3(0.95, 0.99, 1.06),   # 1 HEGEMONY: cold and clean
	Vector3(1.00, 1.03, 1.06),   # 2 TRI-TACHYON: sleek, high-blue
	Vector3(1.02, 0.99, 0.93),   # 3 LUDD: drab, bulbous, rebuilt
	Vector3(1.03, 0.95, 1.07),   # 4 REMNANT: violet, grown over
	Vector3(0.97, 1.06, 0.96),   # 5 SWARM: sick green, living
]

func set_faction(f: int) -> void:
	_grade = f

func _init() -> void:
	mat = ShaderMaterial.new()
	mat.shader = load("res://shaders/hull.gdshader")
	mat.set_shader_parameter("u_emissive", HFQuality.emissive)
	material = mat
	# The sprite arrives with mipmaps and is drawn at about two fifths of its
	# baked size. Sampling it linearly without them is what made the hulls
	# speckle: at that ratio the sampler takes every second or third texel, so
	# the plating crawls as the ship moves and most of the detail in the artwork
	# never reaches the screen. The texture has to carry mipmaps for this to mean
	# anything — see the upload in battle.gd — and the sampler has to be told to
	# use them, which is this line.
	texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR_WITH_MIPMAPS

# Development only, reached through --flat-hull. Switches every lighting term off
# and puts the hull back to exactly what the sprite says, so the same frame can
# be rendered lit and flat and the difference measured. There is no honest way to
# claim a lighting model works from one picture of it. An argument rather than an
# environment variable because the render queue starts Godot itself, so it
# inherits the queue's environment and not the caller's.
func set_flat(on: bool) -> void:
	mat.set_shader_parameter("u_flat", on)

# The relief the hull was baked with, or null. Set once per handle and never
# again, like the artwork's identity: a hull that is shot to pieces has the same
# construction, and what changes is how much of it is left, which the sprite's
# own alpha already carries.
func set_normal(t: Texture2D) -> void:
	_tex_normal = t
	mat.set_shader_parameter("u_normal_tex", t)
	mat.set_shader_parameter("u_has_normal", t != null and _use_normal)

# Development only, reached through --no-normal.
func use_normal(on: bool) -> void:
	_use_normal = on
	mat.set_shader_parameter("u_has_normal", _tex_normal != null and on)

func place(t: Texture2D, world_per_px: float, at: Vector2, rot_deg: float) -> void:
	position = at
	rotation = deg_to_rad(rot_deg)
	# The sun is fixed in the world, so in the hull's own frame it appears to
	# turn the other way.
	mat.set_shader_parameter("u_sun_dir", SUN_DIR.rotated(-rotation))
	# Rebuilding the command list is only needed when the picture itself changes.
	# A hull that merely moved keeps the list it has: Godot re-renders a canvas
	# item every frame from the list it recorded, so the transform and the
	# uniforms below are read fresh without a redraw.
	var grown := Vector2(t.get_width(), t.get_height()) * world_per_px
	if t != tex or not grown.is_equal_approx(span):
		tex = t
		span = grown
		queue_redraw()

func shade(tint: Color) -> void:
	var g: Vector3 = GRADES[_grade] if _grade >= 0 and _grade < GRADES.size() else Vector3.ONE
	mat.set_shader_parameter("u_modulate", Color(tint.r * g.x, tint.g * g.y, tint.b * g.z, tint.a))

# How hard the hull was just hit, from the snapshot's own counter. A uniform of
# its own rather than something folded into the tint, because a hit adds light
# rather than replacing colour, and it has to read on a hull that is already
# bright.
func set_flash(v: float) -> void:
	mat.set_shader_parameter("u_flash", clampf(v, 0.0, 1.0))

# How far into its last second a hull is, from the snapshot's own fuse: 1 the
# tick its structure fails, falling to 0 as it comes apart, 0 for a hull that is
# not breaking. A uniform of its own rather than something folded into the tint,
# because the hull is already burning at that point and a tint is what burning
# already looks like — the shader turns this into added light instead.
func set_fuse(v: float) -> void:
	mat.set_shader_parameter("u_fuse", clampf(v, 0.0, 1.0))

# The hull's module grid, one texel per cell, and where that grid sits in the
# artwork: `geom` is {gw, gh, margin_px, cell_px}, all four from C.
#
# With this the shader knows what each pixel is made of, so a wound can be drawn
# on the module that took it instead of on the whole silhouette. Without it — a
# debris shard, or a hull whose mask has not arrived — `u_has_mask` is false and
# the shader falls back to the alpha-edge approximation.
func set_mask(t: Texture2D, geom: Vector4, pristine: Texture2D = null) -> void:
	if t != null and geom.x > 0.0 and geom.y > 0.0:
		mat.set_shader_parameter("u_mask_tex", t)
		mat.set_shader_parameter("u_grid", Vector2(geom.x, geom.y))
		# The top-left corner of cell (0, 0), in sprite pixels, and the size of
		# one cell. The shader subtracts the corner and divides by the size to
		# turn a pixel into a cell index.
		mat.set_shader_parameter("u_mask_origin", Vector2(geom.z, geom.z))
		# A negative w is C saying the hull has taken damage somewhere: only then
		# is the undamaged copy worth sampling per pixel. See set_mask's caller.
		var hurt := geom.w < 0.0
		var cell := absf(geom.w)
		mat.set_shader_parameter("u_mask_scale", Vector2(cell, cell))
		mat.set_shader_parameter("u_has_mask", true)
		mat.set_shader_parameter("u_hurt", hurt)
		# The hull as it was built, before anything was shot off it. Present only
		# when there is a mask to say which cells are gone, which is exactly when
		# it is worth sampling.
		mat.set_shader_parameter("u_before_tex", pristine)
		mat.set_shader_parameter("u_has_before", pristine != null)
	else:
		mat.set_shader_parameter("u_has_mask", false)
		mat.set_shader_parameter("u_has_before", false)

# How much of the hull is still there, 0..1, from the snapshot's count of living
# modules over the design's own total. Drives the colour bleed: a ship that is
# losing reads as greyed before it reads as broken.
#
# The total is the design's, which the node does not know, so the fraction is
# computed by the caller and handed in — see hull_field.gd.
# Whether the brightest paint on this hull is treated as a lit panel. A profile
# switch and a development view, not a per-hull property: see u_emissive in
# hull.gdshader for why the mask is derived from the albedo at all.
func set_emissive(on: bool) -> void:
	mat.set_shader_parameter("u_emissive", on)

func set_hull_frac(v: float) -> void:
	mat.set_shader_parameter("u_hull", clampf(v, 0.0, 1.0))

# How badly the hull is burning. Drives the charred rim: soot inside every hole
# and a line of embers along it, scaled by how far gone the ship is. See the
# note on u_burn in hull.gdshader for why the edge is inferred rather than sent.
func set_burn(v: float) -> void:
	mat.set_shader_parameter("u_burn", clampf(v, 0.0, 1.0))

# The light a blast throws on the whole hull at once.
#
# A point light in the list above has a direction and grazes the plates it faces
# and misses the ones turned away; a shock front arriving is not like that. It
# floods everything, including the shadowed side, because what is lighting the
# ship is the sky itself and the sky has just got brighter. That is the half of
# "an explosion is an event in the sky" the point lights cannot carry, and it is
# why big kills read as big.
#
# World space, like the lights, and turned into a local length here. The vec3 is
# position plus a strength in z; zero strength leaves the term out entirely.
func wash_by(blast: Vector3) -> void:
	if blast.z <= 0.0:
		mat.set_shader_parameter("u_wash", Vector4.ZERO)
		return
	var local := Vector2(blast.x, blast.y) - global_position
	mat.set_shader_parameter("u_wash", Vector4(local.x, local.y, blast.z, 1.0))

# Lights arrive in world space and are turned into this hull's frame here. The
# shader compares them against VERTEX, which is local to the sprite, so this is
# the frame they have to be in.
func light_with(pos: PackedVector2Array, col: PackedVector3Array, radius: PackedFloat32Array, n: int) -> void:
	var local := PackedVector2Array()
	local.resize(pos.size())
	if is_inside_tree():
		for k in pos.size():
			local[k] = to_local(pos[k])
	else:
		for k in pos.size():
			local[k] = (pos[k] - position).rotated(-rotation)
	mat.set_shader_parameter("u_light_pos", local)
	mat.set_shader_parameter("u_light_col", col)
	mat.set_shader_parameter("u_light_radius", radius)
	mat.set_shader_parameter("u_light_n", n)

func _draw() -> void:
	if tex == null:
		return
	draw_texture_rect(tex, Rect2(-span * 0.5, span), false, Color.WHITE)
