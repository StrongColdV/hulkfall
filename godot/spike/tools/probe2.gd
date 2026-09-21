extends Node
# Exhaustive colour-pipeline probe: every 8-bit value through every stage.

func _ready() -> void:
	var mode := 0
	var out := "res://shots/probe2.png"
	var args := OS.get_cmdline_user_args()
	for i in args.size():
		if args[i] == "--mode" and i + 1 < args.size():
			mode = int(args[i + 1])
		elif args[i] == "--out" and i + 1 < args.size():
			out = args[i + 1]

	var img8 := Image.create(256, 256, false, Image.FORMAT_RGBA8)
	var imgf := Image.create(256, 256, false, Image.FORMAT_RGBAF)
	for y in 256:
		for x in 256:
			var c := Color(x / 255.0, y / 255.0, 0.5, 1.0)
			img8.set_pixel(x, y, c)
			imgf.set_pixel(x, y, c)
	var t8 := ImageTexture.create_from_image(img8)
	var tf := ImageTexture.create_from_image(imgf)
	print("probe2: image8 format=", t8.get_image().get_format(), " imagef=", tf.get_image().get_format())

	var vp := SubViewport.new()
	vp.size = Vector2i(256, 256)
	vp.transparent_bg = true
	vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	vp.disable_3d = true
	add_child(vp)

	var rect := ColorRect.new()
	rect.size = Vector2(256, 256)
	var mat := ShaderMaterial.new()
	mat.shader = load("res://spike/tools/probe2.gdshader")
	mat.set_shader_parameter("state8", t8)
	mat.set_shader_parameter("statef", tf)
	mat.set_shader_parameter("mode", mode)
	rect.material = mat
	vp.add_child(rect)

	for _i in 4:
		await RenderingServer.frame_post_draw
	var got := vp.get_texture().get_image()
	print("probe2: got ", got.get_width(), "x", got.get_height(), " format ", got.get_format())
	var path := ProjectSettings.globalize_path(out)
	got.save_png(path)
	print("probe2: saved ", path)
	# Print the mapping for the red channel along y=0.
	var line := ""
	for x in range(0, 256, 8):
		line += "%d->%d " % [x, roundi(got.get_pixel(x, 0).r * 255.0)]
	print("probe2: R map (x -> out): ", line)
	get_tree().quit(0)
