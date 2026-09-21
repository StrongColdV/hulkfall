# shield_sheet.gd — the shield bubble's states, side by side.
#
# A development view, like the icon sheet: `./run.sh -- --shields shots/shield-states.png`.
#
# It exists because the thing to judge about a shield is not one frame of it but
# whether the states can be told apart from each other — and four screenshots
# taken at four moments in a fight are not a comparison, they are four pictures.
# Here the same `HfShieldFx.draw_bubble` the game calls is drawn eight times
# with posed values, plus the health ramp, so "cyan through amber to red" can be
# checked as a ramp rather than believed.
#
# The values are poses, not captures: `--pose <state>` does the same thing in a
# live fight, with the world around it. This sheet is the chart; those are the
# evidence.
extends Control

const SHIELD := preload("res://scripts/shield_fx.gd")

# The radial brush the world layer draws soft glows with, handed over by the
# battle node so the bubble here is drawn with the same falloff it uses.
var soft: Texture2D

const PANEL_W := 176.0
const BUBBLE_R := 52.0
const ROW_Y := 300.0

# Each case: label, and the pose — frac, state, break, hit, then ripples as
# {lx, ly, age, power}.
const CASES := [
	["UP · 100%", 1.0, 0, 0.0, 0.0, []],
	["UP · 62%", 0.62, 0, 0.0, 0.0, []],
	["HIT · 62%", 0.62, 1, 0.0, 0.9, [[-0.95, -0.30, 0.18, 0.9]]],
	["RIPPLES · 88%", 0.88, 0, 0.0, 0.0,
			[[-0.90, -0.40, 0.10, 1.0], [0.80, -0.60, 0.45, 0.8], [0.20, 1.00, 0.75, 0.5]]],
	["LOW · 26%", 0.26, 0, 0.0, 0.0, [[0.40, -0.90, 0.30, 0.6]]],
	["CRITICAL · 9%", 0.09, 1, 0.0, 0.9, [[-0.60, -0.80, 0.12, 0.8]]],
	["BREAK", 0.0, 2, 0.8, 0.0, []],
	["BROKEN", 0.0, 2, 0.0, 0.0, []],
	["RISING · 34%", 0.34, 3, 0.0, 0.0, []],
]

func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_preset(Control.PRESET_FULL_RECT)

func _draw() -> void:
	var font := ThemeDB.fallback_font
	draw_rect(Rect2(Vector2.ZERO, size), Color(0.02, 0.024, 0.033), true)
	# A dark field with stars, so the additive glow is judged against something
	# like the sky it will be drawn over rather than against flat black.
	for i in 260:
		var p := Vector2(fmod(float(i) * 97.13, size.x), fmod(float(i) * 41.77, size.y * 0.75))
		draw_circle(p, 1.0, Color(0.5, 0.55, 0.7, 0.25))

	draw_string(font, Vector2(24, 46), "SHIELD BUBBLE — STATES", HORIZONTAL_ALIGNMENT_LEFT, -1, 30,
			Color(1.0, 0.69, 0.25))
	draw_string(font, Vector2(24, 74),
			"drawn by scripts/shield_fx.gd, the same function the live bubble uses; values posed, not captured",
			HORIZONTAL_ALIGNMENT_LEFT, -1, 15, Color(0.66, 0.69, 0.75))

	for i in CASES.size():
		_case(font, i, CASES[i])

	_ramp(font)

func _case(font: Font, i: int, case: Array) -> void:
	var cx := PANEL_W * 0.5 + float(i) * PANEL_W
	var centre := Vector2(cx, ROW_Y)
	draw_rect(Rect2(cx - PANEL_W * 0.5 + 6, ROW_Y - 150, PANEL_W - 12, 300), Color(0.03, 0.035, 0.05, 0.75), true)
	_hull(centre)
	var rip := _ripples(case[5])
	SHIELD.draw_bubble(self, soft, centre, BUBBLE_R, 0.0, case[1], case[2], case[4], case[3], rip, 0, 1.6)
	var label: String = case[0]
	var w := font.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, 17).x
	draw_string(font, Vector2(cx - w * 0.5, ROW_Y + 118), label, HORIZONTAL_ALIGNMENT_LEFT, -1, 17,
			Color(0.90, 0.92, 0.96))
	var detail := "%d%%  ·  %s" % [int(round(case[1] * 100.0)), _state_name(case[2])]
	var dw := font.get_string_size(detail, HORIZONTAL_ALIGNMENT_LEFT, -1, 12).x
	draw_string(font, Vector2(cx - dw * 0.5, ROW_Y + 138), detail, HORIZONTAL_ALIGNMENT_LEFT, -1, 12,
			Color(0.55, 0.58, 0.64))

# A hull silhouette under the bubble, so the bubble's size relative to the thing
# it is wrapped around is part of the picture.
func _hull(centre: Vector2) -> void:
	draw_colored_polygon(PackedVector2Array([
		centre + Vector2(0, -34), centre + Vector2(15, 6), centre + Vector2(26, 24),
		centre + Vector2(9, 20), centre + Vector2(0, 30), centre + Vector2(-9, 20),
		centre + Vector2(-26, 24), centre + Vector2(-15, 6),
	]), Color(0.30, 0.33, 0.38))
	draw_polyline(PackedVector2Array([
		centre + Vector2(0, -34), centre + Vector2(15, 6), centre + Vector2(26, 24),
		centre + Vector2(9, 20), centre + Vector2(0, 30), centre + Vector2(-9, 20),
		centre + Vector2(-26, 24), centre + Vector2(-15, 6), centre + Vector2(0, -34),
	]), Color(0.55, 0.60, 0.68), 1.2, true)

func _ripples(list: Array) -> PackedFloat32Array:
	# Four records always: the stride is fixed in the snapshot, so it is fixed
	# here too, and an unused one is faded rather than absent.
	var out := PackedFloat32Array()
	out.resize(SHIELD.RIPPLE_STRIDE * 4)
	for i in 4:
		var o := i * SHIELD.RIPPLE_STRIDE
		if i < list.size():
			out[o + SHIELD.RIPPLE_LX] = list[i][0]
			out[o + SHIELD.RIPPLE_LY] = list[i][1]
			out[o + SHIELD.RIPPLE_AGE] = list[i][2]
			out[o + SHIELD.RIPPLE_POWER] = list[i][3]
		else:
			out[o + SHIELD.RIPPLE_AGE] = 1.0
	return out

func _state_name(state: int) -> String:
	match state:
		0: return "HF_SHIELD_UP"
		1: return "HF_SHIELD_STRESSED"
		2: return "HF_SHIELD_BROKEN"
		3: return "HF_SHIELD_RISING"
	return "?"

# The health ramp on its own, with no hull and no ripple in the way: the claim
# is that the bubble's hue alone reads as shield health, and this is the hue.
func _ramp(font: Font) -> void:
	var y := ROW_Y + 230.0
	draw_string(font, Vector2(24, y - 22), "CHARGE → COLOUR", HORIZONTAL_ALIGNMENT_LEFT, -1, 17,
			Color(0.90, 0.92, 0.96))
	var steps := 11
	var w := (size.x - 48.0) / float(steps)
	for i in steps:
		var frac := 1.0 - float(i) / float(steps - 1)
		var col := SHIELD.colour(frac, SHIELD.UP)
		var r := Rect2(24.0 + float(i) * w, y, w - 6.0, 54.0)
		draw_rect(r, col, true)
		draw_rect(r, col, false, 1.5)
		var label := "%d%%" % int(round(frac * 100.0))
		var lw := font.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, 14).x
		draw_string(font, Vector2(r.position.x + (r.size.x - lw) * 0.5, y + 78), label,
				HORIZONTAL_ALIGNMENT_LEFT, -1, 14, Color(0.78, 0.81, 0.86))
