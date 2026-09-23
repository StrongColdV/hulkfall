# main_menu.gd — the screen the game opens on.
#
# Before this, starting hulkfall dropped you straight onto the carrier: a screen
# full of systems to spend salvage on, a roster of hulls, and a LAUNCH button,
# with no title, no explanation and nothing that said the game had started
# rather than resumed. Everything on it is meaningful only to someone who has
# already played a run.
#
# So this is a door. It does not decide anything — the same division the hangar,
# the cards and the chest all keep — it reports which item was chosen and lets
# the battle scene act on it.
#
# Keyboard first. Every menu in this game is reachable with W/S and ENTER, not
# only with the mouse: the hangar shipped with a click-only interface whose
# clickable area turned out to be zero by zero, and it was unusable until
# someone noticed. Input that exists on two paths fails on one of them, not on
# both.
extends Control

const AMBER := Color(1.0, 0.69, 0.25)
const AMBER_DIM := Color(0.59, 0.38, 0.13)
const STEEL := Color(0.66, 0.69, 0.75)
const WHITE := Color(0.93, 0.94, 0.97)
const RED := Color(0.91, 0.28, 0.22)

var battle: HulkfallBattle
var font: Font
# The audition screen, so the menu can open it. Held as a plain reference
# rather than looked up by name: the two are created together and either both
# exist or neither does.
var sound_sheet: Control

var open_flag := false
var choice := 0
var hover := -1
var note := ""
var note_t := 0.0
# Why the door is up in the middle of a fight, when it is. Empty for the title
# screen and for the carrier, where there is nothing to explain.
var paused_note := ""

# What the menu offers. An array rather than a chain of ifs so the drawing, the
# keyboard and the mouse all walk the same list and cannot disagree about how
# many items there are or what order they are in.
const ITEMS := ["START", "SOUNDS", "QUIT"]

func _ready() -> void:
	font = ThemeDB.fallback_font
	# The profile is resolved here as well as in the battle, because a session
	# that opens on the carrier has a sky and a glow of its own and both are
	# built before any battle exists. It is idempotent: whichever script gets
	# there first decides, and the other one reads the answer.
	HFQuality.resolve(OS.get_cmdline_user_args())
	# Anchors pinned to the top-left rather than stretched to the full rect.
	#
	# A Control under a CanvasLayer has no parent rect for a layout pass to
	# measure against, so FULL_RECT anchors never turned into a size: the screen
	# measured zero by zero while the viewport was 1600x900, _gui_input never
	# fired because the pointer was never inside it, and nothing on it could be
	# clicked. Godot also warns when a stretched control has its size set by
	# hand, which is the same conflict from the other side.
	#
	# With the anchors pinned, the size is simply ours, and _fit() sets it.
	set_anchors_preset(Control.PRESET_TOP_LEFT)
	mouse_filter = Control.MOUSE_FILTER_STOP
	visible = false
	# Not sized here. A Control that has not been laid out yet refuses a direct
	# size assignment -- "change the anchors or consider using set_deferred()"
	# -- and the anchors are already right, so the size is set when the screen
	# is opened and whenever the window changes underneath it.
	get_viewport().size_changed.connect(_fit)

# The control has to cover the screen to receive clicks, and a Control whose
# parent is a CanvasLayer gets no layout pass to work that out for itself.
func _fit() -> void:
	if not is_inside_tree():
		return
	position = Vector2.ZERO
	size = get_viewport_rect().size

func bind(b: HulkfallBattle) -> void:
	battle = b

func open() -> void:
	open_flag = true
	choice = 0
	hover = -1
	paused_note = ""
	_fit()
	visible = true
	queue_redraw()

# The same door, opened over a fight that is in progress and stopped. The note
# is the reason, in the player's words rather than the code's.
func open_pause(note: String) -> void:
	open()
	paused_note = note
	queue_redraw()

func close() -> void:
	open_flag = false
	visible = false
	if battle:
		battle.menu_closed()

func is_open() -> bool:
	return open_flag

func _vw() -> float:
	return get_viewport_rect().size.x

func _vh() -> float:
	return get_viewport_rect().size.y

func _item_rect(i: int) -> Rect2:
	return Rect2(_vw() * 0.5 - 190.0, _vh() * 0.5 - 40.0 + i * 66.0, 380.0, 54.0)

# ── input ────────────────────────────────────────────────────────────────────

func _activate(i: int) -> void:
	if i < 0 or i >= ITEMS.size():
		return
	match ITEMS[i]:
		"START":
			# The carrier, not a run: it is where salvage is spent and where the
			# choice of hull is made, and going straight into a fight would skip
			# the only screen that explains what the last run was for.
			close()
			if battle:
				battle.open_hangar()
		"SOUNDS":
			close()
			if battle:
				battle.open_sound_sheet()
		"QUIT":
			# Through the battle, not straight out: a run that is still being
			# played ends here, and it ends banked. get_tree().quit(0) from this
			# screen is what made leaving the game cost the run.
			if battle:
				battle.leave_game()
			else:
				get_tree().quit(0)

func _gui_input(event: InputEvent) -> void:
	if not open_flag:
		return
	if event is InputEventMouseMotion:
		var h := -1
		for i in ITEMS.size():
			if _item_rect(i).has_point(event.position):
				h = i
		if h != hover:
			hover = h
			queue_redraw()
	elif event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		for i in ITEMS.size():
			if _item_rect(i).has_point(event.position):
				_activate(i)
				accept_event()
				return

func _unhandled_input(event: InputEvent) -> void:
	if not open_flag:
		return

	if event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		# A click that reached nothing is not a choice; it clears the hover so
		# the keyboard highlight is the only thing left claiming to be selected.
		hover = -1
		queue_redraw()
		return

	if not (event is InputEventKey) or not event.pressed or event.echo:
		return

	match event.keycode:
		KEY_W, KEY_UP:
			choice = wrapi(choice - 1, 0, ITEMS.size())
			queue_redraw()
			get_viewport().set_input_as_handled()
		KEY_S, KEY_DOWN:
			choice = wrapi(choice + 1, 0, ITEMS.size())
			queue_redraw()
			get_viewport().set_input_as_handled()
		KEY_ENTER, KEY_SPACE, KEY_KP_ENTER:
			_activate(choice)
			get_viewport().set_input_as_handled()
		KEY_ESCAPE:
			# Escape backs out of the screen it is on, which is what it means on
			# every other screen in this game -- on the cards and the chest it is
			# the refusal. Here that is the door closing and the fight carrying
			# on. It used to activate the last item, which is QUIT: the key a
			# player presses to leave a menu closed the game, and mid-run it took
			# the run and its salvage with it.
			close()
			get_viewport().set_input_as_handled()

# ── drawing ──────────────────────────────────────────────────────────────────

func _draw() -> void:
	if battle == null or not open_flag:
		return
	draw_rect(Rect2(Vector2.ZERO, Vector2(_vw(), _vh())), Color(0.008, 0.010, 0.018, 1.0), true)

	var cx := _vw() * 0.5
	_text_centred(cx, _vh() * 0.5 - 150.0, "HULKFALL", AMBER, 76)
	_text_centred(cx, _vh() * 0.5 - 108.0, "tear enemy ships apart, section by section", STEEL, 17)
	if paused_note != "":
		_text_centred(cx, _vh() * 0.5 - 76.0, paused_note, AMBER, 16)

	for i in ITEMS.size():
		var r := _item_rect(i)
		var active := (i == choice) or (i == hover)
		var col := AMBER if active else AMBER_DIM
		if active:
			draw_rect(r, Color(AMBER.r, AMBER.g, AMBER.b, 0.10), true)
			draw_rect(r, Color(col.r, col.g, col.b, 0.85), false, 2.0)
		else:
			draw_rect(r, Color(col.r, col.g, col.b, 0.35), false, 1.0)
		_text_centred(cx, r.position.y + 35.0, ITEMS[i], col if active else STEEL, 24)

	_text_centred(cx, _vh() * 0.5 + 128.0, "W / S to choose     ENTER to confirm", STEEL, 14)

	if note_t > 0.0:
		_text_centred(cx, _vh() - 60.0, note, Color(RED.r, RED.g, RED.b, minf(1.0, note_t)), 15)

func _process(delta: float) -> void:
	if note_t > 0.0:
		note_t = maxf(0.0, note_t - delta)
		queue_redraw()

func _text_centred(centre_x: float, y: float, s: String, col: Color, px: int = 14) -> void:
	var w := font.get_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, -1, px).x
	draw_string(font, Vector2(centre_x - w * 0.5, y), s, HORIZONTAL_ALIGNMENT_LEFT, -1, px, col)
