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

const CARD_KIND := ["NEW WEAPON", "WEAPON UPGRADE", "SYSTEM UPGRADE", "ELEMENTAL MOD"]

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
# The fit, and the player's own gun mounts. Both sizes come from the simulation
# through ui_caps, like the two above, so a mount added to a hull cannot leave a
# buffer here one short of it.
var fit_buf := PackedInt32Array()
var mount_buf := PackedFloat32Array()
var caps := PackedInt32Array()

# Which card the pointer is over, or -1. Hover is the only feedback a mouse
# needs on a screen where every option is always takeable.
var hover := -1
# The same, for the mount under the pointer on the install screen.
var hover_mount := -1
# Whether a modal was up last frame, so the frame it closes on is redrawn empty.
var _was_active := false
var shown_names := {}
var shown_weapons := {}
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
		fit_buf.resize(caps[3])
		mount_buf.resize(caps[4])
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
	var active := fit_open() or card_open() or chest_open()
	# The `or _was_active` is the important half. A screen that goes away without
	# a redraw stays on the glass — this Control's last drawing is what is shown
	# until something replaces it — so a card screen whose state vanished was a
	# card screen that stayed up for ever, over a battle that had moved on. That
	# is what the player saw; the redraw on the way out is what clears it.
	if active or _was_active:
		queue_redraw()
	_was_active = active
	if active:
		# The pointer drives the hover, so the card under it is the card a click
		# would take.
		hover = card_open() and _card_at(get_local_mouse_position()) or -1
		hover_mount = fit_open() and _mount_at(get_local_mouse_position()) or -1

func card_open() -> bool:
	return battle != null and battle.sim.card_state(card_buf) > 0 and card_buf[0] != 0

func chest_open() -> bool:
	return battle != null and battle.sim.chest_state(chest_f, chest_i) > 0 and chest_i[0] != 0

# The mount picker. It can be up on its own — a level-up card handed the player
# a weapon — or over a chest that is still resolving, which is why it is asked
# about first everywhere a screen is chosen.
func fit_open() -> bool:
	return battle != null and battle.sim.fit_state(fit_buf) > 0 and fit_buf[0] != 0

# ── input ────────────────────────────────────────────────────────────────────

func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton and event.pressed and event.button_index == MOUSE_BUTTON_LEFT:
		if fit_open():
			var m := _mount_at(event.position)
			if m >= 0:
				battle.sim.fit_place(m)
				accept_event()
		elif card_open():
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
	# Zero refuses, on all three screens. With six mounts full every other answer
	# costs a gun, and the screens had no way out but to give one up.
	var refuse: bool = k == KEY_0 or k == KEY_KP_0 or k == KEY_ESCAPE
	if fit_open():
		# Six mounts, six keys. It used to be [1] [2] [3] [4] on the chest screen
		# while the fit had six mounts, so two of them could not be chosen at all
		# — by keyboard or by anything else, because nothing else was wired up.
		if k >= KEY_1 and k < KEY_1 + 6:
			battle.sim.fit_place(k - KEY_1)
			get_viewport().set_input_as_handled()
		elif refuse:
			battle.sim.decline()
			get_viewport().set_input_as_handled()
	elif card_open():
		# Three cards, three keys. A run offers a card every few seconds, so a
		# choice that needs aiming at costs more than it is worth.
		if k >= KEY_1 and k < KEY_1 + 3:
			battle.sim.card_choose(k - KEY_1)
			get_viewport().set_input_as_handled()
		elif refuse:
			battle.sim.decline()
			get_viewport().set_input_as_handled()
	elif chest_open():
		var choosing := chest_i[2] != 0
		if choosing and k >= KEY_1 and k < KEY_1 + 4:
			battle.sim.chest_confirm(k - KEY_1)
			get_viewport().set_input_as_handled()
		elif not choosing and (k == KEY_SPACE or k == KEY_ENTER):
			battle.sim.chest_confirm(0)
			get_viewport().set_input_as_handled()
		elif refuse:
			battle.sim.decline()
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
	if fit_open():
		_draw_install()
	elif card_open():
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
	_text_centred(cx, 124, "choose one — [0] refuses it", Color(0.66, 0.69, 0.75), 16)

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
	if shown_names.has(key):
		return shown_names[key]
	var name := battle.sim.card_name(i)
	# Cleared *before* the new entry goes in, and that order is the whole of it.
	# Clearing after wiped the entry that had just been stored, so the next line
	# read a key that was no longer there and threw — measured, two
	# `SCRIPT ERROR: Invalid access to property or key '3:0:10'` in one session,
	# from the card screen once it had asked for sixty-five different names.
	if shown_names.size() >= 64:
		shown_names.clear()
	shown_names[key] = name
	return name

# A "window does not have the keyboard" hint was here for one commit, and it is
# gone because it lied. HF_DBG_KEYS showed keys arriving with
# `DisplayServer.window_is_focused()` returning false — the same key, in the same
# handler, on the same frame — so on this compositor that call is not a fact
# about whether the game is receiving input, and a warning that fires when the
# keyboard is working is worse than no warning.

# ── the mount picker ─────────────────────────────────────────────────────────
#
# The third modal screen, and the one the other two hand off to: a weapon does
# not go where the game decides, it goes where the player puts it.
#
# That is not decoration. A fixed mount fires down the hull's own axis, a turret
# swings inside an arc and an omni mount picks its own targets, so *which* of
# the six mounts a gun lands on is half of what the gun does — and the player is
# the only one who knows what they are building. The screen it replaces was a
# line of text over the chest: "choose a slot — [1] [2] [3] [4]", with six
# mounts in the fit, no way to reach the last two, no way to see what was
# already installed, and no way to choose anything at all when the weapon came
# from a card instead of a chest. Choosing blind is not choosing.
#
# So the whole fit is on screen, and so is the hull: the panel on the left is
# the ship the player is flying, drawn from its own sprite, with the mounts its
# guns actually sit on. An empty mount is a real answer — the fit grows — and so
# is an occupied one, which is replaced. Both are said in words on the card, not
# left to be discovered.

const L := preload("res://scripts/hf_layout.gd")
const FIT_HEADER := L.HF_UI_FIT_HEADER
const FIT_STRIDE := L.HF_UI_FIT_STRIDE
# The card kind that says the picker is asking about an elemental mod rather than
# a weapon (hf_card_kind: 0 new weapon, 1 weapon up, 2 passive, 3 elemental mod).
const CARD_WEAPON_MOD := 3

const MOUNT_W := 330.0
const MOUNT_H := 186.0
const MOUNT_GAP := 20.0
const GRID_X := 516.0
const GRID_Y := 336.0

func _mount_rect(i: int) -> Rect2:
	var col := i % 3
	var row := i / 3
	return Rect2(GRID_X + float(col) * (MOUNT_W + MOUNT_GAP), GRID_Y + float(row) * (MOUNT_H + MOUNT_GAP),
			MOUNT_W, MOUNT_H)

func _mount_at(p: Vector2) -> int:
	var n := int(fit_buf[4])
	for i in n:
		if _mount_rect(i).has_point(p):
			return i
	return -1

# A weapon's name and designation, asked of the simulation and cached: the call
# crosses into C and the fit does not change while the screen is up.
func _weapon_name(id: int) -> String:
	var key := "n%d" % id
	if not shown_weapons.has(key):
		shown_weapons[key] = battle.sim.weapon_name(id)
		if shown_weapons.size() > 128:
			shown_weapons.clear()
	return shown_weapons[key]

func _weapon_desc(id: int) -> String:
	var key := "d%d" % id
	if not shown_weapons.has(key):
		shown_weapons[key] = battle.sim.weapon_desc(id)
		if shown_weapons.size() > 128:
			shown_weapons.clear()
	return shown_weapons[key]

func _draw_install() -> void:
	_backdrop(0.86)
	var cx := size.x * 0.5
	var pending := fit_buf[1]
	var n_mounts := int(fit_buf[4])
	var n_weapons := int(fit_buf[3])
	var accent := Color(fit_buf[5] / 255.0, fit_buf[6] / 255.0, fit_buf[7] / 255.0)
	# The same screen asks two questions — where does this gun go, and which gun
	# gets this mod — so the words, the icon and the last line of every mount card
	# come off which of the two is waiting.
	var mod := _pending_mod()

	if mod >= 0:
		_text_centred(cx, 84, "FIT ELEMENTAL MOD", Color(1.0, 0.69, 0.25), 40)
		_text_centred(cx, 114, "choose the gun that gets it — nothing is replaced, and each gun keeps its own",
				Color(0.66, 0.69, 0.75), 16)
	else:
		_text_centred(cx, 84, "INSTALL MODULE", Color(1.0, 0.69, 0.25), 40)
		_text_centred(cx, 114, "choose the mount the new weapon goes on — an occupied one is replaced",
				Color(0.66, 0.69, 0.75), 16)

	# What is being installed. Big, because it is the thing the player just won
	# and the thing every mount below is being compared against.
	var banner := Rect2(cx - 430.0, 142.0, 860.0, 158.0)
	draw_rect(banner, Color(0.045, 0.050, 0.068, 0.94), true)
	draw_rect(banner, Color(accent.r, accent.g, accent.b, 0.75), false, 2.0)
	draw_rect(Rect2(banner.position + Vector2(1, 1), Vector2(banner.size.x - 2, 4)), accent, true)
	ICONS.draw_module(self, Vector2(banner.position.x + 88.0, banner.position.y + 86.0), 96.0,
			CARD_WEAPON_MOD if mod >= 0 else 0, pending, accent, clampi(fit_buf[8], 0, 3))
	_text_left_fitted(Vector2(banner.position.x + 156.0, banner.position.y + 66.0),
			_mod_name(pending) if mod >= 0 else _weapon_name(pending), Color(0.95, 0.96, 0.99), 34, 640.0)
	_text_left_fitted(Vector2(banner.position.x + 156.0, banner.position.y + 100.0),
			_mod_desc(pending) if mod >= 0 else _weapon_desc(pending), Color(0.62, 0.65, 0.70), 18, 640.0)
	_text_left_fitted(Vector2(banner.position.x + 156.0, banner.position.y + 132.0),
			"a mod goes on one gun and stays there" if mod >= 0
					else "your fit holds %d of %d mounts" % [n_weapons, n_mounts],
			Color(0.55, 0.58, 0.64), 15, 640.0)

	_draw_hull_panel(Rect2(56.0, GRID_Y, 420.0, 392.0))

	for i in n_mounts:
		_draw_mount_card(i)

	_text_centred(cx, GRID_Y + 2.0 * (MOUNT_H + MOUNT_GAP) + 34.0,
			("[1]–[%d] or click a gun — [0] refuses the mod" % n_mounts) if mod >= 0
					else ("[1]–[%d] or click a mount — [0] refuses the weapon" % n_mounts),
			Color(0.55, 0.58, 0.64), 17)

# The elemental mod the picker is asking about, or -1 when it is asking about a
# weapon. The header carries which of the two it is: the screen is one screen.
func _pending_mod() -> int:
	if int(fit_buf[2]) != CARD_WEAPON_MOD:
		return -1
	return int(fit_buf[1])

# A mod's name and what it does, asked of the simulation and cached for the same
# reason a weapon's is: the call crosses into C.
func _mod_name(id: int) -> String:
	var key := "mn%d" % id
	if not shown_weapons.has(key):
		shown_weapons[key] = battle.sim.mod_name(id)
		if shown_weapons.size() > 128:
			shown_weapons.clear()
	return shown_weapons[key]

func _mod_desc(id: int) -> String:
	var key := "md%d" % id
	if not shown_weapons.has(key):
		shown_weapons[key] = battle.sim.mod_desc(id)
		if shown_weapons.size() > 128:
			shown_weapons.clear()
	return shown_weapons[key]

func _draw_hull_panel(r: Rect2) -> void:
	draw_rect(r, Color(0.030, 0.034, 0.046, 0.85), true)
	draw_rect(r, Color(0.16, 0.17, 0.21, 0.9), false, 1.0)
	_text_left_fitted(r.position + Vector2(18.0, 28.0), "YOUR HULL", Color(0.55, 0.58, 0.64), 15, r.size.x - 36.0)

	var ship := _player_ship()
	if ship.is_empty():
		_text_centred(r.position.x + r.size.x * 0.5, r.position.y + r.size.y * 0.5, "no hull to show",
				Color(0.45, 0.47, 0.52), 15)
		return
	var tex: Texture2D = battle.textures.get(ship["handle"])
	if tex == null:
		return
	var wpp: float = ship["wpp"]
	# Pixels per world unit, chosen so the longest side of the sprite fills most
	# of the panel: the hull is the map the mounts are drawn on, and a map with
	# the mounts off its edge is worse than no map.
	var span := Vector2(tex.get_width(), tex.get_height()) * wpp
	var k: float = minf((r.size.x - 96.0) / maxf(1.0, span.x), (r.size.y - 130.0) / maxf(1.0, span.y))
	var centre := r.position + Vector2(r.size.x * 0.5, r.size.y * 0.54)
	var size_px := span * k
	draw_texture_rect(tex, Rect2(centre - size_px * 0.5, size_px), false, Color(0.62, 0.64, 0.70, 1.0))

	var n := battle.sim.player_mounts(mount_buf)
	var chosen := hover_mount
	for i in n:
		var at := centre + Vector2(mount_buf[i * 2], mount_buf[i * 2 + 1]) * k
		var used := i < int(fit_buf[3])
		var hit := i == chosen
		var col := Color(1.0, 0.72, 0.28, 0.95) if hit else (Color(0.72, 0.86, 1.0, 0.75) if used
				else Color(0.42, 0.45, 0.50, 0.6))
		draw_circle(at, 7.0 if hit else 5.0, Color(col.r, col.g, col.b, 0.22))
		draw_arc(at, 7.0 if hit else 5.0, 0.0, TAU, 20, col, 1.6, true)
		if used:
			_text_centred(at.x, at.y - 10.0, "%d" % (i + 1), col, 13)

# One mount of the fit. Everything a player needs to choose between six rows:
# what is in it, how far it has been taken, and what happens if they pick it.
func _draw_mount_card(i: int) -> void:
	var r := _mount_rect(i)
	var b := FIT_HEADER + i * FIT_STRIDE
	var id := fit_buf[b + 0]
	var level := fit_buf[b + 2]
	var empty := id < 0
	var hot := hover_mount == i
	var col := Color(0.62, 0.65, 0.70)
	var accent := Color(0.45, 0.48, 0.54)
	if not empty:
		accent = Color(fit_buf[b + 4] / 255.0, fit_buf[b + 5] / 255.0, fit_buf[b + 6] / 255.0)
		col = RARITY[clampi(fit_buf[b + 7], 0, 3)]

	draw_rect(r, Color(0.038, 0.043, 0.058, 0.92 if hot else 0.82), true)
	draw_rect(r, Color(col.r, col.g, col.b, 1.0 if hot else 0.45), false, 2.0 if hot else 1.0)
	draw_rect(Rect2(r.position, Vector2(4.0, r.size.y)), accent, true)

	_text(r.position + Vector2(18.0, 34.0), "[%d]" % (i + 1), Color(0.72, 0.75, 0.80), 20)
	if empty:
		_text_left_fitted(r.position + Vector2(60.0, 34.0), "EMPTY MOUNT", Color(0.60, 0.63, 0.68), 22, r.size.x - 80.0)
		_text(r.position + Vector2(60.0, 62.0), "+1 to the fit", Color(0.45, 0.48, 0.54), 15)
		return

	ICONS.draw_module(self, Vector2(r.position.x + 74.0, r.position.y + 62.0), 56.0, 0, id, accent, 0)
	_text_left_fitted(r.position + Vector2(112.0, 58.0), _weapon_name(id), Color(0.93, 0.94, 0.97), 22,
			r.size.x - 128.0)
	_text_left_fitted(r.position + Vector2(112.0, 84.0), _weapon_desc(id), Color(0.62, 0.65, 0.70), 14,
			r.size.x - 128.0)

	var max_level := 8
	var pip_w := (r.size.x - 40.0) / float(max_level)
	for p in max_level:
		var pr := Rect2(r.position + Vector2(20.0 + float(p) * pip_w, 122.0), Vector2(pip_w - 4.0, 9.0))
		var filled := p < level
		draw_rect(pr, accent if filled else Color(0.16, 0.17, 0.21), true)
	_text(r.position + Vector2(20.0, 156.0), "LEVEL %d" % level, accent, 14)
	# With a mod waiting, the line that matters is not what picking this mount
	# costs but what the gun already carries: the whole question is which of two
	# guns should get the fourth level of incendiary.
	var mod := _pending_mod()
	if mod >= 0:
		var have := (int(fit_buf[b + 8]) >> (2 * mod)) & 3
		_text_left_fitted(r.position + Vector2(20.0, 176.0),
				("has %s %d/%d" % [_mod_name(mod), have, 3]) if have > 0 else ("no %s" % _mod_name(mod)),
				Color(0.72, 0.86, 1.0, 0.9), 14, r.size.x - 40.0)
	else:
		_text(r.position + Vector2(20.0, 176.0), "replaced", Color(1.0, 0.55, 0.42, 0.9), 14)

# The player's hull, from the snapshot: the sprite handle, how many world units a
# sprite pixel is worth, and how long the hull is. Nothing here invents a ship.
func _player_ship() -> Dictionary:
	var f: PackedFloat32Array = battle.floats
	var i: PackedInt32Array = battle.ints
	var n := int(f[HulkfallBattle.H_N_SHIPS])
	var ships_at := HulkfallBattle.SH_HEADER + HulkfallBattle.SH_CAMERA + HulkfallBattle.SH_STATS
	for s in n:
		var base := battle.i_ships + s * HulkfallBattle.SI_STRIDE
		if (i[base + HulkfallBattle.SI_FLAGS] & HulkfallBattle.SHIPF_PLAYER) == 0:
			continue
		var b := ships_at + s * HulkfallBattle.SH_SHIP
		return {
			"handle": i[base + HulkfallBattle.SI_SPRITE],
			"wpp": f[b + HulkfallBattle.SH_WORLD_PER_PX],
			"length": f[b + HulkfallBattle.SH_LENGTH],
		}
	return {}

# The reveal's clock, in the simulation's own units: an item locks at
# SPIN + i * ITEM_TIME. See the reveal in battle.c — the two have to agree, and
# they did not: the screen used 0.32 s a row against the simulation's 0.95.
const CHEST_SPIN := 0.62
const CHEST_ITEM := 0.95
# How far a reel travels before it locks, in items, and how many are drawn at
# once. The easing below ends exactly on REEL_STEPS, which is what makes the reel
# stop on the item that was rolled rather than near it.
const REEL_STEPS := 7
const REEL_VISIBLE := 4
const REEL_PITCH := 22.0

# The mount that already carries this weapon, or -1. Asked of the fit record the
# snapshot already provides, so the row cannot disagree with the ship.
func _owned_mount(id: int) -> int:
	if battle == null or battle.sim.fit_state(fit_buf) <= 0 or fit_buf[0] == 0:
		return -1
	for i in int(fit_buf[3]):
		if fit_buf[FIT_HEADER + i * FIT_STRIDE + 0] == id:
			return i
	return -1

# The reel a row shows before it locks: modules scrolling past, slowing down, and
# stopping on the one that was rolled.
#
# A closed form of the row's own clock — no accumulator and no RNG — so the same
# moment draws the same picture and a screenshot stays evidence. The item at the
# centre is `distance` steps short of the one that will lock, so at the end of
# the spin the centre slot *is* the rolled item.
func _draw_reel(r: Rect2, row_t: float, kind: int, won_id: int, col: Color) -> void:
	var k := clampf(row_t / CHEST_SPIN, 0.0, 1.0)
	if k <= 0.0:
		_text(r.position + Vector2(24, 30), "· · ·", Color(0.35, 0.37, 0.42), 20)
		return
	# Items still to travel, easing to zero: fast at first, slow at the lock.
	var left: float = float(REEL_STEPS) * pow(1.0 - k, 3.0)
	var whole: float = floor(left)
	var frac: float = left - whole
	var pool: int = ICONS.N_PASSIVES if kind == ICONS.CARD_PASSIVE else ICONS.N_WEAPONS
	var centre := r.position + Vector2(30.0, r.size.y * 0.5)
	for j in REEL_VISIBLE:
		var at := centre + Vector2(0.0, (frac + float(j)) * REEL_PITCH)
		if at.y > r.position.y + r.size.y - 6.0:
			break
		var id := (won_id - int(whole) - j + pool * 4) % pool
		var fade := clampf(1.0 - float(j) * 0.26 - frac * 0.20, 0.0, 1.0) * k
		ICONS.draw_module(self, at, ROW_ICON * 0.78, kind, id, Color(col.r, col.g, col.b, fade * 0.85), 0)

func _draw_chest() -> void:
	var cx := size.x * 0.5
	# The reveal is deliberately slow. The suspense is the reward; a chest that
	# resolved instantly would be a shopping list.
	#
	# The clock is the simulation's own, and it was not: the screen revealed one
	# row per 0.32 s while the simulation locked one item per 0.95 s, so the list
	# ran four rows ahead of the decision. A row was on screen and already paid
	# for before its own reel had started, which is the opposite of suspense.
	var t := chest_f[0]
	var flash := chest_f[1]
	var n := int(chest_i[4])
	var revealed := 0
	for i in n:
		if t >= float(i) * CHEST_ITEM + CHEST_SPIN:
			revealed += 1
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
			# Not "· · ·" any more: the row is a reel of modules scrolling past,
			# slowing down, and stopping on the one that was rolled.
			_draw_reel(r, t - float(i) * CHEST_ITEM, chest_i[b + 0], chest_i[b + 1], col)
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
		# An upgrade is a merge into something the ship already carries, so the row
		# says which mount it is going into and what it will be afterwards. The
		# chest pays one level; the player should not have to work out from the
		# name which of six mounts is about to get it.
		var merged := -1
		if kind == ICONS.CARD_WEAPON_UP:
			merged = _owned_mount(chest_i[b + 1])
		if merged >= 0:
			var lvl := int(fit_buf[FIT_HEADER + merged * FIT_STRIDE + 2])
			_text(r.position + Vector2(360, 32), "MERGES INTO [%d]   LV %d → %d"
					% [merged + 1, lvl, chest_i[b + 2]], Color(1.0, 0.72, 0.28), 13)
		else:
			_text(r.position + Vector2(430, 32), "%s  ·  %s" % [rarity_label, kind_label], col, 13)
		# A freshly locked-in row flares.
		if i == revealed - 1 and not done:
			draw_rect(r, Color(1.0, 1.0, 1.0, flash * 0.25), true)

	if choosing:
		# The picker is a screen of its own now and is drawn over this one; all
		# this says is why the chest has stopped.
		_text_centred(cx, top + n * row_h + 46, "waiting for a mount…", Color(1.0, 0.72, 0.28), 20)
	elif done:
		var pulse := 0.6 + 0.4 * absf(sin(_t * 2.2))
		_text_centred(cx, top + n * row_h + 46, "SPACE to continue",
				Color(1.0, 0.69, 0.25, pulse), 20)
