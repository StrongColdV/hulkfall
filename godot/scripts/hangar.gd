# hangar.gd — the screen between runs.
#
# A roguelite needs a reason to start again after losing, and the reason has to
# be something the last run left behind. Here that is salvage, spent on the
# carrier that launches the next one: six permanent tracks and a roster of
# starting hulls.
#
# The design rule the C side enforces, and which this screen must not undermine,
# is that none of it can make a bad pilot good. Every track is a modest
# percentage with a cap. So the hangar is deliberately not a power fantasy: it
# is a place to spend what you earned and to choose what kind of run to have.
#
# Nothing here decides anything. It asks the simulation for the record, shows
# it, and reports what was clicked — the same division as the card and chest
# screens, for the same reason.
extends Control

const AMBER := Color(1.0, 0.69, 0.25)
const AMBER_DIM := Color(0.59, 0.38, 0.13)
const STEEL := Color(0.66, 0.69, 0.75)
const WHITE := Color(0.93, 0.94, 0.97)
const GREEN := Color(0.47, 0.90, 0.55)
const RED := Color(0.91, 0.28, 0.22)

var battle: HulkfallBattle
var font: Font

var meta := PackedInt32Array()
var row_buf := PackedInt32Array()
var caps := PackedInt32Array()
var open_flag := false
var hover := Vector2i(-1, -1)
var note := ""
var note_t := 0.0

# Header indices, mirroring HF_UI_META_HEADER in ext/hf_bridge.h.
const M_SCRAP_LO := 0
const M_RUNS := 2
const M_WINS := 3
const M_BEST_KILLS := 4
const M_BEST_TIME := 5
const M_SELECTED := 6
const M_N_TRACKS := 7
const M_N_SHIPS := 8
const M_TRACK0 := 9 # six levels follow

func _ready() -> void:
	font = ThemeDB.fallback_font
	set_anchors_preset(Control.PRESET_FULL_RECT)
	set_process(true)
	mouse_filter = Control.MOUSE_FILTER_STOP
	visible = false

func bind(b: HulkfallBattle) -> void:
	battle = b
	caps.resize(3)
	if battle.sim.meta_caps(caps) == 3:
		meta.resize(caps[0])
		row_buf.resize(maxi(caps[1], caps[2]))

func open() -> void:
	open_flag = true
	visible = true
	_refresh()

func close() -> void:
	open_flag = false
	visible = false

func is_open() -> bool:
	return open_flag

func _refresh() -> void:
	battle.sim.meta_state(meta)
	queue_redraw()

func scrap() -> int:
	# The record carries scrap as a 64-bit number across two 31-bit halves,
	# because a packed int array is 32-bit and a long run can bank a lot.
	return meta[M_SCRAP_LO] + (meta[M_SCRAP_LO + 1] << 31)

# ── geometry ─────────────────────────────────────────────────────────────────

const TRACK_W := 430.0
const TRACK_H := 62.0
const SHIP_W := 300.0
const SHIP_H := 74.0

func _vw() -> float:
	return get_viewport_rect().size.x

func _vh() -> float:
	return get_viewport_rect().size.y

func _track_rect(i: int) -> Rect2:
	return Rect2(_vw() * 0.5 - 640.0, 156.0 + i * (TRACK_H + 10.0), TRACK_W, TRACK_H)

func _ship_rect(i: int) -> Rect2:
	return Rect2(_vw() * 0.5 + 40.0, 156.0 + i * (SHIP_H + 10.0), SHIP_W, SHIP_H)

func _launch_rect() -> Rect2:
	return Rect2(_vw() * 0.5 - 130.0, _vh() - 108.0, 260.0, 54.0)

# ── input ────────────────────────────────────────────────────────────────────

func _gui_input(event: InputEvent) -> void:
	if not open_flag:
		return
	if event is InputEventMouseMotion:
		hover = Vector2i(-1, -1)
		for i in meta[M_N_TRACKS]:
			if _track_rect(i).has_point(event.position):
				hover = Vector2i(0, i)
		for i in meta[M_N_SHIPS]:
			if _ship_rect(i).has_point(event.position):
				hover = Vector2i(1, i)
		if _launch_rect().has_point(event.position):
			hover = Vector2i(2, 0)
		queue_redraw()
	elif event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		_click_at(event.position)
		accept_event()

func _unhandled_input(event: InputEvent) -> void:
	if not open_flag:
		return
	if not (event is InputEventKey) or not event.pressed or event.echo:
		return
	if event.keycode == KEY_ENTER or event.keycode == KEY_SPACE:
		launch()
		get_viewport().set_input_as_handled()

func _click_at(p: Vector2) -> void:
	for i in meta[M_N_TRACKS]:
		if _track_rect(i).has_point(p):
			_buy_track(i)
			return
	for i in meta[M_N_SHIPS]:
		if _ship_rect(i).has_point(p):
			_click_ship(i)
			return
	if _launch_rect().has_point(p):
		launch()

func _buy_track(i: int) -> void:
	battle.sim.meta_track(i, row_buf)
	var cost := row_buf[2]
	if cost < 0:
		_say("already at maximum")
	elif row_buf[4] == 0:
		_say("not enough salvage")
	elif battle.sim.meta_buy_track(i):
		_say("installed")
	_refresh()

func _click_ship(i: int) -> void:
	battle.sim.meta_ship(i, row_buf)
	if row_buf[0] != 0:
		battle.sim.meta_select_ship(i)
		_say("hull selected")
	elif battle.sim.meta_buy_ship(i):
		battle.sim.meta_select_ship(i)
		_say("hull unlocked")
	else:
		_say("not enough salvage")
	_refresh()

func _say(msg: String) -> void:
	note = msg
	note_t = 2.4

func launch() -> void:
	close()
	battle.restart_run()

func _process(delta: float) -> void:
	if not open_flag:
		return
	if note_t > 0.0:
		note_t = maxf(0.0, note_t - delta)
		queue_redraw()

# ── drawing ──────────────────────────────────────────────────────────────────

func _draw() -> void:
	if battle == null or not open_flag:
		return
	draw_rect(Rect2(Vector2.ZERO, Vector2(_vw(), _vh())), Color(0.012, 0.014, 0.022, 0.97), true)

	var cx := _vw() * 0.5
	_text_centred(cx, 62, "CARRIER", AMBER, 40)
	_text_centred(cx, 90, "what the last run left behind", STEEL, 15)

	# Salvage and the record, which is the only reason the number is worth
	# showing at all.
	_text(Vector2(cx - 640.0, 128.0), "SALVAGE   %d" % scrap(), AMBER, 24)
	var rec := "runs %d   wins %d   best %d kills   best %ds" % [
		meta[M_RUNS], meta[M_WINS], meta[M_BEST_KILLS], meta[M_BEST_TIME]]
	_text(Vector2(cx + 40.0, 128.0), rec, STEEL, 15)

	_text(Vector2(cx - 640.0, 148.0), "SYSTEMS", AMBER_DIM, 13)
	_text(Vector2(cx + 40.0, 148.0), "STARTING HULL", AMBER_DIM, 13)

	for i in meta[M_N_TRACKS]:
		_draw_track(i)
	for i in meta[M_N_SHIPS]:
		_draw_ship(i)
	_draw_launch()

	if note_t > 0.0:
		_text_centred(cx, _vh() - 126, note, Color(AMBER.r, AMBER.g, AMBER.b, minf(1.0, note_t)), 15)

func _draw_track(i: int) -> void:
	if battle.sim.meta_track(i, row_buf) <= 0:
		return
	var r := _track_rect(i)
	var level: int = row_buf[0]
	var maxl: int = row_buf[1]
	var cost: int = row_buf[2]
	var can: bool = row_buf[4] != 0
	var hot := hover == Vector2i(0, i)

	draw_rect(r, Color(0.035, 0.040, 0.055, 0.95 if hot else 0.85), true)
	draw_rect(r, Color(AMBER.r, AMBER.g, AMBER.b, 0.9 if hot else 0.45), false, 2.0 if hot else 1.0)

	_text(r.position + Vector2(16, 24), battle.sim.meta_track_name(i), WHITE, 18)
	_text(r.position + Vector2(16, 44), battle.sim.meta_track_desc(i), STEEL, 12)

	# Pips, not a number: at a glance a track should read as "how far along am I"
	# rather than as a value to compare against another value.
	var pip_x := r.position.x + 16.0
	for p in maxl:
		var pr := Rect2(pip_x + p * 14.0, r.position.y + 50, 10, 6)
		draw_rect(pr, AMBER if p < level else Color(0.16, 0.17, 0.21), true)

	var label := "MAX" if cost < 0 else "%d" % cost
	var col := AMBER_DIM if cost < 0 else (GREEN if can else RED)
	_text_right(r.position + Vector2(r.size.x - 16, 34), label, col, 20)

func _draw_ship(i: int) -> void:
	if battle.sim.meta_ship(i, row_buf) <= 0:
		return
	var r := _ship_rect(i)
	var unlocked: bool = row_buf[0] != 0
	var cost: int = row_buf[1]
	var selected: bool = row_buf[2] != 0
	var hot := hover == Vector2i(1, i)

	draw_rect(r, Color(0.035, 0.040, 0.055, 0.95 if hot else 0.85), true)
	var border := GREEN if selected else (AMBER if unlocked else Color(0.30, 0.32, 0.38))
	draw_rect(r, Color(border.r, border.g, border.b, 0.95 if (selected or hot) else 0.45), false,
			2.0 if (selected or hot) else 1.0)

	_text(r.position + Vector2(16, 26), battle.sim.meta_ship_name(i),
			WHITE if unlocked else Color(0.55, 0.58, 0.64), 18)
	_text(r.position + Vector2(16, 48), battle.sim.meta_ship_desc(i), STEEL, 12)

	if selected:
		_text_right(r.position + Vector2(r.size.x - 16, 26), "SELECTED", GREEN, 13)
	elif unlocked:
		_text_right(r.position + Vector2(r.size.x - 16, 26), "READY", AMBER_DIM, 13)
	else:
		_text_right(r.position + Vector2(r.size.x - 16, 26), "%d" % cost, AMBER, 16)

func _draw_launch() -> void:
	var r := _launch_rect()
	var hot := hover == Vector2i(2, 0)
	draw_rect(r, Color(0.10, 0.08, 0.04, 0.95 if hot else 0.8), true)
	draw_rect(r, AMBER, false, 2.0 if hot else 1.0)
	_text_centred(r.position.x + r.size.x * 0.5, r.position.y + 35, "LAUNCH", AMBER, 24)
	_text_centred(_vw() * 0.5, r.position.y + 72, "ENTER", AMBER_DIM, 13)

func _text(pos: Vector2, s: String, col: Color, px: int = 14) -> void:
	draw_string(font, pos, s, HORIZONTAL_ALIGNMENT_LEFT, -1, px, col)

func _text_right(pos: Vector2, s: String, col: Color, px: int = 14) -> void:
	draw_string(font, pos, s, HORIZONTAL_ALIGNMENT_RIGHT, -1, px, col)

func _text_centred(centre_x: float, y: float, s: String, col: Color, px: int = 14) -> void:
	var w := font.get_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, -1, px).x
	draw_string(font, Vector2(centre_x - w * 0.5, y), s, HORIZONTAL_ALIGNMENT_LEFT, -1, px, col)
