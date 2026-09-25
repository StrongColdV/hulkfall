# hud.gd — the interface.
#
# The original draws its HUD with the same polygon fan as the ships: amber
# plates, hairline borders, corner ticks. That look is worth keeping — it is the
# game's identity — so this reproduces it with Godot's 2D primitives rather than
# replacing it with default control nodes, which would look like a different
# game wearing the same rules.
#
# Everything here is read from the snapshot. The HUD never asks the simulation a
# question the renderer could answer from data it already has.
extends Control

const AMBER := Color(1.0, 0.69, 0.25)
const AMBER_DIM := Color(0.59, 0.38, 0.13)
const CYAN := Color(0.38, 0.88, 1.0)
const RED := Color(0.91, 0.28, 0.22)
const GREEN := Color(0.47, 0.90, 0.55)
const STEEL := Color(0.66, 0.69, 0.75)
const WHITE := Color(0.93, 0.94, 0.97)

var battle: Node2D
var font: Font

func _ready() -> void:
	font = ThemeDB.fallback_font
	mouse_filter = Control.MOUSE_FILTER_IGNORE

func refresh(_floats: PackedFloat32Array, _ints: PackedInt32Array) -> void:
	queue_redraw()

func _draw() -> void:
	if battle == null or not battle.running:
		return
	var f: PackedFloat32Array = battle.floats
	if f.size() < 16:
		return

	var st := HulkfallBattle.SH_HEADER + HulkfallBattle.SH_CAMERA
	var vw := size.x
	var vh := size.y

	_draw_ship_panel(f, st)
	if battle.show_info:
		_draw_ship_info(f, st)
	_draw_run_panel(f, st, vw)
	# The experience bar is only drawn in a run that has something to spend a
	# level on: it is a promise, and a run with the cards switched off has
	# nothing to promise. See HF_SS_CARDS.
	if f[st + HulkfallBattle.HF_SS_CARDS] > 0.5:
		_draw_xp_bar(f, st, vw, vh)
	_draw_banner(f, vw, vh)
	_draw_control_mode(vh)
	_draw_fps(vh)

	if int(f[HulkfallBattle.H_OUTCOME]) != 0:
		_draw_summary(f, st, vw, vh)

# ── the plate primitive ──────────────────────────────────────────────────────
#
# Translucent dark fill, amber hairline, and corner ticks. Straight from the
# original's hf_panel, because the shape is what makes the interface read as
# instrumentation rather than as a web form.
func _panel(r: Rect2, border: Color = AMBER, fill: Color = Color(0.03, 0.035, 0.05, 0.72)) -> void:
	draw_rect(r, fill, true)
	draw_rect(r, Color(border.r, border.g, border.b, 0.55), false, 1.0)
	var t := 9.0
	draw_line(r.position, r.position + Vector2(t, 0), border, 1.6)
	draw_line(r.position, r.position + Vector2(0, t), border, 1.6)
	draw_line(r.position + Vector2(r.size.x, 0), r.position + Vector2(r.size.x - t, 0), border, 1.6)
	draw_line(r.position + Vector2(r.size.x, 0), r.position + Vector2(r.size.x, t), border, 1.6)
	draw_line(r.position + Vector2(0, r.size.y), r.position + Vector2(t, r.size.y), border, 1.6)
	draw_line(r.position + Vector2(0, r.size.y), r.position + Vector2(0, r.size.y - t), border, 1.6)
	draw_line(r.position + r.size, r.position + r.size - Vector2(t, 0), border, 1.6)
	draw_line(r.position + r.size, r.position + r.size - Vector2(0, t), border, 1.6)

# Who is flying the ship.
#
# It is on the screen because the handover is otherwise invisible. A player
# pressing keys at a hull that ignores them cannot tell whether the game did not
# hear the keys or heard them and chose otherwise, and neither could anyone
# reading a bug report about it. Two words turn that into a fact.
# The frame rate, while somebody is playing, and never in a screenshot.
#
# The C renderer has shown this for a long time; this one did not, and the sky
# just became three to four times as expensive per pixel without anybody
# measuring the fragment cost — so "it feels slow" would have been a report with
# no number in it. The gate is `shot_path`, because a screenshot is evidence and
# a frame rate is not reproducible: with a shot pending this draws nothing, which
# is what keeps `verify.sh` byte-identical.
func _draw_fps(vh: float) -> void:
	if battle.shot_path != "":
		return
	var fps := Engine.get_frames_per_second()
	# Amber below 50, red below 30. The simulation is a fixed 60 Hz and the
	# display is uncapped, so 60 is the number to want and anything under it is
	# the renderer rather than the game.
	var col := GREEN if fps >= 50 else (AMBER if fps >= 30 else RED)
	_text(Vector2(14.0, vh - 26.0), "FPS %d" % fps, col)

func _draw_control_mode(vh: float) -> void:
	var manual: bool = battle.get("manual")
	_text(Vector2(24.0, vh - 16.0), "MANUAL" if manual else "AUTO",
			Color(0.45, 1.0, 0.68) if manual else Color(1.0, 0.70, 0.32), 16)

func _bar(r: Rect2, frac: float, fill: Color, back: Color = Color(0.10, 0.11, 0.14, 0.85)) -> void:
	draw_rect(r, back, true)
	var w := r.size.x * clampf(frac, 0.0, 1.0)
	if w > 0.0:
		draw_rect(Rect2(r.position, Vector2(w, r.size.y)), fill, true)
		# A brighter top edge, so a nearly empty bar is still readable.
		draw_rect(Rect2(r.position, Vector2(w, 1.0)), Color(fill.r, fill.g, fill.b, 1.0).lightened(0.35), true)
	draw_rect(r, Color(0.0, 0.0, 0.0, 0.5), false, 1.0)

# Every readout is drawn twice, once as a dark copy a pixel down and right.
#
# The interface sits over a fight: engine plumes, explosion light and a nebula
# that is bright in places, and a single bright glyph over a bright plume is a
# glyph that is not there. It was measured the hard way — the bar labels were
# legible in every frame that was checked and unreadable in the one the player
# was looking at. One extra draw per string is the cheapest fix in the file, and
# it costs nothing when the sky behind it is dark.
const SHADOW := Color(0.0, 0.0, 0.0, 0.55)

func _text(pos: Vector2, s: String, col: Color, size: int = 14) -> void:
	draw_string(font, pos + Vector2(1.0, 1.0), s, HORIZONTAL_ALIGNMENT_LEFT, -1, size, SHADOW)
	draw_string(font, pos, s, HORIZONTAL_ALIGNMENT_LEFT, -1, size, col)

func _text_right(pos: Vector2, s: String, col: Color, size: int = 14) -> void:
	draw_string(font, pos + Vector2(1.0, 1.0), s, HORIZONTAL_ALIGNMENT_RIGHT, -1, size, SHADOW)
	draw_string(font, pos, s, HORIZONTAL_ALIGNMENT_RIGHT, -1, size, col)

# ── panels ───────────────────────────────────────────────────────────────────

func _draw_ship_panel(f: PackedFloat32Array, st: int) -> void:
	var r := Rect2(24, 24, 336, 104)
	_panel(r)

	var hull := f[st + 0]
	var shield := f[st + 1]
	var state := int(f[st + 2])
	var armor := f[st + 3]

	_text(r.position + Vector2(14, 24), "HULL", AMBER_DIM, 12)
	# Hull colour is not decoration: below a third it goes red, because that is
	# the point at which the next hit starts taking modules off.
	var hull_col := GREEN
	if hull < 0.34:
		hull_col = RED
	elif hull < 0.66:
		hull_col = AMBER
	_bar(Rect2(r.position + Vector2(14, 30), Vector2(240, 13)), hull, hull_col)
	_text(r.position + Vector2(262, 42), "%d%%" % int(hull * 100.0), hull_col, 13)

	_text(r.position + Vector2(14, 62), "SHIELD", AMBER_DIM, 12)
	var shield_col := CYAN
	var shield_label := "%d%%" % int(shield * 100.0)
	match state:
		1: shield_col = CYAN.lightened(0.35)
		2:
			shield_col = RED
			shield_label = "DOWN"
		3:
			shield_col = CYAN.darkened(0.3)
			shield_label = "RISING"
	_bar(Rect2(r.position + Vector2(14, 68), Vector2(240, 13)), shield, shield_col)
	_text(r.position + Vector2(262, 80), shield_label, shield_col, 13)

	# Armour is a thin strip: it never refills, so it does not deserve a bar of
	# its own weight.
	_bar(Rect2(r.position + Vector2(14, 88), Vector2(308, 5)), armor, STEEL)

# The ship's numbers, on a key.
#
# StarSector answers "how much of me is left" with a small panel of figures
# rather than a bar, and a bar is genuinely not enough here: a hull built out of
# modules loses them one at a time, so 70% of the *points* and 70% of the
# *modules* are two different states of the same ship, and only one of them tells
# you whether the next hit takes a gun off. The panel shows both, in numbers and
# in percent, next to the bars it belongs to.
#
# Toggled with I. Everything here comes from the snapshot: the pools are the
# player's own, summed over the living modules at the C end.
func _draw_ship_info(f: PackedFloat32Array, st: int) -> void:
	var r := Rect2(24, 140, 336, 118)
	_panel(r, STEEL, Color(0.03, 0.035, 0.05, 0.86))

	var hull := f[st + 0]
	var shield := f[st + 1]
	var armor := f[st + 3]
	var hp := f[st + HulkfallBattle.HF_SS_HULL_HP]
	var hp_max := f[st + HulkfallBattle.HF_SS_HULL_HP_MAX]
	var sh := f[st + HulkfallBattle.HF_SS_SHIELD_HP]
	var sh_max := f[st + HulkfallBattle.HF_SS_SHIELD_HP_MAX]

	_text(r.position + Vector2(14, 22), "SHIP", AMBER_DIM, 12)

	_text(r.position + Vector2(14, 46), "HULL", STEEL, 13)
	_text_right(r.position + Vector2(r.size.x - 14, 46),
			"%d / %d" % [int(hp), int(hp_max)], WHITE, 13)
	_text_right(r.position + Vector2(r.size.x - 14, 66),
			"%d%%" % int(hull * 100.0), AMBER_DIM, 12)

	_text(r.position + Vector2(14, 88), "SHIELD", STEEL, 13)
	_text_right(r.position + Vector2(r.size.x - 14, 88),
			"%d / %d" % [int(sh), int(sh_max)], WHITE, 13)
	_text_right(r.position + Vector2(r.size.x - 14, 108),
			"%d%%" % int(shield * 100.0), AMBER_DIM, 12)

	# Armour has no pool to divide: it is plating, and what is left of it is a
	# fraction by construction.
	_text(r.position + Vector2(150, 46), "ARMOUR", STEEL, 13)
	_text_right(r.position + Vector2(226, 46), "%d%%" % int(armor * 100.0), WHITE, 13)

func _draw_run_panel(f: PackedFloat32Array, st: int, vw: float) -> void:
	var r := Rect2(vw - 300, 24, 276, 104)
	_panel(r)

	var t := f[HulkfallBattle.CAM + HulkfallBattle.C_RUN_TIME]
	var mins := int(t) / 60
	var secs := int(t) % 60
	_text_right(r.position + Vector2(r.size.x - 14, 44), "%02d:%02d" % [mins, secs], AMBER, 30)

	_text(r.position + Vector2(14, 26), "LEVEL %d" % (int(f[HulkfallBattle.H_LEVEL]) + 1), AMBER_DIM, 12)
	var names: Array[String] = ["THE SCAVENGERS", "THE FAITHFUL", "WHAT GREW IN THE DARK"]
	var idx: int = clampi(int(f[HulkfallBattle.H_LEVEL]), 0, names.size() - 1)
	_text(r.position + Vector2(14, 66), names[idx], WHITE, 15)
	var sub := "salvage  %d" % int(f[st + 6])
	_text(r.position + Vector2(14, 88), sub, STEEL, 13)

	# Boss progress: how many of the run's bosses are dead. A roguelite run has
	# a shape, and the player should be able to see where they are in it.
	var bosses := int(f[st + 9])
	if int(f[HulkfallBattle.H_BOSS_ALIVE]) >= 0:
		_text(r.position + Vector2(r.size.x - 14, 66), "BOSS", RED, 13)
	elif bosses > 0:
		_text(r.position + Vector2(r.size.x - 14, 66), "BOSSES %d" % bosses, AMBER_DIM, 13)

func _draw_xp_bar(f: PackedFloat32Array, st: int, vw: float, vh: float) -> void:
	var w := 560.0
	var r := Rect2((vw - w) * 0.5, vh - 54, w, 16)
	_panel(r, AMBER, Color(0.03, 0.035, 0.05, 0.6))
	var xp := f[st + 5]
	_bar(Rect2(r.position + Vector2(2, 2), Vector2(r.size.x - 4, r.size.y - 4)), xp, AMBER)
	_text(Vector2(r.position.x, r.position.y - 6), "LV %d" % int(f[st + 4]), AMBER, 13)
	_text_right(Vector2(r.position.x + r.size.x, r.position.y - 6), "%d%%" % int(xp * 100.0), AMBER_DIM, 13)

	# Pending level-ups, when the run is not interactive, are resolved for the
	# player; showing them still tells them the build is compounding.
	var pend := int(f[st + 13])
	if pend > 0:
		_text(Vector2(r.position.x + r.size.x + 16, r.position.y + 13), "+%d" % pend, GREEN, 15)

func _draw_banner(f: PackedFloat32Array, vw: float, vh: float) -> void:
	var b := f[HulkfallBattle.CAM + HulkfallBattle.C_BANNER]
	if b <= 0.01:
		return
	var names: Array[String] = ["LEVEL 1 — THE SCAVENGERS", "LEVEL 2 — THE FAITHFUL",
			"LEVEL 3 — WHAT GREW IN THE DARK"]
	var subs: Array[String] = ["pirate raiders and tri raiders", "hegemony line and ludd converts",
			"something alive, and it has been waiting"]
	var idx: int = clampi(int(f[HulkfallBattle.H_LEVEL]), 0, names.size() - 1)
	var a := clampf(b, 0.0, 1.0)

	var cy := vh * 0.30
	_text(Vector2(vw * 0.5 - 260, cy), names[idx], Color(AMBER.r, AMBER.g, AMBER.b, a), 34)
	_text(Vector2(vw * 0.5 - 260, cy + 30), subs[idx], Color(STEEL.r, STEEL.g, STEEL.b, a * 0.85), 16)
	var line_w := 520.0 * a
	draw_line(Vector2(vw * 0.5 - line_w * 0.5, cy + 46), Vector2(vw * 0.5 + line_w * 0.5, cy + 46),
			Color(AMBER.r, AMBER.g, AMBER.b, a * 0.5), 1.0)

	# Growth: every boss killed makes the player's hull one class larger. It is
	# the run's only permanent reward, so it gets its own line.
	if f[HulkfallBattle.H_GROWTH] > 0.0 and f[HulkfallBattle.H_GROWTH] < 4.0:
		var classes: Array[String] = ["FIGHTER", "FRIGATE", "DESTROYER", "CRUISER", "CAPITAL"]
		var cls: String = classes[clampi(int(f[HulkfallBattle.H_GROWTH]), 0, classes.size() - 1)]
		_text(Vector2(vw * 0.5 - 200, cy + 84), "HULL UPGRADED — %s" % cls, Color(GREEN.r, GREEN.g, GREEN.b, a), 22)

func _draw_summary(f: PackedFloat32Array, st: int, vw: float, vh: float) -> void:
	var won := int(f[HulkfallBattle.H_OUTCOME]) == 2
	var r := Rect2(vw * 0.5 - 300, vh * 0.5 - 150, 600, 300)
	_panel(r, AMBER if won else RED)
	var title := "RUN COMPLETE" if won else "HULL LOST"
	_text(Vector2(r.position.x + 30, r.position.y + 62), title, AMBER if won else RED, 40)

	# Salvage is what the run earned, not what it killed. The line read
	# HF_SS_KILLS until now, so a run worth 979 scrap and a run worth the floor
	# of 25 both printed a number and neither printed the bank.
	var salvage := "—"
	if battle != null and int(battle.banked_scrap) >= 0:
		salvage = "%d" % int(battle.banked_scrap)
	var lines := [
		"survived      %02d:%02d" % [int(f[st + 10]) / 60, int(f[st + 10]) % 60],
		"kills         %d" % int(f[st + 6]),
		"salvage       %s" % salvage,
		"modules lost  %d" % int(f[st + 7]),
		"pieces cut    %d" % int(f[st + 8]),
		"bosses        %d" % int(f[st + 9]),
		"level         %d" % int(f[st + 4]),
	]
	for k in lines.size():
		_text(Vector2(r.position.x + 30, r.position.y + 104 + k * 26), lines[k], STEEL, 17)
