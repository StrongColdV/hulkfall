extends Node
# Прибор, а не игра: кладёт PNG в 3D и пишет кадр ровно в размер рисунка.
#
# Вопрос, на который он отвечает: нарисует ли 3D-путь корабль там же и того же
# размера, что 2D. Ответ измеряется сравнением кадра с исходным PNG — этого
# достаточно, чтобы переписывать рендер, не гадая.
#
# Один пиксель рисунка = одна мировая единица: ортокамера сверху, вертикальный
# охват равен высоте рисунка, `SubViewport` ровно в размер рисунка. Из окна кадр
# брать нельзя — окно на этой машине получает размер от композитора (замерено
# 1260x1266 при рисунке 384x832, и соотношение сторон поехало).
#
# Пути приходят из окружения, чтобы прибор годился для любого рисунка:
#   HF_PROBE_SRC  — что положить в 3D
#   HF_PROBE_OUT  — куда записать кадр
#   HF_PROBE_KIND — quad (QuadMesh + материал) или sprite (Sprite3D)
func _ready() -> void:
	var src := OS.get_environment("HF_PROBE_SRC")
	var dst := OS.get_environment("HF_PROBE_OUT")
	var kind := OS.get_environment("HF_PROBE_KIND")
	if kind == "":
		kind = "sprite"
	if src == "" or dst == "":
		print("PROBE: нужны HF_PROBE_SRC и HF_PROBE_OUT")
		get_tree().quit(2)
		return
	var img := Image.load_from_file(src)
	if img == null:
		print("PROBE: не прочитал ", src)
		get_tree().quit(2)
		return
	var w := img.get_width()
	var h := img.get_height()
	var tex := ImageTexture.create_from_image(img)

	var vp := SubViewport.new()
	vp.size = Vector2i(w, h)
	vp.transparent_bg = true
	vp.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	add_child(vp)
	var scene := Node3D.new()
	vp.add_child(scene)

	var cam := Camera3D.new()
	cam.projection = Camera3D.PROJECTION_ORTHOGONAL
	cam.size = float(h)
	cam.keep_aspect = Camera3D.KEEP_HEIGHT
	cam.position = Vector3(0, 100, 0)
	cam.rotation_degrees = Vector3(-90, 0, 0)
	scene.add_child(cam)

	if kind == "quad":
		var quad := MeshInstance3D.new()
		var q := QuadMesh.new()
		q.size = Vector2(w, h)
		quad.mesh = q
		quad.rotation_degrees = Vector3(-90, 0, 0)
		var mat := StandardMaterial3D.new()
		mat.albedo_texture = tex
		mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
		mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		mat.texture_filter = BaseMaterial3D.TEXTURE_FILTER_NEAREST
		mat.cull_mode = BaseMaterial3D.CULL_DISABLED
		quad.material_override = mat
		scene.add_child(quad)
	else:
		var spr := Sprite3D.new()
		spr.texture = tex
		spr.pixel_size = 1.0
		spr.centered = true
		spr.billboard = BaseMaterial3D.BILLBOARD_DISABLED
		spr.texture_filter = BaseMaterial3D.TEXTURE_FILTER_NEAREST
		spr.no_depth_test = true
		spr.rotation_degrees = Vector3(-90, 0, 0)
		scene.add_child(spr)

	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	vp.get_texture().get_image().save_png(dst)
	print("PROBE: %dx%d %s -> %s" % [w, h, kind, dst])
	get_tree().quit()
