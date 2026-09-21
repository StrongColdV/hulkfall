extends Node
# spike.gd — drives the GPU damage spike.
#
#   ./run.sh spike/spike.tscn -- --out res://shots/spike.png
#
# What it does, in order:
#   * reads spike.json (module table + the final damage state the C renderer
#     was given — the shader gets no RNG, no hit list, no simulation),
#   * loads hull.png / mods.png / hash.png as data textures,
#   * packs the state into a n_mods x 1 RGBA8 texture, raw bytes untouched,
#   * renders one 76x156 frame through damage.gdshader into a SubViewport, and
#   * writes the frame at native size, plus a 4x nearest-neighbour copy.
#
# The frame is read back only after frame_post_draw, and the viewport is the
# render target rather than the window, so the picture does not depend on the
# compositor, the window size, or when the capture happened.

const SPRITE_W := 76
const SPRITE_H := 156

var data_dir := "res://spike/data"
var out_path := "res://shots/spike.png"
var out4x_path := "res://shots/spike-4x.png"
# When set, the frame after each pass is dumped there as raw RGBA, for
# comparison with the C model's pass dumps.
var passes_dir := ""


var _viewport: SubViewport
var _rect: ColorRect

func _ready() -> void:
	_parse_args()
	run()

func _parse_args() -> void:
	var args := OS.get_cmdline_user_args()
	for i in args.size():
		if args[i] == "--data" and i + 1 < args.size():
			data_dir = args[i + 1]
		elif args[i] == "--out" and i + 1 < args.size():
			out_path = args[i + 1]
		elif args[i] == "--out4x" and i + 1 < args.size():
			out4x_path = args[i + 1]
		elif args[i] == "--passes" and i + 1 < args.size():
			passes_dir = args[i + 1]

func _read_png(path: String) -> Image:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		push_error("spike: cannot read %s" % path)
		return null
	var img := Image.new()
	var err := img.load_png_from_buffer(f.get_buffer(f.get_length()))
	if err != OK:
		push_error("spike: %s is not a PNG (%d)" % [path, err])
		return null
	if img.get_format() != Image.FORMAT_RGBA8:
		img.convert(Image.FORMAT_RGBA8)
	return img

func _read_json(path: String) -> Dictionary:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		push_error("spike: cannot read %s" % path)
		return {}
	var parsed: Variant = JSON.parse_string(f.get_as_text())
	if typeof(parsed) != TYPE_DICTIONARY:
		push_error("spike: %s is not a JSON object" % path)
		return {}
	return parsed

func run() -> void:
	var d := _read_json(data_dir.path_join("spike.json"))
	if d.is_empty():
		get_tree().quit(1)
		return

	var w: int = d["sprite_w"]
	var h: int = d["sprite_h"]
	var n_mods: int = d["n_mods"]
	var alive: Array = d["alive"]
	var vis: Array = d["dmg_vis"]
	var marks: Array = d["dmg_marks"]
	var hp: Array = d["hp"]
	print("spike: %dx%d, %d modules, %d alive, %d rebuilds" % [w, h, n_mods, d["n_alive"], d["rebuilds"]])

	var hull := _read_png(data_dir.path_join("hull.png"))
	var mods := _read_png(data_dir.path_join("mods.png"))
	var hashes := _read_png(data_dir.path_join("hash.png"))
	if hull == null or mods == null or hashes == null:
		get_tree().quit(1)
		return
	if hull.get_width() != w or hull.get_height() != h:
		push_error("spike: hull.png is %dx%d, expected %dx%d" % [hull.get_width(), hull.get_height(), w, h])
	if mods.get_width() != w or mods.get_height() != h:
		push_error("spike: mods.png is %dx%d, expected %dx%d" % [mods.get_width(), mods.get_height(), w, h])
	if hashes.get_height() != n_mods:
		push_error("spike: hash.png has %d rows, expected %d" % [hashes.get_height(), n_mods])

	# State, one texel per module: R alive*255, G dmg_vis, B dmg_marks, A hp.
	# Written as raw bytes so nothing round-trips through a float colour.
	var state_bytes := PackedByteArray()
	state_bytes.resize(n_mods * 4)
	for i in n_mods:
		state_bytes[i * 4 + 0] = 255 if alive[i] != 0 else 0
		state_bytes[i * 4 + 1] = vis[i]
		state_bytes[i * 4 + 2] = marks[i]
		state_bytes[i * 4 + 3] = hp[i]
	var state_img := Image.create_from_data(n_mods, 1, false, Image.FORMAT_RGBA8, state_bytes)

	var mat := ShaderMaterial.new()
	mat.shader = load("res://spike/damage.gdshader")
	mat.set_shader_parameter("hull_tex", ImageTexture.create_from_image(hull))
	mat.set_shader_parameter("mods_tex", ImageTexture.create_from_image(mods))
	mat.set_shader_parameter("hash_tex", ImageTexture.create_from_image(hashes))
	mat.set_shader_parameter("state_tex", ImageTexture.create_from_image(state_img))
	mat.set_shader_parameter("sprite_size", Vector2(w, h))
	mat.set_shader_parameter("grid_w", int(d["grid_w"]))
	mat.set_shader_parameter("grid_h", int(d["grid_h"]))
	mat.set_shader_parameter("px_per_cell", int(d["px_per_cell"]))
	mat.set_shader_parameter("margin", int(d["margin"]))
	mat.set_shader_parameter("rim_px", float(d["rim_px"]))
	mat.set_shader_parameter("metal", int(d["material"]) != 1)
	# HF_WHITE_F (0.925, 0.941, 0.973) in bytes.
	mat.set_shader_parameter("hull_mod", Vector3(236.0, 240.0, 248.0))

	_viewport = SubViewport.new()
	_viewport.size = Vector2i(w, h)
	_viewport.transparent_bg = true
	_viewport.disable_3d = true
	_viewport.msaa_2d = Viewport.MSAA_DISABLED
	_viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	add_child(_viewport)

	_rect = ColorRect.new()
	_rect.position = Vector2.ZERO
	_rect.size = Vector2(w, h)
	_rect.material = mat
	_viewport.add_child(_rect)

	# Textures upload on the first frame the viewport draws; give it a few.
	for _i in 4:
		await RenderingServer.frame_post_draw

	# Optional: dump the state after each pass, which is what the C model's
	# per-pass dumps are compared against. One run, five frames.
	if passes_dir != "":
		var base := ProjectSettings.globalize_path(passes_dir)
		DirAccess.make_dir_recursive_absolute(base)
		for stop in range(0, 5):
			mat.set_shader_parameter("stop_pass", stop)
			for _i in 2:
				await RenderingServer.frame_post_draw
			var frame := _viewport.get_texture().get_image()
			var p := base.path_join("pass-%02d.rgba" % stop)
			var f := FileAccess.open(p, FileAccess.WRITE)
			# raw RGBA bytes, the same layout the model dumps
			f.store_buffer(frame.get_data())
			f.close()
			print("spike: %s" % p)
		mat.set_shader_parameter("stop_pass", 4)

	var shot := _viewport.get_texture().get_image()
	if shot == null:
		push_error("spike: no image from the viewport")
		get_tree().quit(1)
		return
	print("spike: rendered %dx%d format %d" % [shot.get_width(), shot.get_height(), shot.get_format()])

	var native := ProjectSettings.globalize_path(out_path)
	var err := shot.save_png(native)
	print("spike: %s  err=%d" % [native, err])

	var big := Image.create_from_data(w, h, false, Image.FORMAT_RGBA8, shot.get_data())
	big.resize(w * 4, h * 4, Image.INTERPOLATE_NEAREST)
	var native4 := ProjectSettings.globalize_path(out4x_path)
	print("spike: %s  err=%d" % [native4, big.save_png(native4)])

	# A couple of landmarks, so a silently blank frame is obvious in the log.
	print("spike: px(0,0)=%s px(38,78)=%s" % [shot.get_pixel(0, 0), shot.get_pixel(38, 78)])
	get_tree().quit(0)
