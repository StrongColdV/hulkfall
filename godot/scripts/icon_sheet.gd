# icon_sheet.gd — a development preview of every module icon.
#
# Not part of the game: it exists so the whole icon set can be looked at in one
# frame instead of one card at a time. `./run.sh -- --icons shots/icons.png`
# builds it, screenshots it and quits.
#
# The labels and colours below are a *preview* copy of the tables in
# `src/game/weapons.c` and `src/game/progress.c`, kept here so the sheet can be
# drawn without a run in progress. They are not what the game draws: a real card
# gets its id, colour and rarity from the snapshot, through the bridge. Treat
# this file as a contact sheet, and the card screenshots as the evidence.
extends Control

const ICONS := preload("res://scripts/card_icons.gd")

const SHORT := [
	"AC", "RG", "HE", "MSL", "PD", "BEM", "FLK", "PLS", "ION", "ARC", "MNE", "DRN",
	"GAT", "LNC", "SGE", "POD", "INT", "CUT", "STM", "SUN", "DIS", "TSC", "MNF", "HVE",
]
const RGB := [
	[255, 226, 150], [190, 226, 255], [255, 170, 90], [255, 208, 170],
	[150, 240, 255], [255, 140, 90], [255, 200, 140], [220, 150, 255],
	[140, 190, 255], [180, 220, 255], [255, 170, 110], [200, 255, 210],
	[255, 238, 170], [214, 240, 255], [255, 186, 96], [255, 216, 180],
	[170, 250, 255], [255, 160, 110], [255, 214, 160], [255, 190, 120],
	[160, 210, 255], [200, 220, 255], [255, 190, 130], [210, 255, 220],
]
const PASSIVE_SHORT := ["BULK", "THR", "FLUX", "TGT", "SAL", "SHD", "ARM", "HRD", "LCK"]
const PASSIVE_RGB := [
	[196, 150, 96], [150, 200, 255], [255, 190, 90], [255, 130, 110], [150, 235, 180],
	[120, 220, 255], [210, 180, 120], [200, 200, 210], [235, 210, 120],
]

const COLS := 7
const CELL_W := 224.0
const CELL_H := 172.0
const ORIGIN := Vector2(16, 14)
const ICON := 132.0

func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_preset(Control.PRESET_FULL_RECT)

func _draw() -> void:
	draw_rect(Rect2(Vector2.ZERO, size), Color(0.02, 0.024, 0.033), true)
	var font := ThemeDB.fallback_font
	for i in SHORT.size():
		var kind := ICONS.CARD_WEAPON_NEW if i < 12 else ICONS.CARD_WEAPON_UP
		var rarity := 0
		if i >= 12:
			rarity = 3
		_cell(font, i, kind, i, SHORT[i], RGB[i], rarity)
	for i in PASSIVE_SHORT.size():
		_cell(font, 24 + i, ICONS.CARD_PASSIVE, i, PASSIVE_SHORT[i], PASSIVE_RGB[i], 0)

func _cell(font: Font, slot: int, kind: int, id: int, label: String, rgb: Array, rarity: int) -> void:
	var col := Vector2(ORIGIN.x + float(slot % COLS) * CELL_W, ORIGIN.y + float(slot / COLS) * CELL_H)
	var accent := Color(rgb[0] / 255.0, rgb[1] / 255.0, rgb[2] / 255.0)
	ICONS.draw_module(self, col + Vector2(CELL_W * 0.5, 74.0), ICON, kind, id, accent, rarity)
	var tag := "%s  #%d" % [label, id]
	var w := font.get_string_size(tag, HORIZONTAL_ALIGNMENT_LEFT, -1, 15).x
	draw_string(font, col + Vector2((CELL_W - w) * 0.5, 166.0), tag, HORIZONTAL_ALIGNMENT_LEFT, -1, 15,
			Color(0.72, 0.75, 0.80))
