extends Node
# Probe run: builds a state texture with known bytes, renders it through a
# 76x156 SubViewport, and prints what came back. Used once, to pin the colour
# pipeline down by measurement rather than by assumption.

const W := 76
const H := 156

func _ready() -> void:
	var mode := 0
	var out := "res://shots/probe.png"
	var args := OS.get_cmdline_user_args()
	for i in args.size():
		if args[i] == "--mode" and i + 1 < args.size():
			mode = int(args[i + 1])
		elif args[i] == "--out" and i + 1 < args.size():
			out = args[i + 1]

	var img := Image.create(61, 1, false, Image.FORMAT_RGBA8)
	for i in 61:
		img.set_pixel(i, 0, Color(i / 255.0, (255 - i) / 255.0, (i * 2 % 256) / 255.0, (255 - i * 2 % 256) / 255.0))
	var state := ImageTexture.create_from_image(img)

	var vp := SubViewport.new()
	vp.size = Vector2i(W, H)
	vp.transparent_bg = true
	vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	vp.disable_3d = true
	add_child(vp)

	var rect := ColorRect.new()
	rect.size = Vector2(W, H)
	var mat := ShaderMaterial.new()
	mat.shader = load("res://spike/tools/probe.gdshader")
	mat.set_shader_parameter("state_tex", state)
	mat.set_shader_parameter("mode", mode)
	rect.material = mat
	vp.add_child(rect)

	for _i in 4:
		await RenderingServer.frame_post_draw
	var tex := vp.get_texture()
	var got := tex.get_image()
	print("probe: viewport image ", got.get_width(), "x", got.get_height(), " format ", got.get_format())
	print("probe: expected texel 0 = ", img.get_pixel(0, 0), " texel 30 = ", img.get_pixel(30, 0))
	print("probe: got      pixel(0,0) = ", got.get_pixel(0, 0), " pixel(30,0) = ", got.get_pixel(30, 0))
	# A few more, spread out, including a fully transparent output pixel.
	for x in [1, 2, 5, 10, 60, 61, 75]:
		print("probe: got pixel(", x, ",0) = ", got.get_pixel(x, 0), " raw bytes ",
			got.get_data()[ (0 * got.get_width() + x) * 4 ], ",", got.get_data()[(0 * got.get_width() + x) * 4 + 1], ",",
			got.get_data()[(0 * got.get_width() + x) * 4 + 2], ",", got.get_data()[(0 * got.get_width() + x) * 4 + 3])
	var path := ProjectSettings.globalize_path(out)
	var err := got.save_png(path)
	print("probe: save_png ", path, " err=", err)
	get_tree().quit(0)
