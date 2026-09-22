# sound_sheet.gd — the bank, one sound at a time.
#
# Twenty-two sounds were written for this game and, as of the day this screen
# was added, nobody had heard any of them. Not the player, not the agent that
# wrote them: an agent has no ears, and every claim made about the audio so far
# has been of the form "22 sounds render, none of them is silence, the events
# arrive" — necessary conditions dressed up as a verdict.
#
# That is not a thing to build on. Any work on the sound, including writing
# music to sit under it, is guesswork until someone has actually listened, and
# the only way to listen to a bank is one sound at a time with its name on
# screen. So this exists before the improvements rather than after them.
#
# Move with W/S and the sound plays as you land on it; ENTER plays it again.
# ESC or Q returns to the menu.
extends Control

const AMBER := Color(1.0, 0.69, 0.25)
const AMBER_DIM := Color(0.59, 0.38, 0.13)
const STEEL := Color(0.66, 0.69, 0.75)
const WHITE := Color(0.93, 0.94, 0.97)
const GREEN := Color(0.47, 0.90, 0.55)

var battle: HulkfallBattle
var font: Font

var open_flag := false
var cursor := 0
var count := 0

func _ready() -> void:
	font = ThemeDB.fallback_font
	# Pinned anchors, like every other screen: a Control under a CanvasLayer gets
	# no layout pass, so a stretched rect stays zero and nothing can be clicked.
	set_anchors_preset(Control.PRESET_TOP_LEFT)
	mouse_filter = Control.MOUSE_FILTER_STOP
	visible = false
	get_viewport().size_changed.connect(_fit)

func _fit() -> void:
	if not is_inside_tree():
		return
	position = Vector2.ZERO
	size = get_viewport_rect().size

func bind(b: HulkfallBattle) -> void:
	battle = b

func open() -> void:
	open_flag = true
	# Asked here rather than in bind(): bind() runs while the scene is being
	# built, before the simulation has started, and the bank does not exist yet.
	# The first version asked then, got zero, and drew an empty list.
	count = int(battle.sim.sound_count()) if battle else 0
	cursor = 0
	_fit()
	visible = true
	queue_redraw()
	_play()

func close() -> void:
	open_flag = false
	visible = false

func is_open() -> bool:
	return open_flag

func _vw() -> float:
	return get_viewport_rect().size.x

func _vh() -> float:
	return get_viewport_rect().size.y

func _play() -> void:
	# Through the game's own audio node, so what is heard here is what a fight
	# would play rather than a second path to the same samples.
	if battle and battle.audio:
		battle.audio.preview(cursor)

func _move(step: int) -> void:
	if count <= 0:
		return
	cursor = wrapi(cursor + step, 0, count)
	queue_redraw()
	_play()

# ── input ────────────────────────────────────────────────────────────────────

func _row_rect(i: int) -> Rect2:
	return Rect2(_vw() * 0.5 - 420.0, 150.0 + i * 26.0, 840.0, 24.0)

func _gui_input(event: InputEvent) -> void:
	if not open_flag:
		return
	if event is InputEventMouseMotion:
		for i in count:
			if _row_rect(i).has_point(event.position) and i != cursor:
				cursor = i
				queue_redraw()
				_play()
				return
	elif event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		for i in count:
			if _row_rect(i).has_point(event.position):
				cursor = i
				queue_redraw()
				_play()
				accept_event()
				return

func _unhandled_input(event: InputEvent) -> void:
	if not open_flag:
		return
	if not (event is InputEventKey) or not event.pressed or event.echo:
		return
	match event.keycode:
		KEY_W, KEY_UP:
			_move(-1)
		KEY_S, KEY_DOWN:
			_move(1)
		KEY_ENTER, KEY_SPACE, KEY_KP_ENTER:
			_play()
		KEY_ESCAPE, KEY_Q:
			close()
			if battle:
				battle.open_menu()
		_:
			return
	get_viewport().set_input_as_handled()

# ── drawing ──────────────────────────────────────────────────────────────────

func _process(_delta: float) -> void:
	if open_flag:
		queue_redraw() # the "playing" marker follows the voice, not a timer

func _draw() -> void:
	if battle == null or not open_flag:
		return
	draw_rect(Rect2(Vector2.ZERO, Vector2(_vw(), _vh())), Color(0.008, 0.010, 0.018, 1.0), true)

	var cx := _vw() * 0.5
	_text_centred(cx, 74.0, "SOUND BANK", AMBER, 40)
	_text_centred(cx, 100.0, "everything the game can say, and what makes it say it", STEEL, 15)
	_text_centred(cx, 122.0, "W / S to move     ENTER to replay     ESC to go back", AMBER_DIM, 13)

	var sounding: bool = battle.audio != null and battle.audio.preview_active()

	for i in count:
		var r := _row_rect(i)
		var here := i == cursor
		if here:
			draw_rect(r, Color(AMBER.r, AMBER.g, AMBER.b, 0.12), true)
		var col := AMBER if here else STEEL
		_text(r.position + Vector2(18, 18), "%2d  %s" % [i, battle.sim.sound_name(i)], col, 17)
		_text(r.position + Vector2(320, 18), battle.sim.sound_cause(i), STEEL if here else AMBER_DIM, 14)
		if here and sounding:
			# A dot rather than a bar: there is no honest progress to show. The
			# mixer's voices do not report their position, and inventing one
			# would be the screen telling a story about a number it does not have.
			draw_circle(r.position + Vector2(r.size.x - 20.0, 12.0), 5.0, GREEN)

	_text_centred(cx, _vh() - 40.0, "the bank is unchanged since it was written: nothing on this screen has been tuned by ear",
			AMBER_DIM, 13)

func _text_centred(centre_x: float, y: float, s: String, col: Color, px: int = 14) -> void:
	var w := font.get_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, -1, px).x
	draw_string(font, Vector2(centre_x - w * 0.5, y), s, HORIZONTAL_ALIGNMENT_LEFT, -1, px, col)

func _text(pos: Vector2, s: String, col: Color, px: int = 14) -> void:
	draw_string(font, pos, s, HORIZONTAL_ALIGNMENT_LEFT, -1, px, col)
