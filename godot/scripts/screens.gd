# screens.gd — the moment the run stops and asks something.
#
# There is one such screen left: the mount picker, which is where a weapon goes
# when the player is the one deciding. It used to be the third of three — a
# level-up card and a chest reveal came first, and between them they were the
# whole progression system — and those two are gone, so what is here is that
# screen and the mechanic kept in reserve behind it.
#
# The screen is driven entirely by the simulation. This script asks what is on
# offer and reports a choice back; it never decides anything. It also turns the
# run's own resolution off (set_interactive) — otherwise the simulation would
# answer its own picker from its seeded stream, which is exactly what makes a
# headless run reproducible and exactly what must not happen in a window.
extends Control

const ICONS := preload("res://scripts/card_icons.gd")

const RARITY := [
	Color(0.62, 0.65, 0.70), # common — steel
	Color(0.35, 0.85, 0.45), # uncommon — green
	Color(0.36, 0.72, 1.00), # rare — blue
	Color(1.00, 0.72, 0.28), # the good one — amber
]
var battle: HulkfallBattle
var font: Font

# The fit, and the player's own gun mounts. Both sizes come from the simulation
# through ui_caps, so a mount added to a hull cannot leave a buffer here one short
# of it.
var fit_buf := PackedInt32Array()
var mount_buf := PackedFloat32Array()
var caps := PackedInt32Array()

# The mount under the pointer on the install screen, or -1. Hover is the only
# feedback a mouse needs on a screen where every option is always takeable.
var hover_mount := -1
# Whether a modal was up last frame, so the frame it closes on is redrawn empty.
var _was_active := false
var shown_names := {}
var shown_weapons := {}

func _ready() -> void:
	font = ThemeDB.fallback_font
	mouse_filter = Control.MOUSE_FILTER_PASS
	set_anchors_preset(Control.PRESET_FULL_RECT)
	caps.resize(2)

func bind(b: HulkfallBattle, interactive: bool) -> void:
	battle = b
	# Ask the simulation how big its own interface buffers are, rather than
	# repeating the numbers here where they could drift.
	if battle.sim.ui_caps(caps) == 2:
		fit_buf.resize(caps[0])
		mount_buf.resize(caps[1])
	# A screenshot run stays non-interactive unless it specifically asked to be
	# held on a screen. That is what keeps a frame comparable with the C
	# binary's: the run still answers its own picker from the seeded stream, so
	# the same seed reaches the same world state. A played game does the
	# opposite, and the player answers it.
	battle.sim.set_interactive(interactive)

func _process(delta: float) -> void:
	if battle == null:
		return
	var active := fit_open()
	# The `or _was_active` is the important half. A screen that goes away without
	# a redraw stays on the glass — this Control's last drawing is what is shown
	# until something replaces it — so a screen whose state vanished stayed up
	# for ever, over a battle that had moved on. That is what the player saw; the
	# redraw on the way out is what clears it.
	if active or _was_active:
		queue_redraw()
	_was_active = active
	if active:
		# The pointer drives the hover, so the mount under it is the mount a
		# click would take.
		hover_mount = fit_open() and _mount_at(get_local_mouse_position()) or -1

# The mount picker. Nothing opens it in a real run at the moment — see the note
# above hf_battle_offer_weapon on the C side — so this asks about a mechanic in
# reserve rather than about a screen the game shows.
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

func _unhandled_input(event: InputEvent) -> void:
	if not (event is InputEventKey) or not event.pressed or event.echo:
		return
	var k: int = event.keycode
	# Zero refuses. With every mount full the only other answer costs a gun, and
	# the screen had no way out but to give one up.
	var refuse: bool = k == KEY_0 or k == KEY_KP_0 or k == KEY_ESCAPE
	if not fit_open():
		return
	# Six mounts, six keys. It used to be [1] [2] [3] [4] on the chest screen
	# while the fit had six mounts, so two of them could not be chosen at all —
	# by keyboard or by anything else, because nothing else was wired up.
	if k >= KEY_1 and k < KEY_1 + 6:
		battle.sim.fit_place(k - KEY_1)
		get_viewport().set_input_as_handled()
	elif refuse:
		battle.sim.decline()
		get_viewport().set_input_as_handled()

# ── geometry ─────────────────────────────────────────────────────────────────

# ── drawing ──────────────────────────────────────────────────────────────────

func _draw() -> void:
	if battle == null:
		return
	if fit_open():
		_draw_install()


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

# A "window does not have the keyboard" hint was here for one commit, and it is
# gone because it lied. HF_DBG_KEYS showed keys arriving with
# `DisplayServer.window_is_focused()` returning false — the same key, in the same
# handler, on the same frame — so on this compositor that call is not a fact
# about whether the game is receiving input, and a warning that fires when the
# keyboard is working is worse than no warning.

# ── the mount picker ─────────────────────────────────────────────────────────
#
# The one modal screen left, and the whole of what it does: a weapon does not go
# where the game decides, it goes where the player puts it.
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
# What is waiting, in the simulation's own terms (hf_offer_kind): a whole weapon,
# or an elemental mod that needs a gun. The screen asks two questions, and this is
# the one bit that says which.
const OFFER_MOD := 1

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
			OFFER_MOD if mod >= 0 else 0, pending, accent, clampi(fit_buf[8], 0, 3))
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
	if int(fit_buf[2]) != OFFER_MOD:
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
