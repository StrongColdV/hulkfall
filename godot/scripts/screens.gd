# screens.gd — the two moments the run stops and asks something.
#
# A Vampire-Survivors run is mostly flying, and the two places where it is not
# are the level-up card and the chest. They are also the whole progression
# system: the cards are the build, and the chest is the slot machine that pays
# for killing elites. So they get the whole frame, and they take their time.
#
# Both are driven entirely by the simulation. This script asks what is on offer
# and reports a choice back; it never decides anything. It also turns the run's
# own resolution off (set_interactive) — otherwise the simulation would answer
# its own card screens from its seeded stream, which is exactly what makes a
# headless run reproducible and exactly what must not happen in a window.
extends Control

const ICONS := preload("res://scripts/card_icons.gd")

const RARITY := [
	Color(0.62, 0.65, 0.70), # common — steel
	Color(0.35, 0.85, 0.45), # uncommon — green
	Color(0.36, 0.72, 1.00), # rare — blue
	Color(1.00, 0.72, 0.28), # the good one — amber
]
const RARITY_NAME := ["COMMON", "IMPROVED", "RARE", "EXCEPTIONAL"]

const CARD_KIND := ["NEW WEAPON", "WEAPON UPGRADE", "SYSTEM UPGRADE"]

# A card is 340 wide, and the icon takes a little over a third of its height.
# Big enough that the silhouette is the first thing read and the name is the
# confirmation, rather than the other way round.
const CARD_ICON := 128.0
const ROW_ICON := 42.0

var battle: HulkfallBattle
var font: Font

var card_buf := PackedInt32Array()
var chest_f := PackedFloat32Array()
var chest_i := PackedInt32Array()
var caps := PackedInt32Array()

# Which card the pointer is over, or -1. Hover is the only feedback a mouse
# needs on a screen where every option is always takeable.
var hover := -1
var shown_names := {}
var _t := 0.0

func _ready() -> void:
	font = ThemeDB.fallback_font
	mouse_filter = Control.MOUSE_FILTER_PASS
	set_anchors_preset(Control.PRESET_FULL_RECT)
	caps.resize(5)

func bind(b: HulkfallBattle, interactive: bool) -> void:
	battle = b
	# Ask the simulation how big its own interface buffers are, rather than
	# repeating the numbers here where they could drift.
	if battle.sim.ui_caps(caps) == 5:
		card_buf.resize(caps[0])
		chest_i.resize(caps[1])
		chest_f.resize(caps[2])
	# A screenshot run stays non-interactive unless it specifically asked to be
	# held on a screen. That is what keeps a frame comparable with the C
	# binary's: the run still answers its own cards from the seeded stream, so
	# the same seed reaches the same world state. A played game does the
	# opposite, and the player answers them.
	battle.sim.set_interactive(interactive)

func _process(delta: float) -> void:
	if battle == null:
		return
	# The pulse clock stops with a frozen run. This is the one thing on these
	# screens that does not come out of the snapshot: it is accumulated from real
	# frame deltas, so a pulse driven by it makes two runs of the same screenshot
	# differ by however long each took to reach the frame. That is exactly what
	# happened to the chest screen — a screenshot that is not reproducible is not
	# evidence, and the port's whole claim is that the same seed gives the same
	# PNG.
	if not battle.frozen():
		_t += delta
	var active := card_open() or chest_open()
	if active:
		queue_redraw()
		# The pointer drives the hover, so the card under it is the card a click
		# would take.
		hover = card_open() and _card_at(get_local_mouse_position()) or -1

func card_open() -> bool:
	return battle != null and battle.sim.card_state(card_buf) > 0 and card_buf[0] != 0

func chest_open() -> bool:
	return battle != null and battle.sim.chest_state(chest_f, chest_i) > 0 and chest_i[0] != 0

# ── input ────────────────────────────────────────────────────────────────────

func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		if card_open():
			var i := _card_at(event.position)
			if i >= 0:
				battle.sim.card_choose(i)
				accept_event()
		elif chest_open():
			battle.sim.chest_confirm(0)
			accept_event()

func _unhandled_input(event: InputEvent) -> void:
	if not (event is InputEventKey) or not event.pressed or event.echo:
		return
	var k: int = event.keycode
	if card_open():
		# Three cards, three keys. A run offers a card every few seconds, so a
		# choice that needs aiming at costs more than it is worth.
		if k >= KEY_1 and k < KEY_1 + 3:
			battle.sim.card_choose(k - KEY_1)
			get_viewport().set_input_as_handled()
	elif chest_open():
		var choosing := chest_i[2] != 0
		if choosing and k >= KEY_1 and k < KEY_1 + 4:
			battle.sim.chest_confirm(k - KEY_1)
			get_viewport().set_input_as_handled()
		elif not choosing and (k == KEY_SPACE or k == KEY_ENTER):
			battle.sim.chest_confirm(0)
			get_viewport().set_input_as_handled()

# ── geometry ─────────────────────────────────────────────────────────────────

const CARD_W := 340.0
const CARD_H := 430.0
const CARD_GAP := 40.0

func _card_rect(i: int) -> Rect2:
	var total := 3.0 * CARD_W + 2.0 * CARD_GAP
	var x := (size.x - total) * 0.5 + float(i) * (CARD_W + CARD_GAP)
	return Rect2(x, (size.y - CARD_H) * 0.5 + 30.0, CARD_W, CARD_H)

func _card_at(p: Vector2) -> int:
	for i in 3:
		if _card_rect(i).has_point(p):
			return i
	return -1

# ── drawing ──────────────────────────────────────────────────────────────────

func _draw() -> void:
	if battle == null:
		return
	if card_open():
		_draw_cards()
	elif chest_open():
		_draw_chest()

func _backdrop(a: float) -> void:
	# Dimming the battle rather than hiding it: the player should still be able
	# to see what is shooting at them while they decide.
	draw_rect(Rect2(Vector2.ZERO, size), Color(0.01, 0.012, 0.02, a), true)

func _text(pos: Vector2, s: String, col: Color, px: int = 14) -> void:
	draw_string(font, pos, s, HORIZONTAL_ALIGNMENT_LEFT, -1, px, col)

func _text_centred(centre_x: float, y: float, s: String, col: Color, px: int = 14) -> void:
	var w := font.get_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, -1, px).x
	draw_string(font, Vector2(centre_x - w * 0.5, y), s, HORIZONTAL_ALIGNMENT_LEFT, -1, px, col)

# Centred text that shrinks to fit rather than overflowing the card. Names like
# "HARDENED SUBSYSTEMS" and "MINEFIELD PROJECTOR" are wider than 340 pixels at
# the size a name wants to be, and a name that runs off the plate looks like a
# bug rather than a card.
func _text_fitted(centre_x: float, y: float, s: String, col: Color, px: int, limit: float) -> void:
	var size_px := px
	while size_px > 11 and font.get_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, -1, size_px).x > limit:
		size_px -= 1
	_text_centred(centre_x, y, s, col, size_px)

func _text_left_fitted(pos: Vector2, s: String, col: Color, px: int, limit: float) -> void:
	var size_px := px
	while size_px > 11 and font.get_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, -1, size_px).x > limit:
		size_px -= 1
	_text(pos, s, col, size_px)

func _draw_cards() -> void:
	_backdrop(0.72)
	var cx := size.x * 0.5
	_text_centred(cx, 92, "LEVEL %d" % int(card_buf[2]), Color(1.0, 0.69, 0.25), 44)
	_text_centred(cx, 124, "choose one", Color(0.66, 0.69, 0.75), 16)

	for i in 3:
		var r := _card_rect(i)
		var b := 5 + i * 9
		var kind := card_buf[b + 0]
		var id := card_buf[b + 1]
		var level := card_buf[b + 2]
		var rarity: int = clampi(card_buf[b + 7], 0, 3)
		var col: Color = RARITY[rarity]
		var accent := Color(card_buf[b + 4] / 255.0, card_buf[b + 5] / 255.0, card_buf[b + 6] / 255.0)
		var hot := hover == i
		var card_cx := r.position.x + r.size.x * 0.5

		draw_rect(r, Color(0.035, 0.040, 0.055, 0.94 if hot else 0.86), true)
		draw_rect(r, Color(col.r, col.g, col.b, 1.0 if hot else 0.55), false, 2.0 if hot else 1.0)
		# A colour bar in the weapon's own colour, so a card is identifiable by
		# shape and hue before the name is read.
		draw_rect(Rect2(r.position + Vector2(1, 1), Vector2(r.size.x - 2, 5)), accent, true)

		# The header, then the picture, then the words. The icon is the card's
		# centre of gravity: it is what says "railgun" across the room, and the
		# type line above it only says what kind of thing it is.
		_text_centred(card_cx, r.position.y + 42, RARITY_NAME[rarity], col, 13)
		_text_centred(card_cx, r.position.y + 66, CARD_KIND[kind], Color(0.55, 0.58, 0.64), 12)
		ICONS.draw_module(self, Vector2(card_cx, r.position.y + 146.0), CARD_ICON, kind, id, accent, rarity)

		var name: String = _name_for(i)
		_text_fitted(card_cx, r.position.y + 248, name, Color(0.93, 0.94, 0.97), 25, r.size.x - 48.0)

		var desc: String = battle.sim.card_desc(i)
		if desc != "":
			# For a passive this is what the module does; for a weapon it is the
			# short designation the weapon table carries, which reads as a
			# stencil under the name rather than as a sentence.
			_text_fitted(card_cx, r.position.y + 276, desc, Color(0.62, 0.65, 0.70), 14, r.size.x - 48.0)

		draw_line(Vector2(r.position.x + 30, r.position.y + 306),
				Vector2(r.position.x + r.size.x - 30, r.position.y + 306),
				Color(col.r, col.g, col.b, 0.22), 1.0)

		# Level pips: how far up this thing already is. The card's `level` is
		# what it would become, so a new weapon shows one pip.
		var max_level: int = maxi(1, card_buf[b + 8])
		var pip_w := (r.size.x - 60.0) / float(max_level)
		for p in max_level:
			var pr := Rect2(r.position + Vector2(30 + p * pip_w, 330), Vector2(pip_w - 4, 9))
			var filled := p < level
			draw_rect(pr, accent if filled else Color(0.16, 0.17, 0.21), true)
			if filled:
				draw_rect(Rect2(pr.position, Vector2(pr.size.x, 1.5)), accent.lightened(0.35), true)
		_text_centred(card_cx, r.position.y + 360, "LEVEL %d OF %d" % [level, max_level], accent, 13)

		_text_centred(card_cx, r.position.y + r.size.y - 24, "[%d]" % (i + 1),
				Color(0.55, 0.58, 0.64), 15)

# Names are asked for once per card and cached: the call crosses into C, and the
# card does not change while it is on screen.
func _name_for(i: int) -> String:
	var key := "%d:%d:%d" % [card_buf[1], i, card_buf[5 + i * 9 + 1]]
	if not shown_names.has(key):
		shown_names[key] = battle.sim.card_name(i)
		if shown_names.size() > 64:
			shown_names.clear()
	return shown_names[key]

func _draw_chest() -> void:
	_backdrop(0.80)
	var cx := size.x * 0.5
	# The reveal is deliberately slow. The suspense is the reward; a chest that
	# resolved instantly would be a shopping list.
	var t := chest_f[0]
	var flash := chest_f[1]
	var n := int(chest_i[4])
	var revealed: int = clampi(int(t / 0.32), 1, maxi(1, n))
	var done := chest_i[1] != 0
	var choosing := chest_i[2] != 0

	_text_centred(cx, 96, "SALVAGE CACHE", Color(1.0, 0.69, 0.25), 40)
	_text_centred(cx, 126, "%d found" % n, Color(0.66, 0.69, 0.75), 16)

	if chest_i[5] != 0:
		var pulse := 0.7 + 0.3 * sin(_t * 5.0)
		_text_centred(cx, 176, "★  EVOLUTION  ★", Color(1.0, 0.72, 0.28, pulse), 26)

	var row_h := 54.0
	var top := 208.0
	for i in n:
		var b := 10 + i * 9
		var rarity: int = clampi(chest_i[b + 7], 0, 3)
		var col: Color = RARITY[rarity]
		var shown := i < revealed or done
		var r := Rect2(cx - 330.0, top + i * row_h, 660.0, row_h - 8.0)
		draw_rect(r, Color(0.035, 0.040, 0.055, 0.92 if shown else 0.35), true)
		draw_rect(r, Color(col.r, col.g, col.b, 0.9 if shown else 0.25), false, 1.0)
		draw_rect(Rect2(r.position, Vector2(5, r.size.y)), col if shown else Color(0.15, 0.16, 0.2), true)

		if not shown:
			_text(r.position + Vector2(24, 30), "· · ·", Color(0.35, 0.37, 0.42), 20)
			continue

		# The same icon the card would show, at row size. A chest is a list of
		# modules rolling past, and it is only readable at a glance if the
		# pictures are the same pictures.
		var accent := Color(chest_i[b + 4] / 255.0, chest_i[b + 5] / 255.0, chest_i[b + 6] / 255.0)
		ICONS.draw_module(self, Vector2(r.position.x + 30.0, r.position.y + r.size.y * 0.5),
				ROW_ICON, chest_i[b + 0], chest_i[b + 1], accent, rarity)

		var nm: String = battle.sim.chest_item_name(i)
		var kind := chest_i[b + 0]
		_text_left_fitted(r.position + Vector2(62, 32), nm, Color(0.93, 0.94, 0.97), 21, 340.0)
		var rarity_label: String = RARITY_NAME[rarity]
		var kind_label: String = CARD_KIND[kind]
		_text(r.position + Vector2(430, 32), "%s  ·  %s" % [rarity_label, kind_label], col, 13)
		# A freshly locked-in row flares.
		if i == revealed - 1 and not done:
			draw_rect(r, Color(1.0, 1.0, 1.0, flash * 0.25), true)

	if choosing:
		_text_centred(cx, top + n * row_h + 46, "choose a slot — [1] [2] [3] [4]",
				Color(1.0, 0.72, 0.28), 20)
	elif done:
		var pulse := 0.6 + 0.4 * absf(sin(_t * 2.2))
		_text_centred(cx, top + n * row_h + 46, "SPACE to continue",
				Color(1.0, 0.69, 0.25, pulse), 20)
