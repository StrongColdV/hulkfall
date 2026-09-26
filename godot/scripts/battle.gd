# battle.gd — drives the simulation and draws the world.
#
# The split of responsibility is the whole architecture of this port:
#
#   C (via HulkfallSim)   owns the truth — positions, damage, spawning, balance.
#   This script           owns everything the player sees and touches.
#
# Nothing here decides anything about the game. It asks the simulation for a
# flat description of the scene once per tick, and draws it. That is what keeps
# the port honest: the 224 self-tests in the C tree still test the game, and a
# rendering bug cannot quietly become a gameplay bug.
#
# The snapshot is read straight out of two packed arrays by index, with no
# intermediate objects. Building a Dictionary per ship per frame would be
# simpler to read and would allocate thousands of times a second; at 60 Hz with
# a few hundred entities that is the difference between a frame budget and a
# frame problem. The section layout is documented in ext/hf_bridge.h and the
# constants below mirror it exactly.
class_name HulkfallBattle
extends Node2D

# The snapshot layout, re-exported from the generated HfLayout.
# Values live in C (ext/hf_bridge.h); scripts/hf_layout.gd is generated from it;
# these aliases keep the short names this file reads better with. A name that
# disagrees with C is now a parse error rather than a silently wrong offset.
const L := preload("res://scripts/hf_layout.gd")
# The shield's field is built from the hull's own outline, so something has to
# turn a baked sprite into one. That lives with the drawing (shield_fx.gd) and
# is called from here, because this is the one place a sprite's pixels are
# already in hand: `_touch_sprite` unpacks them, and reading them back off the
# GPU afterwards would be a stall in exchange for nothing.
const SHIELD := preload("res://scripts/shield_fx.gd")
const HF_TICK_HZ := L.HF_TICK_HZ
const HF_TICK_DT := L.HF_TICK_DT
const SNAP_VERSION := L.HF_SNAP_VERSION
const SH_HEADER := L.HF_SNAP_HEADER
const SH_CAMERA := L.HF_SNAP_CAMERA
const SH_STATS := L.HF_SNAP_STATS
const SH_SHIP := L.HF_SNAP_SHIP
const SH_SHOT := L.HF_SNAP_SHOT
const SH_FX := L.HF_SNAP_FX
const SH_DEBRIS := L.HF_SNAP_DEBRIS
const SH_SHOCK := L.HF_SNAP_SHOCK
const SH_SHOTFX := L.HF_SNAP_SHOTFX
const SH_DRONE := L.HF_SNAP_DRONE
const SH_LOOT := L.HF_SNAP_LOOT
const H_N_SHIPS := L.HF_SH_N_SHIPS
const H_N_SHOTS := L.HF_SH_N_SHOTS
const H_N_FX := L.HF_SH_N_FX
const H_N_DEBRIS := L.HF_SH_N_DEBRIS
const H_N_SHOCKS := L.HF_SH_N_SHOCKS
const H_N_SHOTFX := L.HF_SH_N_SHOTFX
const H_N_DRONES := L.HF_SH_N_DRONES
const H_N_LOOT := L.HF_SH_N_LOOT
const H_OUTCOME := L.HF_SH_OUTCOME
const H_PAUSED := L.HF_SH_PAUSED
const H_LEVEL := L.HF_SH_LEVEL
const H_GROWTH := L.HF_SH_GROWTH
const H_LEVEL_TIME := L.HF_SH_LEVEL_TIME
const H_BOSS_ALIVE := L.HF_SH_BOSS_ALIVE
const H_ORGANIC := L.HF_SH_ORGANIC
const CAM := L.HF_SNAP_HEADER
const ST := L.HF_SNAP_HEADER + L.HF_SNAP_CAMERA
const C_X := L.HF_SC_X
const C_Y := L.HF_SC_Y
const C_ZOOM := L.HF_SC_ZOOM
const C_SHAKE := L.HF_SC_SHAKE
const C_FLASH := L.HF_SC_FLASH
const C_TIME := L.HF_SC_TIME
const C_RUN_TIME := L.HF_SC_RUN_TIME
const C_BANNER := L.HF_SC_BANNER
const S_HULL := L.HF_SS_HULL_FRAC
const S_SHIELD := L.HF_SS_SHIELD_FRAC
const S_SHIELD_STATE := L.HF_SS_SHIELD_STATE
const S_ARMOR := L.HF_SS_ARMOR_FRAC
const S_LEVEL := L.HF_SS_LEVEL
const S_XP := L.HF_SS_XP_FRAC
const S_KILLS := L.HF_SS_KILLS
const S_MODS := L.HF_SS_MODS_DESTROYED
const S_CHUNKS := L.HF_SS_CHUNKS
const S_BOSSES := L.HF_SS_BOSSES
const S_SURVIVED := L.HF_SS_SURVIVED
const S_PHASE_POWER := L.HF_SS_PHASE_POWER
const S_N_WEAPONS := L.HF_SS_N_WEAPONS
const S_PENDING := L.HF_SS_PENDING_LEVELS
const S_CHESTS := L.HF_SS_CHESTS
const S_ELITES := L.HF_SS_ELITES
const SH_X := L.HF_SSH_X
const SH_Y := L.HF_SSH_Y
const SH_ROT := L.HF_SSH_ROT
const SH_SCALE := L.HF_SSH_SCALE
const SH_TINT_R := L.HF_SSH_TINT_R
const SH_TINT_G := L.HF_SSH_TINT_G
const SH_TINT_B := L.HF_SSH_TINT_B
const SH_TINT_A := L.HF_SSH_TINT_A
const SH_SHIELD_STATE := L.HF_SSH_SHIELD_STATE
const SH_SHIELD_FRAC := L.HF_SSH_SHIELD_FRAC
const SH_HULL_FRAC := L.HF_SSH_HULL_FRAC
const SH_FLASH := L.HF_SSH_FLASH
const SH_BURN := L.HF_SSH_BURN
const SH_SPAWN := L.HF_SSH_SPAWN_ANIM
const SH_RADIUS := L.HF_SSH_RADIUS
const SH_VX := L.HF_SSH_VX
const SH_VY := L.HF_SSH_VY
const SH_LENGTH := L.HF_SSH_LENGTH
const SH_BEAM := L.HF_SSH_BEAM
const SH_WORLD_PER_PX := L.HF_SSH_WORLD_PER_PX
const SH_SHIELD_BREAK := L.HF_SSH_SHIELD_BREAK
const SH_SHIELD_MAX := L.HF_SSH_SHIELD_MAX
const SH_FUSE := L.HF_SSH_FUSE
# How much of its manoeuvring authority a hull still has. Every layout field
# needs its alias here as well as in the generated file, and forgetting one is
# not a missing constant — it is a parse error in draw_layer.gd, which fails the
# script load, which leaves every layer with no script and the battle reporting
# nil for its own nodes two hundred thousand times in forty-five seconds.
const SH_MANOEUVRE := L.HF_SSH_MANOEUVRE
# What the engines and the thrusters are doing, as opposed to what the hull is
# doing: the plume is drawn from these. See HF_SSH_DRIVE in the bridge.
const SH_DRIVE := L.HF_SSH_DRIVE
const SH_STEER := L.HF_SSH_STEER
const SI_STRIDE := L.HF_SHIP_INT_STRIDE
# The gun overlay's record: {id, hardpoint, side, masked, level, bearing, arc,
# aim, spread}, milliradians for the four angles. See hf_bridge_player_guns.
const GN_STRIDE := L.HF_UI_GUN_STRIDE
# The ship's own pools, as numbers: what the info panel shows beside the bars.
# A bar is a fraction and nothing else, and "70% of the hull" is two different
# states of a ship built out of modules — see the panel in hud.gd.
# The hull's own mounts: engines, thrusters, guns. See hf_bridge_player_fixtures.
const FIX_STRIDE := L.HF_UI_FIX_STRIDE
const HF_SS_CARDS := L.HF_SS_CARDS
const HF_SS_HULL_HP := L.HF_SS_HULL_HP
const HF_SS_HULL_HP_MAX := L.HF_SS_HULL_HP_MAX
const HF_SS_SHIELD_HP := L.HF_SS_SHIELD_HP
const HF_SS_SHIELD_HP_MAX := L.HF_SS_SHIELD_HP_MAX
const SI_SPRITE := L.HF_SSI_SPRITE
const SI_FLAGS := L.HF_SSI_FLAGS
const SI_TIER := L.HF_SSI_TIER
const SI_DESIGN := L.HF_SSI_DESIGN
const SI_FACTION := L.HF_SSI_FACTION
const SI_SIZE := L.HF_SSI_SIZE
const SI_MATERIAL := L.HF_SSI_MATERIAL
const SI_MODS := L.HF_SSI_MODS_ALIVE
const SHIPF_PLAYER := L.HF_SHIPF_PLAYER
const SHIPF_BOSS := L.HF_SHIPF_BOSS
const SHIPF_ELITE := L.HF_SHIPF_ELITE
const SHIPF_ORGANIC := L.HF_SHIPF_ORGANIC
const SHIPF_FIRING := L.HF_SHIPF_FIRING
const SP_X := L.HF_SP_X
const SP_Y := L.HF_SP_Y
const SP_PX := L.HF_SP_PX
const SP_PY := L.HF_SP_PY
const SP_VX := L.HF_SP_VX
const SP_VY := L.HF_SP_VY
const SP_R := L.HF_SP_R
const SP_G := L.HF_SP_G
const SP_B := L.HF_SP_B
const SP_A := L.HF_SP_A
const SP_RADIUS := L.HF_SP_RADIUS
const SP_LIFE := L.HF_SP_LIFE
const SP_KIND := L.HF_SP_KIND
const SP_SPIN := L.HF_SP_SPIN
const SPI_STRIDE := L.HF_SHOT_INT_STRIDE
const SPI_FROM_PLAYER := L.HF_SPI_FROM_PLAYER
const SPI_KIND := L.HF_SPI_KIND
const SPI_STYLE := L.HF_SPI_STYLE

# What a round looks like in flight. Seven looks rather than one, because an ion
# bolt, a plasma bolt and a point-defence needle are all "a bullet" to the
# collision code and nothing alike to the eye.
const PS_PLAIN := L.HF_PROJ_STYLE_PLAIN
const PS_NEEDLE := L.HF_PROJ_STYLE_NEEDLE
const PS_LANCE := L.HF_PROJ_STYLE_LANCE
const PS_BLOOM := L.HF_PROJ_STYLE_BLOOM
const PS_ARC := L.HF_PROJ_STYLE_ARC
const PS_CHARGE := L.HF_PROJ_STYLE_CHARGE
const PS_DRONE := L.HF_PROJ_STYLE_DRONE
# And what it is, for anything that declared no style.
const PK_BULLET := L.HF_PROJ_BULLET
const PK_SLUG := L.HF_PROJ_SLUG
const PK_SHELL := L.HF_PROJ_SHELL
const PK_MISSILE := L.HF_PROJ_MISSILE
# Muzzle flashes. The positions are resolved on the C side: which barrel a volley
# left from is simulation knowledge, and working it out again here would be two
# copies of one rule.
const SH_MUZZLE := L.HF_SNAP_FLASH
const SM_X := L.HF_SM_X
const SM_Y := L.HF_SM_Y
const SM_AIM := L.HF_SM_AIM
const SM_SIZE := L.HF_SM_SIZE
const SM_R := L.HF_SM_R
const SM_G := L.HF_SM_G
const SM_B := L.HF_SM_B
const SM_T := L.HF_SM_T
const SM_PATTERN := L.HF_SM_PATTERN
const SM_PELLETS := L.HF_SM_PELLETS
const SM_SPREAD := L.HF_SM_SPREAD
const SM_FIRED := L.HF_SM_FIRED
const H_N_FLASH := L.HF_SH_N_FLASH

# The shape a muzzle flash takes, which is the shape of the volley it just sent.
#
# All eight, in the order the layout numbers them. SPIRAL and SWEEP were missing
# here while existing in the layout, and that is the whole reason the autocannon
# and the point-defence gatling had no flash shape of their own: the drawing code
# could not name the pattern it was handed, so it fell through to a generic blob.
# A constant list that is short by two is not a partial list, it is a silent one.
const SPREAD_CONE := L.HF_SPREAD_CONE
const SPREAD_RING := L.HF_SPREAD_RING
const SPREAD_STAR := L.HF_SPREAD_STAR
const SPREAD_SPIRAL := L.HF_SPREAD_SPIRAL
const SPREAD_SWEEP := L.HF_SPREAD_SWEEP
const SPREAD_LANCE := L.HF_SPREAD_LANCE
const SPREAD_RIPPLE := L.HF_SPREAD_RIPPLE
const SPREAD_SCATTER := L.HF_SPREAD_SCATTER
const SPREAD_PATTERN_COUNT := L.HF_SPREAD_PATTERN_COUNT

const SF_X := L.HF_SF_X
const SF_Y := L.HF_SF_Y
const SF_VX := L.HF_SF_VX
const SF_VY := L.HF_SF_VY
const SF_R := L.HF_SF_R
const SF_G := L.HF_SF_G
const SF_B := L.HF_SF_B
const SF_A := L.HF_SF_A
const SF_SIZE := L.HF_SF_SIZE
const SF_LIFE := L.HF_SF_LIFE
# Seconds this particle lives, and how much its radius changes over that life.
# Sent because a fraction alone cannot tell a spark from a cloud: see the note
# on HF_SF_LIFE_MAX in hf_bridge.h.
const SF_LIFE_MAX := L.HF_SF_LIFE_MAX
const SF_GROWTH := L.HF_SF_GROWTH
const SFI_KIND := L.HF_SFI_KIND
const SFI_STRIDE := L.HF_FX_INT_STRIDE
const FX_SPARK := L.HF_FX_SPARK
const FX_SMOKE := L.HF_FX_SMOKE
const FX_EMBER := L.HF_FX_EMBER
const FX_FLASH := L.HF_FX_FLASH
const FX_FLARE := L.HF_FX_FLARE
const FX_BLOOD := L.HF_FX_BLOOD
const FX_ICHOR := L.HF_FX_ICHOR
const SD_X := L.HF_SD_X
const SD_Y := L.HF_SD_Y
const SD_ROT := L.HF_SD_ROT
const SD_SCALE := L.HF_SD_SCALE
const SD_LIFE := L.HF_SD_LIFE
const SD_LIFE_MAX := L.HF_SD_LIFE_MAX
const SD_BURN := L.HF_SD_BURN
const SD_W := L.HF_SD_W
const SD_H := L.HF_SD_H
const SDI_STRIDE := L.HF_DEBRIS_INT_STRIDE
const SK_X := L.HF_SK_X
const SK_Y := L.HF_SK_Y
const SK_RADIUS := L.HF_SK_RADIUS
const SK_MAX_RADIUS := L.HF_SK_MAX_RADIUS
const SK_LIFE := L.HF_SK_LIFE
const SK_LIFE_MAX := L.HF_SK_LIFE_MAX
const SK_FLESH := L.HF_SK_FLESH
const SK_DAMAGE := L.HF_SK_DAMAGE
const SX_X0 := L.HF_SX_X0
const SX_Y0 := L.HF_SX_Y0
const SX_X1 := L.HF_SX_X1
const SX_Y1 := L.HF_SX_Y1
const SX_R := L.HF_SX_R
const SX_G := L.HF_SX_G
const SX_B := L.HF_SX_B
const SX_A := L.HF_SX_A
const SX_WIDTH := L.HF_SX_WIDTH
const SX_LIFE := L.HF_SX_LIFE
const SXI_STRIDE := L.HF_SHOTFX_INT_STRIDE
const SL_X := L.HF_SL_X
const SL_Y := L.HF_SL_Y
const SL_R := L.HF_SL_R
const SL_G := L.HF_SL_G
const SL_B := L.HF_SL_B
const SLI_STRIDE := L.HF_LOOT_INT_STRIDE

# hangar-launched strike craft
const H_N_STRIKE := L.HF_SH_N_STRIKE
const SH_STRIKE := L.HF_SNAP_STRIKE
const ST_X := L.HF_ST_X
const ST_Y := L.HF_ST_Y
const ST_VX := L.HF_ST_VX
const ST_VY := L.HF_ST_VY
const ST_ROT := L.HF_ST_ROT
const ST_HP := L.HF_ST_HP
const ST_LIFE := L.HF_ST_LIFE
const ST_CLEAR := L.HF_ST_CLEAR
const STI_STRIDE := L.HF_SNAP_STRIKE_INT_STRIDE
const STI_FROM_PLAYER := L.HF_STI_FROM_PLAYER
const SIZE_CRUISER := L.HF_SIZE_CRUISER
const SH_RIPPLE := L.HF_SNAP_RIPPLE
# Ripples are a *fixed* record per ship, so a hull with none costs the same as
# one with four. The stride from one ship to the next is therefore the record
# size times the count, and reading it as the record size alone put every
# ripple on the wrong hull and made three quarters of them unreachable. The
# section check in the bridge harness is what found it.
const SH_RIPPLES := L.HF_SHIELD_RIPPLES
const SH_RIPPLES_ALL := L.HF_SHIELD_RIPPLES * L.HF_SNAP_RIPPLE
const SR_LX := L.HF_SR_LX
const SR_LY := L.HF_SR_LY
const SR_AGE := L.HF_SR_AGE
const SR_POWER := L.HF_SR_POWER

# ── nodes ──
#
# The scene is built here rather than in a .tscn. A hand-written scene file is
# three hundred lines of resource ids that nothing type-checks, and the first
# time a sub-resource id is wrong the failure is a blank screen with no message.
# Building it in code means the structure of the game is one readable function,
# and every node is created with the properties it needs already set.
var world: Node2D
# --no-wash: the light a blast throws on the sky, which has to be switchable
# or the claim about it can only be admired rather than measured.
var _wash := true
# --no-normal: light the hulls from the sprite's brightness instead of the baked
# relief, so the two can be compared on the same seed and tick.
var _normal_maps := true
# --no-shield: draw no shield at all. An intact shield is invisible by design
# now, so "does the game draw a shield here" is a question about flashes, and a
# flash is a thing that happens on one frame out of twenty. The only way to
# measure what the shield pass puts on the screen is the same seed and tick with
# the pass on and off.
var _shields := true
# --no-plume: the engine plumes off, for the same reason --no-shield exists — the
# claim is a difference between two frames, and a difference needs both halves.
var _plumes := true
var _normal_debug := OS.get_environment("HF_DBG_NORMAL") != ""
var _normal_dumps := 0
var glow_behind: Node2D
var debris_layer: Node2D
# The wreckage, one node per shard: see debris_field.gd for why it is not drawn
# by the layer above it.
var debris_field: Node2D
var hull_field: Node2D
var ships_layer: Node2D
var glow_front: Node2D
var camera: Camera2D
var sky: ColorRect
var hud: Control
var hud_layer: CanvasLayer
var screens: Control
var screens_layer: CanvasLayer
var main_menu: Control
var sound_sheet: Control
var hangar: Control
var run_index := 0
var audio: Node

# ── simulation ──
# Typed so GDScript reaches the methods through ptrcall rather than the
# Variant path: same result, a fraction of the cost, several times a frame.
var sim: HulkfallSim
var floats := PackedFloat32Array()
var ints := PackedInt32Array()
var caps := PackedInt32Array()
var meta_buf := PackedInt32Array()
var sprite_buf := PackedByteArray()
# One baked normal map per sprite handle, where the hull has one. Kept beside
# `textures` rather than inside it because the two have different lifetimes: the
# artwork is re-uploaded every time a hull is holed, the relief never.
var normals := {}
# One module grid per sprite handle, where the hull has one: an RGBA texel per
# cell, R kind, G health left, B wounded, A alive. Re-uploaded whenever the
# artwork's version moves, because a hull that has just been hit is exactly when
# the grid changes. The layout is {gw, gh, origin_x, origin_y, cell_px} so the
# shader can reach a pixel's cell by arithmetic. See hf_bridge.h.
var masks := {}
# Reused across uploads like `sprite_buf`, so a hull taking fire allocates
# nothing. HF_GRID_MAX squared is 3136 bytes; the extra room is for the growth
# check below rather than for a bigger grid.
var mask_buf := PackedByteArray()
const MASK_META_CAP := 4
const MASK_BUF_CAP := 4096
# The pixel size of one module in the artwork, and the border around the grid.
# Both come from C with the mask itself; these are only the fallback for a
# build whose mask has not arrived yet.
var mask_geom := {}

var accumulator := 0.0
var running := false
var manual := false

# What the run that just ended earned, or -1 before it has been banked.
#
# The run loop was dead in this front end: nothing called the bank, so a
# finished run paid nothing, the hangar could not afford its first track and no
# progress file was ever written. The summary screen then showed the run's kill
# count under the word "salvage", which is why it looked paid for.
var banked_scrap := -1

# Screenshot mode. When set, the simulation is advanced once to the requested
# moment and then held, so the frame that gets saved is exactly that moment.
var shot_path := ""
var shot_at := 20.0
# Set the moment a screenshot run starts writing its file. See _maybe_save_shot.
var _shot_taken := false
var _glow := true
var _show_world := true
var _show_hud := true
var _hide_behind := false
var _hide_front := false
var _hide_ships := false
var sky_gain := 1.0
# The camera's magnification, as a factor over whatever the simulation asked
# for. The simulation owns `zoom` — it is part of the frame and of the balance —
# so the player's zoom rides on top as a separate number and never writes back
# into the run: a screenshot taken while zoomed in is still the second it was
# taken at.
#
# A hundred-metre hull is 135 pixels long on screen at the simulation's own
# zoom, which is the whole reason this exists: the sheet's panel lines are one
# source pixel wide, so at 135 pixels they are a third of a screen pixel and
# invisible. At 6x the same hull is 810 pixels, which is where a hull cut at
# thirty-two pixels per cell reaches its own resolution; past that the game
# would be magnifying its own pixels. The step is a ratio, not an amount, so a
# notch of the wheel feels the same at every magnification.
const ZOOM_MIN := 0.45
const ZOOM_MAX := 6.0
const ZOOM_STEP := 1.22
# The gun overlay: what each mount covers, where its barrels are laid and how
# wide the volley spreads. Off by default — it is a reading instrument, not a
# HUD — and toggled with G.
var show_guns := false
# The ship's numbers panel: hit points and shield as figures rather than as bars,
# in the StarSector manner. Toggled with I, and on from --info for a frame.
var show_info := false

var zoom_gain := 1.0
var zoom_want := 1.0
# What a screenshot run waits for before it freezes. `cards`, `chest` and `over`
# wait for a screen; `shield`, `shield-low`, `shield-break` and `shield-rise`
# wait for a state of the player's bubble, which lasts a fraction of a second
# and so cannot be reached by guessing a second.
var hold := ""
# True when the session should open on the carrier rather than mid-fight.
var start_in_hangar := true
# Set once the command line has been read; a screenshot run must not open a menu
# over the frame it was asked for.
var shot_path_is_set := false

var seed_value := 7
var bot := "duel"
var icons_path := ""
var shields_path := ""
# A named shield pose for a screenshot, or "" for the live shield. See
# `_shield_pose` for the set; this is a development view, like `--icons`.
var pose_name := ""
# Development view: fill the frame with one round of every weapon look the table
# can produce. Same reason --icons and --shields exist — the styles are otherwise
# only ever visible a few at a time, in whatever a run happens to be doing.
var stage_styles := false

# Development only: a single staged explosion and how far into it the frame is
# taken. Radius 0 means none, which is every ordinary run.
var blast_radius := 0.0
var blast_age := 0.45
var blast_strength := 3

# Development only: render the hulls with the lighting switched off, so the same
# frame can be rendered lit and flat and the difference measured. See set_flat()
# in hull_node.gd for why that is the only honest way to check a lighting model.
var flat_hull := false

# Development only: fast-forward the run before handing over the controls, so a
# late level can be looked at without playing the twenty minutes in front of it.
# The bot flies the ship while it skips — the run has to survive being skipped —
# and the first touch of the controls takes it back, which is the same handover
# that already exists for a player who starts moving.
var skip_seconds := 0.0

func _parse_args() -> void:
	var args := OS.get_cmdline_user_args()
	for i in args.size():
		if args[i] == "--seed" and i + 1 < args.size():
			seed_value = int(args[i + 1])
		elif args[i] == "--bot" and i + 1 < args.size():
			bot = args[i + 1]
		elif args[i] == "--shot" and i + 1 < args.size():
			shot_path = args[i + 1]
		elif args[i] == "--shot-at" and i + 1 < args.size():
			shot_at = float(args[i + 1])
		elif args[i] == "--hold" and i + 1 < args.size():
			hold = args[i + 1]
		elif args[i] == "--zoom" and i + 1 < args.size():
			# Presentation only: a magnified camera, for frames where the thing
			# being looked at is a hundred pixels across. The simulation is not
			# touched, so the frame is still the frame that second produced.
			zoom_gain = float(args[i + 1])
			zoom_want = zoom_gain
		elif args[i] == "--info":
			show_info = true
		elif args[i] == "--guns":
			# The gun overlay on from the first frame, so a frame can be taken of
			# it. The key that toggles it while flying is G.
			show_guns = true
		elif args[i] == "--styles":
			stage_styles = true
		elif args[i] == "--blast" and i + 1 < args.size():
			# Development only: one explosion, aged to a chosen moment. The peak
			# of a fireball is a fifth of a second wide and cannot be caught by
			# playing until a capital ship happens to die, so it is placed. The
			# radius is optional and defaults to a capital's.
			blast_age = float(args[i + 1])
			blast_radius = 190.0
			blast_strength = 3
			if i + 2 < args.size() and not args[i + 2].begins_with("--"):
				blast_radius = float(args[i + 2])
		elif args[i] == "--flat-hull":
			flat_hull = true
		elif args[i] == "--no-normal":
			# Development only: light every hull the old way, from the sprite's
			# own brightness. The claim about the baked relief is a comparison,
			# so it needs both halves of the comparison.
			_normal_maps = false
		elif args[i] == "--skip" and i + 1 < args.size():
			skip_seconds = float(args[i + 1])
		elif args[i] == "--no-glow":
			_glow = false
		elif args[i] == "--no-plume":
			# Development only: the engine plumes off, so the same frame can be
			# rendered with and without them. See _plumes above.
			_plumes = false
		elif args[i] == "--no-shield":
			# Development only: the shield pass off, so the same frame can be
			# rendered with and without it and the difference measured rather
			# than looked for. See _shields above.
			_shields = false
		elif args[i] == "--no-wash":
			# The light a blast throws on the sky around it. Its own switch
			# because it is the one visual effect in the game that cannot be
			# judged from a single frame: the claim is that the sky near a blast
			# is brighter than the sky far from it, and the only honest way to
			# measure that is the same seed and tick with the term on and off.
			_wash = false
		elif args[i] == "--sky-gain" and i + 1 < args.size():
			sky_gain = float(args[i + 1])
		elif args[i] == "--no-world":
			_show_world = false
		elif args[i] == "--no-hud":
			_show_hud = false
		elif args[i] == "--no-behind":
			_hide_behind = true
		elif args[i] == "--no-front":
			_hide_front = true
		elif args[i] == "--no-ships-layer":
			_hide_ships = true
		elif args[i] == "--icons" and i + 1 < args.size():
			# Development only: draw every module icon on one sheet and quit.
			# The icons are what the card screen is judged by, and judging 33 of
			# them one card at a time is 33 runs.
			icons_path = args[i + 1]
		elif args[i] == "--shields":
			# Development only: draw the shield bubble's states side by side.
			# The path is optional and falls back to `--shot`, so the documented
			# `gpu-shot.sh out.png --shields` writes where it says it will; a
			# flag that silently does nothing because it wanted an argument the
			# caller had already given once is a flag that wastes an afternoon.
			if i + 1 < args.size() and not args[i + 1].begins_with("--"):
				shields_path = args[i + 1]
			else:
				shields_path = shot_path
		elif args[i] == "--pose" and i + 1 < args.size():
			# Development only: pose the player's shield before the shot, so each
			# of the bubble's states can be photographed in a live fight.
			pose_name = args[i + 1]
var _freeze := false
# The player asked the fight to stop: the pause menu is up, or the window lost
# focus while a run was being played. The simulation is simply not stepped, so
# nothing moves and nothing is lost -- the ticks that would have happened happen
# when it resumes, because a paused frame adds nothing to the accumulator.
var paused := false
# Whether this window has ever had the keyboard. The focus-loss pause is armed
# by this and not by the focus state alone; see _process.
var _ever_focused := false
var _shot_grace := 3
var _probe_i := PackedInt32Array()
var _probe_f := PackedFloat32Array()
# The mount picker's own probe. Its own buffer rather than a share of _probe_i:
# the two are asked about in the same frame and one would overwrite the other's
# answer, which is the kind of bug that only shows up as a screen that will not
# close.
var _fit_i := PackedInt32Array()
# HF_DBG_KEYS=1 prints every key the window receives, with what was on screen
# when it arrived. It exists because "the choice of three does not work" has two
# completely different causes that look identical from the player's seat: the
# game never saw the key (the window did not have keyboard focus — a browser on
# the other half of the screen does, while a person reads the chat), or the game
# saw it and did not act. The log tells them apart in one line, and without it I
# spent an hour looking for a bug in code that works.
var _key_debug := OS.get_environment("HF_DBG_KEYS") != ""

# Int mirror sections start where the matching float section starts, but packed
# with their own strides. They are laid out in the same order as the float
# sections that produce them, so the offsets are a running sum.
var i_ships := 0
var i_shots := 0
var i_fx := 0
var i_debris := 0
var i_shotfx := 0
var i_loot := 0

# Texture cache: one texture per sprite handle, re-uploaded only when the
# simulation says the pixels behind it moved. A hull's artwork changes when it
# is hit, which is often enough that re-uploading every frame would be wasteful
# and rare enough that re-uploading on demand is free.
var textures := {}
var tex_version := {}
var tex_seen := {}
# The shield membrane per sprite handle: the hull's outline read off the sprite,
# in hull-local world units. Built once, when the sprite is first unpacked, and
# deliberately *not* rebuilt when the artwork changes underneath a hit — a
# shield emitter projects the field its hull was built with, so a ship that has
# lost a wing keeps the bubble it launched with. That is both the right reading
# and the cheap one, because the alternative is a contour walk per hit.
var membranes := {}
# The artwork extent per handle, measured beside the membrane it is measured with.
var extents := {}
var frame := 0

# Scratch for the draw pass, reused so a frame allocates nothing.
var _rect := Rect2()

func _ready() -> void:
	add_to_group("battle")
	# Options are read before anything is built: the scene's construction
	# depends on them, and a flag that is parsed after the thing it configures
	# has already been created is a flag that silently does nothing.
	_parse_args()
	# The quality profile is resolved between the flags and the scene, which is
	# the only place it can be: the flags can ask for one, and everything that
	# honours one is built below. See quality.gd — nothing it decides reaches
	# the simulation.
	HFQuality.resolve(OS.get_cmdline_user_args())
	# --no-glow is a development switch and keeps its meaning over the profile.
	if not _glow:
		HFQuality.glow_enabled = false
	print("hulkfall: %s — %s" % [HFQuality.caption(), HFQuality.reason])
	# Recorded here rather than at the point of use: the carrier decides whether
	# to open from this flag, and a screenshot run must not put a menu over the
	# frame it was asked to render.
	shot_path_is_set = shot_path != ""
	_build_scene()

	# The icon sheet is a development view with no simulation behind it: it draws
	# the icon set, saves a frame and exits.
	if icons_path != "":
		_icon_sheet()
		return
	# The shield sheet likewise: it draws the bubble's states from posed values.
	if shields_path != "":
		_shield_sheet()
		return

	sim = HulkfallSim.new()
	caps.resize(4)
	if sim.snapshot_caps(caps) != 4:
		push_error("hulkfall: the native library does not report snapshot caps")
		return
	if int(caps[2]) != SNAP_VERSION:
		push_error("hulkfall: snapshot version %d but this script speaks %d" % [caps[2], SNAP_VERSION])
		return

	# Every flash pattern the layout numbers has to be named here, and named to
	# the right number. A constant list short by one is not a short list: the
	# drawing code falls through to its default and the weapon quietly loses its
	# shape. SPIRAL and SWEEP were missing for exactly that reason, which is why
	# the autocannon and the point-defence gatling had a generic blob where every
	# other weapon had a look.
	var patterns := [SPREAD_CONE, SPREAD_RING, SPREAD_STAR, SPREAD_SPIRAL, SPREAD_SWEEP,
			SPREAD_LANCE, SPREAD_RIPPLE, SPREAD_SCATTER]
	if patterns.size() != SPREAD_PATTERN_COUNT:
		push_error("hulkfall: the layout has %d flash patterns, %d are named here" % [
				SPREAD_PATTERN_COUNT, patterns.size()])
	else:
		patterns.sort()
		for k in patterns.size():
			if patterns[k] != k:
				push_error("hulkfall: the flash pattern names do not cover 0..%d" % (SPREAD_PATTERN_COUNT - 1))
				break

	floats.resize(int(caps[0]))
	ints.resize(int(caps[1]))
	meta_buf.resize(4)
	_probe_i.resize(128)
	_probe_f.resize(8)
	_fit_i.resize(128)

	manual = false
	banked_scrap = -1
	if not sim.start(seed_value, bot, 1600):
		push_error("hulkfall: simulation failed to start: %s" % sim.last_error())
		return

	if skip_seconds > 0.0:
		# Stepped, not ticked over time: this is the same fixed step the game
		# runs, so a skipped run is the run it would have been.
		var steps := int(skip_seconds * 60.0)
		for _i in steps:
			sim.step(HF_TICK_DT)
		print("hulkfall: skipped %.0fs of the run" % skip_seconds)

	running = true
	# Closing the window is answered by _notification rather than obeyed on the
	# spot, because mid-run it is the one action that used to destroy a run
	# silently. See the close-request handler for what happens instead.
	get_tree().auto_accept_quit = false
	# Interactive when someone is actually playing, or when a screenshot asked to
	# be held on a modal screen. Never otherwise.
	screens.bind(self, run_interactive())
	_assert_run_modes()
	hangar.bind(self)
	# A screenshot run has no one to hear it, and building the bank would cost
	# seconds per capture for nothing.
	if shot_path == "":
		audio.bind(self)

	# A played session opens on the carrier, not mid-fight: the first decision a
	# run asks for is which hull to take and what to spend. A screenshot run does
	# not, unless it explicitly asked for the carrier -- it was asked for a frame
	# of the game, and covering that frame with a menu is not that frame.
	# A run is asked for, not assumed. `--hold hangar` still lands on the
	# carrier for the screenshots that need it, and a screenshot run never opens
	# a menu at all.
	if hold == "hangar":
		hangar.open()
	elif hold == "menu":
		main_menu.open()
	elif hold == "sounds":
		sound_sheet.open()
	elif not shot_path_is_set:
		main_menu.open()

	# Screenshot mode fast-forwards the simulation to the requested second in a
	# single frame, using the same fixed step the game uses, and then stops
	# advancing it. Because the simulation is deterministic, the frozen frame is
	# the frame the game would have been showing at that second — which is what
	# makes a screenshot evidence rather than a picture. It is the same
	# guarantee the C binary's `--shot` mode gives.
	if shot_path != "":
		var ticks := int(shot_at * HF_TICK_HZ)
		if pose_name != "":
			# A posed shield frame: run to the requested second, then set the
			# bubble's fields and freeze. See _pose_run.
			ticks = _pose_run(ticks)
		elif hold != "":
			# Step until the screen we want is actually up, rather than until a
			# guessed second. Because set_interactive makes the run stop on it,
			# this terminates on its own the moment the screen appears.
			var cap := HF_TICK_HZ * 900.0
			ticks = 0
			while ticks < cap:
				sim.step(HF_TICK_DT)
				ticks += 1
				if hold == "cards":
					# A chest and a level-up both stop the run, and either can
					# come first. Waiting only for a card therefore parked on the
					# first chest and photographed that instead — which is what
					# the shot of "the upgrade screen" was, for a while.
					if sim.card_state(_probe_i) > 0 and _probe_i[0] != 0:
						break
					elif sim.chest_state(_probe_f, _probe_i) > 0 and _probe_i[0] != 0:
						sim.chest_confirm(0)
					elif sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
						# A card that handed over a weapon leaves the picker up,
						# and "waiting for a card" would wait for ever behind it.
						sim.fit_place(0)
				# Run the whole thing out, to reach the summary screen. The
				# ending is the one frame a run only ever shows once, so it is
				# the one most worth looking at.
				elif hold == "over":
					if sim.outcome() != 0:
						break
					if sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
						sim.fit_place(0)
					elif sim.card_state(_probe_i) > 0 and _probe_i[0] != 0:
						sim.card_choose(0)
				# Waiting for a chest means answering every card on the way: the
				# run is interactive, so the first card would otherwise stop it
				# for good and the chest would never be reached.
				elif hold == "chest":
					if sim.card_state(_probe_i) > 0 and _probe_i[0] != 0:
						sim.card_choose(0)
					elif sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
						# A chest that paid a fresh weapon leaves its picker up
						# over the reveal, and the frame captured was the install
						# screen rather than the chest: the same mistake the
						# "cards" hold had, one screen further on.
						sim.fit_place(0)
					elif sim.chest_state(_probe_f, _probe_i) > 0 and _probe_i[0] != 0:
						break
				# The mount picker, reached the way a player reaches it: a card
				# or a chest hands over a weapon and the run stops on the screen
				# that asks where it goes. Nothing is staged here, which is the
				# whole point — the frame is a frame the game really shows.
				elif hold == "install":
					if sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
						break
					if sim.card_state(_probe_i) > 0 and _probe_i[0] != 0:
						# Prefer a new weapon over an upgrade, so the picker comes
						# up sooner; any card will do if there is none.
						var pick := 0
						for c in 3:
							if _probe_i[5 + c * 9 + 0] == 0:
								pick = c
								break
						sim.card_choose(pick)
					elif sim.chest_state(_probe_f, _probe_i) > 0 and _probe_i[0] != 0:
						if _probe_i[2] != 0:
							sim.chest_confirm(0)
						else:
							sim.chest_confirm(0)
				else:
					# A shield moment, which is not a screen: it is a state of a
					# hull that lasts a fraction of a second, so waiting for one
					# has to look at the world. Cards and chests on the way are
					# answered, because a run held on a shield has no one to
					# answer them — and a chest left open would freeze the run on
					# a chest screen, which is precisely the mistake a first
					# version of this made.
					if sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
						sim.fit_place(0)
					elif sim.card_state(_probe_i) > 0 and _probe_i[0] != 0:
						sim.card_choose(0)
					elif sim.chest_state(_probe_f, _probe_i) > 0 and _probe_i[0] != 0:
						sim.chest_confirm(0)
					elif _shield_hold_reached(ticks):
						break
			# A chest reveal is deliberately slow, so a frame captured the
			# instant it opens shows an empty screen. Let it finish before
			# freezing: the reveal is the thing worth looking at.
			#
			# And keep answering the mount picker while it finishes. A chest of
			# several items can pay a second fresh weapon halfway through, and an
			# unanswered picker hides the chest behind the install screen — which
			# is the frame that was captured, twice, before this.
			if hold == "chest":
				for i in 240:
					if sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
						sim.fit_place(0)
					sim.step(HF_TICK_DT)
			print("hulkfall: held on '%s' at %d ticks (%.1fs)" % [hold, ticks, ticks / HF_TICK_HZ])
		else:
			for i in ticks:
				sim.step(HF_TICK_DT)
		_freeze = true
		print("hulkfall: screenshot at t=%.1fs, %d ticks" % [shot_at, ticks])

# ── the icon sheet (development only) ────────────────────────────────────────

# Builds the contact sheet of every module icon, saves it and quits. There is no
# simulation behind it: it is a view for judging the icon set as a set, which is
# the one thing a card screenshot cannot show.
func _icon_sheet() -> void:
	# On its own canvas layer: a Control parented to this Node2D would inherit
	# the world camera's transform, which is wherever the run left it.
	var layer := CanvasLayer.new()
	layer.name = "IconSheetLayer"
	layer.layer = 50
	add_child(layer)
	var sheet := Control.new()
	sheet.name = "IconSheet"
	sheet.set_anchors_preset(Control.PRESET_FULL_RECT)
	sheet.set_script(load("res://scripts/icon_sheet.gd"))
	layer.add_child(sheet)
	# Textures and the glow need a frame or two before the viewport is worth
	# reading, exactly as in shot mode.
	for i in 3:
		await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img := get_viewport().get_texture().get_image()
	var err := img.save_png(icons_path)
	if err != OK:
		printerr("hulkfall: could not write %s (%d)" % [icons_path, err])
	else:
		print("hulkfall: wrote %s (%dx%d)" % [icons_path, img.get_width(), img.get_height()])
	get_tree().quit(0)

# ── posed shield frames (development only) ───────────────────────────────────
#
# The four bubble states are transient properties of a live fight, and waiting
# for each one to happen is not evidence. A ripple lives four tenths of a second
# and a break less than one, so a `--hold` loop almost never lands on either;
# worse, the shield spends nearly the whole run at full charge, because it
# regenerates faster than a bot loses it — and when the moment does arrive, a
# card or a chest screen can open over it, which is exactly what a hold loop
# then captures.
#
# So `--pose <state>` runs to the requested second like any other shot and then
# sets the fields the damage code sets: charge, state, break timer, hit bloom
# and a list of ripples with chosen ages. `hf_bridge_debug_shield` does the
# writing; the drawing is the ordinary `_draw_shield`. The world around the
# bubble is the real one, at the real second, of the real seed — so what the
# frame shows is a state the game could have been in, posed rather than waited
# for. The comparison of all of them at once is `--shields`.
func _pose_run(ticks: int) -> int:
	for i in ticks:
		sim.step(HF_TICK_DT)
	# A chest reveal can still be on screen at the second chosen, and a bubble
	# behind a modal screen is not evidence. The run is not interactive here, so
	# nothing is waiting on an answer: stepping past it is enough.
	var guard := 0
	while guard < 600:
		sim.snapshot(floats, ints, int(caps[0]), int(caps[1]))
		if not _modal_open():
			break
		sim.step(HF_TICK_DT)
		ticks += 1
		guard += 1
	var p := _shield_pose()
	if not sim.debug_shield(p, p.size()):
		push_warning("hulkfall: no live player hull to pose a shield on")
	else:
		print("hulkfall: posed shield '%s' at %.1fs" % [pose_name, ticks / HF_TICK_HZ])
	return ticks

func _modal_open() -> bool:
	if sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
		return true
	if sim.card_state(_probe_i) > 0 and _probe_i[0] != 0:
		return true
	return sim.chest_state(_probe_f, _probe_i) > 0 and _probe_i[0] != 0

# The poses, as the bridge wants them: { frac, state, break, hit, n_ripples,
# then n × {lx, ly, age, power} }. Ripoffs are in the hull's own frame, which is
# what makes them turn with the ship; the direction is all that matters to the
# drawing, which pushes each one out to the bubble's rim.
func _shield_pose() -> PackedFloat32Array:
	match pose_name:
		"hit":
			return PackedFloat32Array([0.62, 1, 0.0, 0.9, 1, -0.95, -0.30, 0.18, 0.9])
		"ripples":
			return PackedFloat32Array([0.88, 0, 0.0, 0.0, 3,
					-0.90, -0.40, 0.10, 1.0, 0.80, -0.60, 0.45, 0.8, 0.20, 1.00, 0.75, 0.5])
		"low":
			return PackedFloat32Array([0.26, 0, 0.0, 0.0, 1, 0.40, -0.90, 0.30, 0.6])
		"critical":
			return PackedFloat32Array([0.09, 1, 0.0, 0.9, 1, -0.60, -0.80, 0.12, 0.8])
		"break":
			return PackedFloat32Array([0.0, 2, 0.8, 0.0, 0])
		"broken":
			return PackedFloat32Array([0.0, 2, 0.0, 0.0, 0])
		"rise":
			return PackedFloat32Array([0.34, 3, 0.0, 0.0, 0])
	return PackedFloat32Array([1.0, 0, 0.0, 0.0, 0]) # "up", and the default

# ── the shield sheet (development only) ──────────────────────────────────────

# Draws every bubble state side by side with the same function the game uses.
func _shield_sheet() -> void:
	var layer := CanvasLayer.new()
	layer.name = "ShieldSheetLayer"
	layer.layer = 50
	add_child(layer)
	var sheet := Control.new()
	sheet.name = "ShieldSheet"
	sheet.set_anchors_preset(Control.PRESET_FULL_RECT)
	sheet.set_script(load("res://scripts/shield_sheet.gd"))
	layer.add_child(sheet)
	# The world layer's radial brush, so the sheet's glows are drawn with the
	# same falloff the bubble uses in the game rather than an approximation.
	sheet.set("soft", glow_front.get("soft"))
	for i in 3:
		await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img := get_viewport().get_texture().get_image()
	var err := img.save_png(shields_path)
	if err != OK:
		printerr("hulkfall: could not write %s (%d)" % [shields_path, err])
	else:
		print("hulkfall: wrote %s (%dx%d)" % [shields_path, img.get_width(), img.get_height()])
	get_tree().quit(0)

# ── held shield frames ───────────────────────────────────────────────────────
#
# A shield ripple lives about four tenths of a second, and the emitter breaking
# is over in less than one, so a still taken at an arbitrary second is very
# unlikely to contain either: the C side pushes a ripple on the hit and it is
# gone long before the next screenshot is chosen. `--hold shield` waits for the
# state instead of guessing the second, which is the same idea as `--hold cards`
# applied to the world rather than to a screen.
#
# Nothing here is faked. The condition is read out of the snapshot, and the run
# reaches it by stepping the ordinary deterministic 60 Hz clock, so the frame
# that comes out is a frame the game would really have shown. The variants are
# the four things the bubble has to say: `shield` a fresh hit, `shield-low` a
# worn emitter, `shield-break` the moment it goes down, `shield-rise` it coming
# back.
func _shield_hold_reached(ticks: int) -> bool:
	# Give the run time to meet something. An untouched shield at t=2s is not
	# evidence of anything.
	if ticks < HF_TICK_HZ * 12:
		return false
	# A bubble behind a modal screen is not evidence, so a screen on top of the
	# moment disqualifies the moment rather than being captured with it.
	if _modal_open():
		return false
	sim.snapshot(floats, ints, int(caps[0]), int(caps[1]))
	var n_ships := int(floats[H_N_SHIPS])
	var ships_at := SH_HEADER + SH_CAMERA + SH_STATS
	var rip_at := ripple_at(floats)
	for s in n_ships:
		if ints[s * SI_STRIDE + SI_FLAGS] & SHIPF_PLAYER == 0:
			continue
		var b := ships_at + s * SH_SHIP
		if floats[b + SH_SHIELD_MAX] <= 0.0:
			return false
		var state := int(floats[b + SH_SHIELD_STATE])
		var frac := floats[b + SH_SHIELD_FRAC]
		match hold:
			"shield-break":
				return floats[b + SH_SHIELD_BREAK] >= 0.8
			"shield-rise":
				return state == 3 and frac >= 0.12
			"shield-low":
				return state != 2 and frac <= 0.45 and frac >= 0.12
			_:
				return state != 2 and frac < 0.99 and _ripple_peak(rip_at + s * SH_RIPPLES_ALL) >= 0.15
	return false

# The strongest ripple currently mid-flight on a hull. A ripple that has just
# landed has barely expanded and one at the end of its life is nearly gone, so
# the window worth capturing is the middle of it.
func _ripple_peak(base: int) -> float:
	var best := 0.0
	for r in 4:
		var o := base + r * SH_RIPPLE
		var age := floats[o + SR_AGE]
		var power := floats[o + SR_POWER]
		if age >= 1.0 or power <= 0.0 or age < 0.10 or age > 0.55:
			continue
		best = maxf(best, power)
	return best

# Where the ripple section begins: after the loot section, which is the last of
# the sections whose size the header counts. Every reader of ripples goes
# through here, so there is one copy of the running sum rather than three.
# Where the blast fronts begin. The same running sum as everything else, and
# public because the sky shader reads them for its lensing: a front that the
# background cannot see is a front that is only a drawn ring.
# Where the wreckage begins. Public for the same reason `shock_at` is: the
# wreckage field is its own node and needs the same offset the writer used, and
# a second copy of this running sum is the mistake that has already cost this
# project two bugs.
func debris_at(f: PackedFloat32Array) -> int:
	var at := SH_HEADER + SH_CAMERA + SH_STATS
	at += int(f[H_N_SHIPS]) * SH_SHIP
	at += int(f[H_N_SHOTS]) * SH_SHOT
	at += int(f[H_N_FLASH]) * SH_MUZZLE
	at += int(f[H_N_FX]) * SH_FX
	return at

func shock_at(f: PackedFloat32Array) -> int:
	var at := SH_HEADER + SH_CAMERA + SH_STATS
	at += int(f[H_N_SHIPS]) * SH_SHIP
	at += int(f[H_N_SHOTS]) * SH_SHOT
	at += int(f[H_N_FLASH]) * SH_MUZZLE
	at += int(f[H_N_FX]) * SH_FX
	at += int(f[H_N_DEBRIS]) * SH_DEBRIS
	return at

func ripple_at(f: PackedFloat32Array) -> int:
	var at := SH_HEADER + SH_CAMERA + SH_STATS
	at += int(f[H_N_SHIPS]) * SH_SHIP
	at += int(f[H_N_SHOTS]) * SH_SHOT
	at += int(f[H_N_FLASH]) * SH_MUZZLE
	at += int(f[H_N_FX]) * SH_FX
	at += int(f[H_N_DEBRIS]) * SH_DEBRIS
	at += int(f[H_N_SHOCKS]) * SH_SHOCK
	at += int(f[H_N_SHOTFX]) * SH_SHOTFX
	at += int(f[H_N_DRONES]) * SH_DRONE
	at += int(f[H_N_LOOT]) * SH_LOOT
	return at

# Where the strike-craft section begins: after the ripples.
#
# The ripples are the one section whose size the header does not count — it is
# per ship and fixed, HF_SHIELD_RIPPLES records of HF_SNAP_RIPPLE floats each —
# so it is the one step in the running sum that has to be remembered rather than
# read. It was forgotten in the renderer, which had its own copy of this chain:
# `_strike_at` came out identically equal to `ripple_at`, and every wing on the
# field was read out of the ripple records of the first few ships and drawn at
# the world origin. There is one implementation of the chain now, here, and the
# check below compares its end against the writer's own count.
func strike_at(f: PackedFloat32Array) -> int:
	return ripple_at(f) + int(f[H_N_SHIPS]) * SH_RIPPLES_ALL

# The sections add up, checked against the writer rather than assumed.
#
# Every offset above is a running sum written by hand, and the writer's own
# order lives in another language in another file. That has already cost this
# project twice — a snapshot that had drifted by one float drew a round's radius
# as 424 and put a 6800-pixel glow quad over the screen — and it cost it a third
# time without anyone noticing: `_strike_at` in the renderer skipped the ripple
# section, so the two functions were identically equal and the whole of the
# strike wing was read out of another section's records at the world origin.
#
# `verify.sh` has claimed for a while that the game "checks its own snapshot
# arithmetic against the writer's and reports through push_error". It did not.
# This is that check: the sections the reader walks have to end exactly where
# the writer stopped. It runs once per run, costs nothing, and reports through
# push_error, which `verify.sh` treats as a failed verification.
var _layout_checked := false

func check_snapshot_layout(n_floats: int) -> void:
	if _layout_checked or n_floats <= 0:
		return
	_layout_checked = true
	var at := strike_at(floats) + int(floats[H_N_STRIKE]) * SH_STRIKE
	if at != n_floats:
		push_error("snapshot layout: the sections the reader walks end at %d, the writer wrote %d" % [at, n_floats])

# The renderer, assembled.
#
# The glow is a WorldEnvironment rather than anything in this script: Godot's
# Forward+ renderer will bloom whatever crosses its brightness threshold, on the
# GPU, at whatever resolution it likes. The original had to render the world to
# a texture, downsample it twice and add the copies back on the CPU to get a
# fraction of the same effect — which is the single biggest reason for the port.
func _build_scene() -> void:
	var env := Environment.new()
	env.background_mode = Environment.BG_CANVAS
	# Every number below comes from the quality profile. See quality.gd for why
	# they are not constants here: the profile is what varies them, and a second
	# copy of a threshold is a second copy to keep in step.
	env.glow_enabled = HFQuality.glow_enabled
	env.glow_intensity = HFQuality.glow_intensity
	env.glow_strength = 1.0
	env.glow_bloom = HFQuality.glow_bloom
	env.glow_blend_mode = Environment.GLOW_BLEND_MODE_ADDITIVE
	# Only genuinely bright things bloom. Set low enough that the hull lighting
	# glows too and the whole frame turns to soup; the threshold is doing the
	# same job the additive blend did for the hand-rolled version — black
	# contributes nothing — but here it can be tuned rather than faked.
	env.glow_hdr_threshold = HFQuality.glow_threshold
	env.glow_hdr_scale = 2.0
	env.set_glow_level(1, 0.4)
	env.set_glow_level(2, 0.8)
	env.set_glow_level(3, 1.0)
	env.set_glow_level(4, 0.8)
	env.set_glow_level(5, 0.4)
	var we := WorldEnvironment.new()
	we.name = "Glow"
	we.environment = env
	add_child(we)

	# The sky is its own canvas layer far behind everything, so it is not
	# affected by the camera's shake and does not have to be redrawn per frame.
	var sky_layer := CanvasLayer.new()
	sky_layer.name = "Sky"
	sky_layer.layer = -100
	add_child(sky_layer)
	sky = ColorRect.new()
	sky.name = "SkyRect"
	sky.set_anchors_preset(Control.PRESET_FULL_RECT)
	sky.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var sky_mat := ShaderMaterial.new()
	sky_mat.shader = load("res://shaders/sky.gdshader")
	sky.material = sky_mat
	sky_layer.add_child(sky)

	world = Node2D.new()
	world.name = "World"
	world.visible = _show_world
	add_child(world)

	glow_behind = _make_layer("GlowBehind", 0, true)
	debris_layer = _make_layer("Debris", 1, false)
	# The hulls are their own node rather than a layer, because each one carries a
	# material and the lighting needs a material per hull.
	# Wreckage sits between the additive pass behind it and the living hulls: a
	# shard belongs under a ship and over the sky, and it is deliberately unlit.
	# Its own node rather than being drawn by the debris layer, because a shard's
	# broken edge needs a material and a material cannot be applied per draw call.
	debris_field = Node2D.new()
	debris_field.name = "Wreckage"
	debris_field.set_script(load("res://scripts/debris_field.gd"))
	debris_field.battle = self
	world.add_child(debris_field)

	hull_field = Node2D.new()
	hull_field.name = "Hulls"
	hull_field.set_script(load("res://scripts/hull_field.gd"))
	hull_field.set_normal_enabled(_normal_maps)
	hull_field.battle = self
	world.add_child(hull_field)
	if flat_hull:
		hull_field.set_flat(true)
	ships_layer = _make_layer("Ships", 2, false)
	glow_front = _make_layer("GlowFront", 3, true)
	glow_behind.visible = not _hide_behind
	debris_layer.visible = not _hide_ships
	debris_field.visible = not _hide_ships and HFQuality.charred_edges
	hull_field.visible = not _hide_ships
	ships_layer.visible = not _hide_ships
	glow_front.visible = not _hide_front

	camera = Camera2D.new()
	camera.name = "Camera2D"
	world.add_child(camera)
	camera.make_current()

	hud_layer = CanvasLayer.new()
	hud_layer.name = "HUD"
	hud_layer.visible = _show_hud
	hud_layer.layer = 100
	add_child(hud_layer)
	hud = Control.new()
	hud.name = "Hud"
	hud.set_anchors_preset(Control.PRESET_FULL_RECT)
	hud.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hud.set_script(load("res://scripts/hud.gd"))
	hud.battle = self
	hud_layer.add_child(hud)

	# The modal screens sit above the interface and below nothing: while a card
	# or a chest is up, it owns the frame.
	screens_layer = CanvasLayer.new()
	screens_layer.name = "Screens"
	screens_layer.layer = 200
	add_child(screens_layer)
	screens = Control.new()
	screens.name = "Modals"
	screens.set_anchors_preset(Control.PRESET_FULL_RECT)
	screens.set_script(load("res://scripts/screens.gd"))
	screens_layer.add_child(screens)

	# The carrier lives on the same layer as the modal screens and above them:
	# between runs it is the whole interface, and while a run is on it is not
	# there at all.
	# The menu opens first, under the carrier and above nothing. Added before
	# the hangar so that the hangar, when it is up, is the one on top.
	main_menu = Control.new()
	main_menu.name = "MainMenu"
	main_menu.set_script(load("res://scripts/main_menu.gd"))
	main_menu.battle = self
	main_menu.sound_sheet = sound_sheet
	screens_layer.add_child(main_menu)

	sound_sheet = Control.new()
	sound_sheet.name = "SoundSheet"
	sound_sheet.set_script(load("res://scripts/sound_sheet.gd"))
	sound_sheet.battle = self
	screens_layer.add_child(sound_sheet)

	hangar = Control.new()
	hangar.name = "Hangar"
	hangar.set_script(load("res://scripts/hangar.gd"))
	screens_layer.add_child(hangar)

	# Audio is a plain node rather than an autoload: it has nothing to do until
	# there is a simulation to listen to, and it needs the snapshot offsets.
	audio = Node.new()
	audio.name = "Audio"
	audio.set_script(load("res://scripts/audio.gd"))
	add_child(audio)

func _make_layer(node_name: String, which: int, additive: bool) -> Node2D:
	var node := Node2D.new()
	node.name = node_name
	node.set_script(load("res://scripts/draw_layer.gd"))
	node.battle = self
	node.layer = which
	# Every layer carries the wash switch and only the behind layer reads it.
	# Handed over here rather than set from the argument parser, which runs
	# before any layer exists.
	node.set("wash", _wash)
	node.set("shields", _shields)
	node.set("plumes", _plumes)
	# The gun overlay belongs to the front layer: it is drawn over the hulls and
	# it uses the same world transform they do.
	node.set("guns", show_guns)
	if additive:
		var mat := CanvasItemMaterial.new()
		mat.blend_mode = CanvasItemMaterial.BLEND_MODE_ADD
		node.material = mat
	world.add_child(node)
	return node

func _exit_tree() -> void:
	if sim and running:
		sim.stop()

# True while a screenshot run is holding the simulation still. Anything that
# animates from wall-clock time rather than out of the snapshot has to stop with
# it, or the same shot taken twice is two different images and the whole claim
# of shot mode — same seed, same PNG — stops being true.
func frozen() -> bool:
	return _freeze

func _process(delta: float) -> void:
	if not running:
		return

	# Losing the keyboard stops the fight.
	#
	# This machine plays the game on one half of the screen and talks about it on
	# the other, so the window spends real time unfocused -- and a run that keeps
	# ticking while its pilot is typing is a run that ends with nobody at the
	# controls. Only a window that *had* focus can lose it: a headless render or
	# a smoke run is never focused in the first place, and must not stop on the
	# first frame and hang there.
	var focused := DisplayServer.window_is_focused()
	if focused:
		_ever_focused = true
	elif _ever_focused and not paused and not _freeze and shot_path == "" and not outcome_reached() \
			and not main_menu.is_open() and not sound_sheet.is_open():
		open_pause_menu("the window lost focus — the fight is stopped")

	# The simulation runs at its own fixed rate no matter what the frame rate
	# does. That is not a detail: the C side is deterministic at exactly 60 Hz,
	# and stepping it by a variable frame time would make the same seed produce
	# a different run on a different machine.
	if not _freeze and not paused:
		accumulator += min(delta, 0.25)
		# Sampled before the step, not after. The other order applies the
		# player's input to the next frame's tick, which reads as the ship
		# answering late — and on the frame the handover happens it means the
		# first keypress is thrown away.
		sample_input()
		var steps := 0
		while accumulator >= HF_TICK_DT and steps < 8:
			sim.step(HF_TICK_DT)
			accumulator -= HF_TICK_DT
			steps += 1

	check_snapshot_layout(sim.snapshot(floats, ints, int(caps[0]), int(caps[1])))
	frame += 1

	# The run's record and its salvage, banked the moment the outcome appears.
	#
	# Only for a run the player was playing: a screenshot run shares this code
	# and must not write progress.dat, because the meta it writes is an input to
	# the next run — a render would stop being reproducible the second time it
	# was taken. The bank is idempotent, and asking once keeps the write out of
	# the frame loop; the summary screen is redrawn for as long as it is read.
	if banked_scrap < 0 and shot_path == "" and outcome_reached():
		banked_scrap = sim.bank_run()
		print("hulkfall: run banked, %d salvage earned" % banked_scrap)

	var n_ships := int(floats[H_N_SHIPS])
	var n_shots := int(floats[H_N_SHOTS])
	var n_fx := int(floats[H_N_FX])
	var n_debris := int(floats[H_N_DEBRIS])
	var n_shotfx := int(floats[H_N_SHOTFX])
	var n_loot := int(floats[H_N_LOOT])

	i_ships = 0
	i_shots = i_ships + n_ships * SI_STRIDE
	i_fx = i_shots + n_shots * SPI_STRIDE
	i_debris = i_fx + n_fx * 1
	i_shotfx = i_debris + n_debris * SDI_STRIDE
	i_loot = i_shotfx + n_shotfx * SXI_STRIDE

	_sync_sprites()
	_sync_hulls()
	_update_camera(delta)
	_update_sky()

	debris_layer.queue_redraw()
	ships_layer.queue_redraw()
	glow_behind.queue_redraw()
	glow_front.queue_redraw()
	hud.refresh(floats, ints)

	if shot_path != "":
		_maybe_save_shot()

# The run is over and the summary is on screen; ENTER takes the player back to
# the carrier to spend what it earned. Without this the only way out of a
# finished run is to close the game.
func _unhandled_input(event: InputEvent) -> void:
	# Development: K shoots the bridge off the nearest enemy with the real damage
	# path, so the destruction can be looked at on demand. It is how the fuse, the
	# shedding and the break-up get photographed at all.
	if event is InputEventKey and event.pressed and not event.echo and event.keycode == KEY_K and running and sim:
		if sim.debug_break():
			get_viewport().set_input_as_handled()
		return
	if hangar == null or hangar.is_open():
		return
	if event is InputEventMouseButton and event.pressed:
		if event.button_index == MOUSE_BUTTON_WHEEL_UP:
			zoom_want = clampf(zoom_want * ZOOM_STEP, ZOOM_MIN, ZOOM_MAX)
			get_viewport().set_input_as_handled()
		elif event.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			zoom_want = clampf(zoom_want / ZOOM_STEP, ZOOM_MIN, ZOOM_MAX)
			get_viewport().set_input_as_handled()
		return
	if not (event is InputEventKey) or not event.pressed or event.echo:
		return
	if event.keycode == KEY_EQUAL or event.keycode == KEY_KP_ADD:
		zoom_want = clampf(zoom_want * ZOOM_STEP, ZOOM_MIN, ZOOM_MAX)
		return
	if event.keycode == KEY_MINUS or event.keycode == KEY_KP_SUBTRACT:
		zoom_want = clampf(zoom_want / ZOOM_STEP, ZOOM_MIN, ZOOM_MAX)
		return
	if event.keycode == KEY_R:
		zoom_want = 1.0
		return
	if event.keycode == KEY_I:
		# The ship's numbers: how much hull is left, out of how much.
		show_info = not show_info
		hud.queue_redraw()
		return
	if event.keycode == KEY_G:
		# The gun overlay: arcs, bearings and dispersion. A reading instrument
		# rather than a HUD, so it is on a key and starts off. It is drawn by the
		# front layer, which is the one that has the camera's own transform.
		show_guns = not show_guns
		glow_front.guns = show_guns
		return
	if _key_debug:
		# The raw return value and the buffer contents, not just the boolean: a
		# zero from the bridge and a zero *inside* the record mean different
		# things — the first is the bridge refusing to answer, the second is the
		# simulation saying there is no decision to make.
		var cs_ret := sim.card_state(_probe_i)
		print("hulkfall: key %d card_state=%d choosing=%d cards=%d lvl=%d owed=%d focused=%s" % [event.keycode,
				cs_ret, _probe_i[0], _probe_i[1], _probe_i[2], _probe_i[3],
				DisplayServer.window_is_focused()])
	if outcome_reached() and (event.keycode == KEY_ENTER or event.keycode == KEY_SPACE):
		hangar.open()
		get_viewport().set_input_as_handled()
		return

	# The upgrade screen, answered with 1, 2 or 3.
	#
	# It could be answered in a screenshot run and not in a real one: card_choose
	# was wired into the --hold path and nowhere else, so a player who was offered
	# a card had no way to take one. The run stopped there, and every complaint
	# that followed — no upgrades, no progress — was downstream of it.
	# The mount picker answers first: it can be up over a card screen or over a
	# chest, and while a weapon is waiting for a mount it owns the number row.
	if running and sim != null:
		if sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
			var mount := -1
			if event.keycode >= KEY_1 and event.keycode < KEY_1 + 6:
				mount = event.keycode - KEY_1
			elif event.keycode >= KEY_KP_1 and event.keycode < KEY_KP_1 + 6:
				mount = event.keycode - KEY_KP_1
			if mount >= 0:
				sim.fit_place(mount)
				get_viewport().set_input_as_handled()
			elif event.keycode == KEY_0 or event.keycode == KEY_KP_0 or event.keycode == KEY_ESCAPE:
				# The refusal, on the screen a full fit cannot leave any other
				# way: every mount offered replaces a gun.
				sim.decline()
				get_viewport().set_input_as_handled()
			return

	if running and sim != null:
		if sim.card_state(_probe_i) > 0 and _probe_i[0] != 0:
			var pick := -1
			if event.keycode == KEY_1 or event.keycode == KEY_KP_1:
				pick = 0
			elif event.keycode == KEY_2 or event.keycode == KEY_KP_2:
				pick = 1
			elif event.keycode == KEY_3 or event.keycode == KEY_KP_3:
				pick = 2
			if pick >= 0:
				sim.card_choose(pick)
				get_viewport().set_input_as_handled()
			elif event.keycode == KEY_0 or event.keycode == KEY_KP_0 or event.keycode == KEY_ESCAPE:
				sim.decline()
				get_viewport().set_input_as_handled()

	# The chest and the module picker, which had no key at all.
	#
	# chest_confirm was wired into the --hold path and nowhere else — the same
	# mistake card_choose had, in the same file, one screen further on. A chest
	# came up and stayed up: the reveal could be watched and never answered, and
	# the run stopped there. The user's words were that the window for getting a
	# level or choosing a module does not close during play.
	#
	# A number picks a slot when the screen is asking for one, and otherwise
	# hurries the reveal along or closes it. Enter and space only ever hurry or
	# close, because choosing a module is a decision and it should not be made
	# by the key that means "carry on".
	if running and sim != null:
		if sim.chest_state(_probe_f, _probe_i) > 0 and _probe_i[0] != 0:
			var choosing: bool = _probe_i[2] != 0
			var slot := -1
			if event.keycode == KEY_1 or event.keycode == KEY_KP_1:
				slot = 0
			elif event.keycode == KEY_2 or event.keycode == KEY_KP_2:
				slot = 1
			elif event.keycode == KEY_3 or event.keycode == KEY_KP_3:
				slot = 2
			elif event.keycode == KEY_4 or event.keycode == KEY_KP_4:
				slot = 3
			elif event.keycode == KEY_5 or event.keycode == KEY_KP_5:
				slot = 4
			elif event.keycode == KEY_6 or event.keycode == KEY_KP_6:
				slot = 5
			# Typed on purpose: `:=` on a comparison continued across a line
			# does not infer, and the failure is a parse error that stops the
			# whole script loading — which looks like the game hanging, not
			# like a syntax mistake, because nothing runs far enough to say so.
			var carry_on: bool = event.keycode == KEY_ENTER or event.keycode == KEY_KP_ENTER or \
					event.keycode == KEY_SPACE
			if choosing:
				# Six mounts, six keys. The picker's own screen answers first
				# (above), so this is the path for a chest that is asking for a
				# mount while the picker is somehow not up — the answer is the
				# same either way, and it is the chest that resolves it.
				if slot >= 0:
					sim.chest_confirm(slot)
					get_viewport().set_input_as_handled()
			elif slot >= 0 or carry_on:
				sim.chest_confirm(0)
				get_viewport().set_input_as_handled()
			elif event.keycode == KEY_0 or event.keycode == KEY_KP_0 or event.keycode == KEY_ESCAPE:
				# Refusing the chest's own reward. While a weapon is waiting for
				# a mount the picker above owns this key instead.
				sim.decline()
				get_viewport().set_input_as_handled()

	# Escape with nothing on screen: the fight stops and the door comes up.
	#
	# Every other screen in this game spends Escape on "back out of this", so a
	# player who wants to stop mid-fight presses it -- and until now that did
	# nothing whatsoever, which left closing the window as the only way to pause
	# or to leave a run. There was no pause at all: reading the chat on the other
	# half of the screen meant being shot at while typing, and the desktop's
	# close-window binding threw the run, and everything it had earned, away
	# without a word. The key means stop now, and the menu it opens is where
	# leaving lives.
	if running and sim != null and event.keycode == KEY_ESCAPE and not paused \
			and not outcome_reached() and not _screen_wants_answer() \
			and not main_menu.is_open() and not sound_sheet.is_open():
		open_pause_menu("")
		get_viewport().set_input_as_handled()

# True while a screen is waiting for an answer: the cards, the chest, or the
# mount picker. Escape belongs to those -- it is the refusal -- and asking the
# simulation is the only honest way to know, because each screen keeps its own
# state and the drawing code is not the authority on any of them.
func _screen_wants_answer() -> bool:
	if sim == null:
		return false
	if sim.fit_state(_fit_i) > 0 and _fit_i[0] != 0:
		return true
	if sim.card_state(_probe_i) > 0 and _probe_i[0] != 0:
		return true
	if sim.chest_state(_probe_f, _probe_i) > 0 and _probe_i[0] != 0:
		return true
	return false

# Stopping the fight, and starting it again.
#
# Pausing is not freezing: `_freeze` is the screenshot path's "do not advance
# another tick, the frame is evidence", and a player who pauses is going to
# resume. Both stop the stepping, which is all either of them needs -- no time
# is added to the accumulator while it holds, so the run resumes on the tick it
# stopped on.
func open_pause_menu(note: String) -> void:
	paused = true
	if main_menu:
		main_menu.open_pause(note)
	if _key_debug:
		print("hulkfall: paused%s" % (" (" + note + ")" if note != "" else ""))

func menu_closed() -> void:
	paused = false

# Called by the menu's QUIT. A run that is still being played ends here, and it
# ends the way a death ends -- banked, recorded, paid -- rather than being
# dropped on the floor.
func leave_game() -> void:
	if sim != null and running and banked_scrap < 0 and shot_path == "":
		if not outcome_reached() and sim.is_running():
			banked_scrap = sim.abandon_run()
			print("hulkfall: left mid-run, %d salvage banked" % banked_scrap)
		elif outcome_reached():
			banked_scrap = sim.bank_run()
	get_tree().quit(0)

# A close request is not a decision the game may take silently.
#
# auto_accept_quit is off, so this is where the window's X, the compositor's
# close-window key and anything else that asks the window to go away arrives.
# With nothing to lose it goes straight through. Mid-run it stops instead, pauses
# and puts the menu up with the reason printed on it: the run is banked from
# there if the player really does mean to leave, and a close that arrived by
# accident costs one keypress and nothing else.
func _notification(what: int) -> void:
	if what != NOTIFICATION_WM_CLOSE_REQUEST:
		return
	if shot_path != "" or not running or sim == null or outcome_reached() or not sim.is_running():
		if sim != null and running and shot_path == "" and banked_scrap < 0 and outcome_reached():
			banked_scrap = sim.bank_run()
		get_tree().quit(0)
		return
	open_pause_menu("the window was asked to close — QUIT leaves and keeps the salvage, ESC goes back")

# Called by the main menu. Kept here rather than in the menu so that the menu
# does not have to know the hangar exists, let alone how to open it.
# Same reason as open_hangar: the menu reports a choice, the scene decides what
# that means.
func open_menu() -> void:
	if main_menu:
		main_menu.open()

func open_sound_sheet() -> void:
	if sound_sheet:
		sound_sheet.open()

func open_hangar() -> void:
	if hangar:
		hangar.open()

func restart_run() -> void:
	if sim.is_running():
		sim.stop()
	textures.clear()
	tex_version.clear()
	tex_seen.clear()
	membranes.clear()
	frame = 0
	accumulator = 0.0
	run_index += 1
	# The new run gets a fresh simulation with the bot armed again, so the
	# handover flag has to go back with it. It did not, and that is the whole
	# bug: take the controls once, and from the next run onward `manual` was
	# still true, so reset_input() was never called again, the C side's bot
	# stayed "duel", and bot_input() overwrote the player's axes every tick
	# before tick_player() could read them. The ship flew itself and nothing
	# the player did reached it — and it looked exactly like the handover never
	# happening, which is why I spent two fixes on the wrong end of it.
	manual = false
	banked_scrap = -1
	if not sim.start_meta(seed_value + run_index, bot, 1600):
		push_error("hulkfall: run failed to start: %s" % sim.last_error())
		return
	# Every run, not just the first: a run without this answers its own cards.
	sim.set_interactive(run_interactive())
	_assert_run_modes()
	running = true
	_freeze = false
	_shot_grace = 3

# Whether this process is being played or driven.
#
# One answer, and the run that was started without it answered its own level-up
# cards. `set_interactive` lives in screens.bind(), and bind() is called once —
# on the run that starts from the menu. A run started after a death goes through
# `sim.start_meta` and never touched it, so from the second run onward the
# simulation resolved its own cards from its seeded stream: the three cards were
# drawn for one frame, the sim picked one for the player, and the screen stayed
# on top of a live battle answering no keys at all. That is the "the choice of
# three is broken" report, three times over — and it only ever happened after a
# death, which is why nothing I tested from a fresh start could see it.
func run_interactive() -> bool:
	return shot_path == "" or hold != ""

# Says so, loudly, if a run that should be waiting for a player is not.
#
# The failure this catches is silent by construction: the simulation answers its
# own cards, so nothing errors, nothing stops, and the only symptom is a card
# screen that does not answer — which reads as a broken choice, not as a flag
# that was never set. verify.sh treats any `ERROR: hulkfall:` in a render log as
# a failure, so this cannot come back quietly.
func _assert_run_modes() -> void:
	if run_interactive() and not sim.interactive():
		push_error("hulkfall: this run is not interactive — it will answer its own cards")

func outcome_reached() -> bool:
	return running and floats.size() > HulkfallBattle.H_OUTCOME and int(floats[HulkfallBattle.H_OUTCOME]) != 0

# Waits a few frames before saving: the sprite textures are uploaded during the
# first update, and the glow needs a frame to settle. Saving on frame one would
# produce an image of a working game mid-setup and make it look broken.
func _maybe_save_shot() -> void:
	# One save per run, and the flag goes up before the first await.
	#
	# This function is async — it waits for the frame to be drawn — and `_process`
	# runs again while it waits, which called it a second time. The second call
	# reached the save after the first had cleared `shot_path`, so every render
	# printed `Can't save PNG at path: ''` and `could not write  (7)`. Harmless,
	# and exactly the kind of noise that hides a real error in a log.
	_shot_grace -= 1
	if _shot_grace > 0:
		return
	# The flag goes up only once the grace has run out: the countdown needs one
	# call per frame, so a guard above it stops the save from ever happening.
	if _shot_taken:
		return
	_shot_taken = true
	if blast_radius > 0.0:
		# Same reason as the styles parade: through the simulation, so both
		# builds stage the identical explosion and the two frames are
		# comparable particle for particle.
		var radius := blast_radius
		blast_radius = 0.0
		var n := sim.stage_blast(radius, blast_strength, blast_age)
		print("hulkfall: staged a %.0f-unit blast at %.2fs (%d particles)" % [radius, blast_age, n])
		sim.snapshot(floats, ints, int(caps[0]), int(caps[1]))
		_sync_sprites()
		_sync_hulls()
		debris_layer.queue_redraw()
		ships_layer.queue_redraw()
		glow_behind.queue_redraw()
		glow_front.queue_redraw()
		await RenderingServer.frame_post_draw
	if stage_styles:
		# Through the simulation, so the rounds are the same ones the C build
		# stages and the two frames are comparable shape for shape.
		stage_styles = false
		var placed := sim.stage_weapon_styles()
		print("hulkfall: staged %d weapon looks" % placed)
		sim.snapshot(floats, ints, int(caps[0]), int(caps[1]))
		_sync_sprites()
		_sync_hulls()
		debris_layer.queue_redraw()
		ships_layer.queue_redraw()
		glow_behind.queue_redraw()
		glow_front.queue_redraw()
		await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	var img := get_viewport().get_texture().get_image()
	var err := img.save_png(shot_path)
	if err != OK:
		printerr("hulkfall: could not write %s (%d)" % [shot_path, err])
	else:
		print("hulkfall: wrote %s (%dx%d)" % [shot_path, img.get_width(), img.get_height()])
	_freeze = true
	shot_path = ""
	get_tree().quit(0)

# Walking the sprite table and re-uploading whatever moved. Only handles a ship
# is actually wearing are touched, so this is a handful of comparisons per frame
# and a texture upload only when something was shot.
# Hands the hulls their light for this frame. The list is built by the draw layer
# because that is where the section offsets live; this only passes it on.
func _sync_hulls() -> void:
	if hull_field == null:
		return
	# The wreckage first: it is drawn under the hulls, and its nodes take their
	# places from the same snapshot the hulls do. Guarded on the field being
	# visible so the `low` profile pays nothing for it — a pool that is stepped
	# every frame for a field nobody can see is a cost with no picture.
	if debris_field != null and debris_field.visible:
		debris_field.sync()
	# Typed explicitly: the layer is held as a plain Node2D, so the call's return
	# type is not known here and `:=` cannot infer it.
	var n: int = ships_layer.gather_lights()
	hull_field.sync(ships_layer.light_pos, ships_layer.light_col, ships_layer.light_radius, n, _blast_flood())

# The single brightest blast front on the field, as a position and a strength,
# for the flood of light it throws on every hull near it. Zero strength when
# there is none, which is what switches the term off in the shader.
#
# The front and not the fireball, because the front is the thing that has a real
# radius and a real lifetime in the simulation; the fireball is a cloud of
# particles and asking it how big it is means asking how big the biggest particle
# is, which is a different question with a different answer every frame.
func _blast_flood() -> Vector3:
	var at := shock_at(floats)
	var n := int(floats[H_N_SHOCKS])
	var best := 0.0
	var out := Vector3.ZERO
	for k in n:
		var b := at + k * SH_SHOCK
		var life_max := maxf(floats[b + SK_LIFE_MAX], 0.001)
		var age := 1.0 - floats[b + SK_LIFE] / life_max
		# Brightest at the start and gone by the end: a front that has run out
		# of radius has also run out of light.
		var strength := (1.0 - age) * (1.0 - age) * clampf(floats[b + SK_MAX_RADIUS] / 260.0, 0.0, 1.6)
		if strength > best:
			best = strength
			out = Vector3(floats[b + SK_X], floats[b + SK_Y], strength)
	return out

func _sync_sprites() -> void:
	var n_ships := int(floats[H_N_SHIPS])
	var ships_at := SH_HEADER + SH_CAMERA + SH_STATS
	for s in n_ships:
		var base := ships_at + s * SH_SHIP
		_touch_sprite(ints[i_ships + s * SI_STRIDE + SI_SPRITE], floats[base + SH_WORLD_PER_PX])
	# Debris wears cut-out pieces of a hull, and a hull's outline says nothing
	# about the shape of one of its own shards — so debris is touched without a
	# scale, which is how `_touch_sprite` is told not to build a field for it.
	var n_debris := int(floats[H_N_DEBRIS])
	for d in n_debris:
		_touch_sprite(ints[i_debris + d * SDI_STRIDE], 0.0)
	if frame % 180 == 0:
		_prune_textures()

# The same, for a caller that is not this file: a mount's patch is fetched by the
# layer that draws it, and `_touch_sprite` is where a sprite becomes a texture.
func touch_sprite(handle: int, world_per_px := 0.0) -> void:
	_touch_sprite(handle, world_per_px)

func _touch_sprite(handle: int, world_per_px := 0.0) -> void:
	tex_seen[handle] = frame
	if handle <= 0:
		return
	if not sim.sprite_meta(handle, meta_buf):
		return
	var version := int(meta_buf[2])
	if tex_version.get(handle, -1) == version and textures.has(handle):
		return
	var w := int(meta_buf[0])
	var h := int(meta_buf[1])
	if w <= 0 or h <= 0:
		return
	sprite_buf.resize(w * h * 4)
	if not sim.sprite_pixels(handle, sprite_buf):
		return
	var img := Image.create_from_data(w, h, false, Image.FORMAT_RGBA8, sprite_buf)
	if img == null:
		return
	# A hull sprite is drawn at roughly two fifths of its baked size, and a
	# minified sprite sampled without mipmaps is the speckle the ships have been
	# wearing: every other pixel of an edge picked or dropped depending on where
	# the hull happens to be that frame, so the plating crawls as a ship moves
	# and the detail that is in the artwork is not what reaches the screen.
	#
	# Only for hulls. A debris shard is drawn at its own scale and mipmapping it
	# would cost memory for a texture that is never minified; `world_per_px` is
	# the argument that already tells the two apart. The normal map gets the same
	# treatment below, for the same reason.
	if world_per_px > 0.0:
		img.generate_mipmaps()
	# A handle is not a sprite, it is a slot, and slots are reused by things that
	# are not the same size. Wreckage is the case that made this visible: every
	# shard is cut out of a hull at its own dimensions and put in the first free
	# slot of the debris pool, so `HF_SPRITE_DEBRIS_BASE + i` is one size this
	# second and another the next. A ship's own damaged sprite recycles the same
	# way when an enemy dies and its pool slot is handed to a different class.
	#
	# `ImageTexture.update()` refuses an image whose size differs from the
	# texture's. It does not resize and it does not throw: it prints an error and
	# leaves the old pixels in place — so the shard is drawn as whatever shard
	# used that slot before it, at that shard's dimensions. The error line ran on
	# most frames of every run and had been read as noise.
	#
	# So a size change is a new texture, not an update. The membrane goes with it,
	# because a contour traced around the old hull is the wrong shape for the new
	# one and the emitter would project a shield onto a ship that is not there.
	var tex: ImageTexture = textures.get(handle)
	if tex == null or tex.get_width() != w or tex.get_height() != h:
		textures[handle] = ImageTexture.create_from_image(img)
		membranes.erase(handle)
		extents.erase(handle)
	else:
		tex.update(img)
	# The relief the hull was baked with, if it has one. Uploaded once per
	# handle: it is derived from the module grid, which does not change when a
	# ship is shot, so unlike the artwork it has no version to track.
	if not normals.has(handle):
		sprite_buf.resize(w * h * 4)
		var got_normal: bool = sim.sprite_normal(handle, sprite_buf)
		if _normal_debug:
			print("hf: normal handle ", handle, " ", w, "x", h, " ok=", got_normal)
		if got_normal:
			var nimg := Image.create_from_data(w, h, false, Image.FORMAT_RGBA8, sprite_buf)
			if nimg != null:
				normals[handle] = ImageTexture.create_from_image(nimg)
				if _normal_debug and _normal_dumps < 4:
					nimg.save_png("res://shots/dbg-normal-%d.png" % handle)
					_normal_dumps += 1
		sprite_buf.resize(0)
	# The module grid behind those pixels. Re-read on every version move, which
	# is every time the hull is hit: the mask is what the shader draws the wound
	# from, so a mask that lagged the artwork would show a repaired ship for a
	# frame. When the C side has none — debris, and anything else that is not a
	# hull — the handle is filed as empty and the shader goes back to guessing
	# the edge from the sprite's own alpha.
	_touch_mask(handle)
	# Built on the first upload for a handle and never again, so a hit — which
	# re-uploads the artwork — costs nothing here. The first upload of a design's
	# handle is its pristine sprite, which is the shape the emitter was built to
	# project.
	if world_per_px > 0.0 and not membranes.has(handle):
		membranes[handle] = SHIELD.membrane_from_image(img, world_per_px)
		# The hull's own artwork extent, from the same pass over the same alpha.
		# The plumes need it: `length` says how long the *design* is, not where
		# the picture of it stops, and the difference is the whole reason the
		# flames were invisible — drawn inside the hull, under the hull.
		extents[handle] = SHIELD.hull_extent(img, world_per_px)
	tex_version[handle] = version

# The most living modules a hull has been seen with, per sprite handle.
#
# The colour bleed needs a denominator and the snapshot does not carry one: the
# design's module count is C's, and a hull at full health deliberately has no
# mask to read it from. The highest count seen so far is the honest stand-in —
# a hull is never seen with more modules than it was built with, and the first
# frame it appears is the frame it is whole.
var hull_peaks := {}

func hull_peak(handle: int) -> float:
	return float(hull_peaks.get(handle, 0))

# Called once a frame per hull, before the colour bleed asks for the peak. A hull
# is never seen with more modules than it was built with and the first frame it
# appears is the frame it is whole, so the highest count seen is the denominator
# the fraction needs.
func note_hull_alive(handle: int, alive: int) -> void:
	if alive > int(hull_peaks.get(handle, 0)):
		hull_peaks[handle] = alive

# The undamaged artwork of a design, keyed by the design's own index.
#
# This is the other half of the GPU damage path: the sprite a hull wears has been
# repainted by C around every hole it has taken, so it cannot say what was there
# before. The design's own sprite can, and it is one texture shared by every ship
# of that design rather than one per hull.
#
# Uploaded on demand and never re-uploaded: a design's pristine artwork does not
# change when a ship wearing it is shot. Keyed by index rather than by handle,
# because a design's handle and its index are two different numbers and the
# snapshot carries the index.
var pristine := {}

func pristine_sprite(design_idx: int) -> Texture2D:
	if design_idx < 0:
		return null
	# `has` rather than `get() != null`: a design with no artwork — the player's
	# own drawn hull among them, and every design the C side has not baked — is
	# cached as a null and must not be asked for again on every frame of the run.
	if pristine.has(design_idx):
		return pristine[design_idx]
	var meta := PackedInt32Array()
	meta.resize(4)
	if not sim.design_sprite(design_idx, meta, PackedByteArray()):
		pristine[design_idx] = null
		return null
	var w := int(meta[0])
	var h := int(meta[1])
	if w <= 0 or h <= 0:
		pristine[design_idx] = null
		return null
	var need := w * h * 4
	if mask_buf.size() < need:
		mask_buf.resize(maxi(MASK_BUF_CAP, need))
	if not sim.design_sprite(design_idx, meta, mask_buf):
		pristine[design_idx] = null
		return null
	var img := Image.create_from_data(w, h, false, Image.FORMAT_RGBA8, mask_buf.slice(0, need))
	if img == null:
		pristine[design_idx] = null
		return null
	var tex := ImageTexture.create_from_image(img)
	pristine[design_idx] = tex
	return tex

# Reads a hull's module grid out of the simulation and turns it into a texture.
#
# Two C calls, in this order, because the size of the grid is not known until
# the first one answers: the metadata is asked for with a null buffer, the
# buffer is sized, and then the bytes are asked for. `sim_pixels_for` on the C
# side is what makes the second call cheap enough to do here at all.
func _touch_mask(handle: int) -> void:
	var meta := PackedInt32Array()
	meta.resize(MASK_META_CAP)
	if not sim.sprite_mask(handle, meta, PackedByteArray()):
		# Not a hull, or a hull whose grid has not been built yet: it keeps no
		# mask, and any it had is dropped so the shader cannot draw last ship's
		# wound on this one when a slot is recycled.
		masks.erase(handle)
		mask_geom.erase(handle)
		return
	var gw := int(meta[0])
	var gh := int(meta[1])
	if gw <= 0 or gh <= 0:
		return
	var need := gw * gh * 4
	# Grown once and reused: the biggest grid in the game is 28 by 28, and this
	# is checked rather than assumed because a design that outgrew the cap would
	# otherwise be truncated by C — silently, as a grid with holes in it.
	if mask_buf.size() < need:
		mask_buf.resize(maxi(MASK_BUF_CAP, need))
	if not sim.sprite_mask(handle, meta, mask_buf):
		return
	var img := Image.create_from_data(gw, gh, false, Image.FORMAT_RGBA8, mask_buf.slice(0, need))
	if img == null:
		return
	# Point filtered on purpose: a cell is a hard edge between one module and the
	# next, and the wound the shader draws lives on that edge. Mipmaps would blur
	# it into a gradient, which is the opposite of what this is for.
	var tex: ImageTexture = masks.get(handle)
	if tex != null and tex.get_width() == gw and tex.get_height() == gh:
		tex.update(img)
	else:
		masks[handle] = ImageTexture.create_from_image(img)
	# The shader needs to know where the grid sits in the artwork and how big a
	# cell is. Both are C's constants, not this script's: HF_SPRITE_MARGIN and
	# HF_PX_PER_CELL describe how the art is baked, and a second copy of them
	# here is a second copy to keep in step.
	# The sign of `px_per_cell` is how C says "something on this hull has been
	# hit": a hull at full health needs two texture samples to draw its damage
	# and a wounded one needs seven, and most of the field is intact most of the
	# time. The value itself is a constant of the art and is never negative.
	var hurt := int(meta[3]) < 0
	mask_geom[handle] = Vector4(gw, gh, float(meta[2]), float(absi(int(meta[3]))))
	if hurt:
		mask_geom[handle].w = -mask_geom[handle].w

# The field a hull wears, in hull-local world units. Empty when the hull has no
# sprite of its own yet, which cannot happen for a ship the draw layer can see:
# `_sync_sprites` runs before the canvas is redrawn, so every handle a frame
# draws has been through `_touch_sprite` at least once.
# The opaque half-width and the distance to the aft edge of a hull's artwork, in
# world units. Vector2.ZERO for anything that has not been through the uploader,
# which includes every debris shard — they are touched with a scale of zero on
# purpose. See shield_fx.gd::hull_extent.
func hull_extent(handle: int) -> Vector2:
	return extents.get(handle, Vector2.ZERO)

func shield_membrane(handle: int) -> PackedVector2Array:
	var m = membranes.get(handle)
	if m == null:
		return PackedVector2Array()
	return m

func _prune_textures() -> void:
	var dead := []
	for handle in textures:
		if frame - int(tex_seen.get(handle, -100000)) > 300:
			dead.append(handle)
	for handle in dead:
		textures.erase(handle)
		tex_version.erase(handle)
		# The relief goes with the artwork it belongs to. It is re-uploaded from
		# the simulation the next time that handle is used, which costs one call
		# and keeps the two tables the same shape — a normal map kept after its
		# sprite was pruned is a texture nothing can ever ask for again.
		normals.erase(handle)
		tex_seen.erase(handle)
		membranes.erase(handle)
		extents.erase(handle)

func _update_camera(delta: float) -> void:
	camera.position = Vector2(floats[CAM + C_X], floats[CAM + C_Y])
	# The camera's own offset carries the shake, so the world moves under a
	# steady interface rather than the interface shaking with it.
	var shake := floats[CAM + C_SHAKE]
	if shake > 0.001:
		var phase := floats[CAM + C_TIME] * 47.0
		camera.offset = Vector2(sin(phase * 1.7), cos(phase * 2.3)) * shake * 26.0
	else:
		camera.offset = Vector2.ZERO
	# Eased, and with the same curve whatever the frame rate: the exponential
	# form is what makes a quarter of a second of settling come out at sixty
	# frames and at six hundred alike.
	var settle := 1.0 - exp(-14.0 * delta)
	zoom_gain = lerpf(zoom_gain, zoom_want, settle)
	if absf(zoom_gain - zoom_want) < 0.0005:
		zoom_gain = zoom_want
	var z := floats[CAM + C_ZOOM] * zoom_gain
	camera.zoom = Vector2(z, z)

func _update_sky() -> void:
	var mat := sky.material as ShaderMaterial
	if mat == null:
		return
	mat.set_shader_parameter("cam_pos", Vector2(floats[CAM + C_X], floats[CAM + C_Y]))
	mat.set_shader_parameter("t", floats[CAM + C_TIME])
	mat.set_shader_parameter("view_size", get_viewport_rect().size)
	mat.set_shader_parameter("sky_gain", sky_gain)
	# The fronts, for the lensing. Brightest first, and only the ones big enough
	# to see: a shell's front is a few units across and bending the sky around it
	# would be a wobble in the background with nothing to explain it.
	var at := shock_at(floats)
	var n := int(floats[H_N_SHOCKS])
	var recs := []
	for k in n:
		var b := at + k * SH_SHOCK
		var radius := floats[b + SK_RADIUS]
		if radius < 24.0:
			continue
		var life_max := maxf(floats[b + SK_LIFE_MAX], 0.001)
		recs.append([floats[b + SK_DAMAGE] * (floats[b + SK_LIFE] / life_max),
				floats[b + SK_X], floats[b + SK_Y], radius,
				1.0 - floats[b + SK_LIFE] / life_max])
	recs.sort_custom(func(a, c): return a[0] > c[0])
	# Padded to the length the shader declares, for the same reason the light
	# arrays are: Godot rejects a uniform array whose size disagrees with the
	# declaration, and `shock_n` is what tells the shader how many are real.
	var n_shock := mini(recs.size(), 6)
	var shocks := PackedVector3Array()
	var ages := PackedFloat32Array()
	shocks.resize(6)
	ages.resize(6)
	for k in n_shock:
		shocks[k] = Vector3(recs[k][1], recs[k][2], recs[k][3])
		ages[k] = recs[k][4]
	mat.set_shader_parameter("shock_n", n_shock)
	mat.set_shader_parameter("shock", shocks)
	mat.set_shader_parameter("shock_age", ages)

# ── input ────────────────────────────────────────────────────────────────────
#
# Real mouse aim and strafing, which the original never had: it printed MOUSE
# AIM on the HUD and then flew the ship with a bot. The ship's nose follows the
# pointer and WASD moves it independently, so the two are decoupled exactly the
# way a twin-stick shooter decouples them.
#
# The moment the player touches anything, the bot is switched off for the rest
# of the run. Before that, the run flies itself, which is what makes an
# unattended window behave like the deterministic headless runs the balance
# numbers were measured on.
# The mouse in world units, kept so a nudge can be told from a decision.
var manual_mouse := Vector2.ZERO

func sample_input() -> void:
	var thrust := Vector2.ZERO
	var turn := 0.0
	if Input.is_key_pressed(KEY_W) or Input.is_key_pressed(KEY_UP):
		thrust.y -= 1.0
	if Input.is_key_pressed(KEY_S) or Input.is_key_pressed(KEY_DOWN):
		thrust.y += 1.0
	# A/D slide the hull sideways, which is what they have always done here and
	# what every ship but one expects. The same keys also send the turn axis, and
	# the simulation listens to it **only** for a ship built around barbettes: a
	# broadside fights where it is pointed, so for that one hull A/D turn it and
	# the pointer is a gun aim. Everyone else keeps the twin-stick handling —
	# strafe on A/D, nose follows the pointer — and Q/E strafe as a second pair
	# of keys, because a hull that turns with A/D has nowhere else to slide.
	if Input.is_key_pressed(KEY_A) or Input.is_key_pressed(KEY_LEFT):
		thrust.x -= 1.0
		turn -= 1.0
	if Input.is_key_pressed(KEY_D) or Input.is_key_pressed(KEY_RIGHT):
		thrust.x += 1.0
		turn += 1.0
	if Input.is_key_pressed(KEY_Q):
		thrust.x -= 1.0
	if Input.is_key_pressed(KEY_E):
		thrust.x += 1.0

	var firing := Input.is_mouse_button_pressed(MOUSE_BUTTON_LEFT) or Input.is_key_pressed(KEY_SPACE)

	# Moving the mouse is also taking the controls, and it was not.
	#
	# Handover used to need a key or a shot, so a player who reached for the
	# pointer — which is what the crosshair invites — went on watching a bot fly
	# the ship and concluded the controls were broken. It was the right
	# conclusion. The threshold is a few pixels because a mouse that has been
	# nudged by a pixel is not a decision.
	# Both the handover test and the aim come off the viewport now.
	#
	# `world.get_global_mouse_position()` was the previous answer and it is not
	# reliable here: the camera is a *child* of world, so world's own transform
	# is identity and what comes back is screen pixels with the camera left out.
	# A ship sitting five thousand units from the origin would then be told to
	# aim at a point near the canvas origin.
	#
	# The screen position cannot be ambiguous — it is what the pointer is — and
	# the world position is that run through the inverse of the canvas
	# transform, which is the transform the camera actually contributes.
	var vp := get_viewport()
	var screen := vp.get_mouse_position()
	var mouse := vp.get_canvas_transform().affine_inverse() * screen
	if not manual:
		var moved := manual_mouse != Vector2.ZERO and screen.distance_to(manual_mouse) > 3.0
		manual_mouse = screen
		if thrust != Vector2.ZERO or firing or moved:
			manual = true
			sim.reset_input()
			# One line, once, on the frame the controls change hands. It is the
			# only way to tell from a terminal whether the input is reaching the
			# game at all: everything past this point looks the same whether the
			# handover happened or never did.
			print("hulkfall: controls handed to the player (thrust %.0f,%.0f firing %s moved %s, pointer %s)"
					% [thrust.x, thrust.y, firing, moved, screen])
		else:
			return

	sim.set_input(thrust.x, thrust.y, mouse.x, mouse.y, firing, turn)

# ── drawing ──────────────────────────────────────────────────────────────────

func ship_texture(handle: int) -> Texture2D:
	return textures.get(handle)

# Draws a hull. `center` is in world units, `rot` in degrees, and the sprite is
# scaled so that one of its pixels is `world_per_px` world units — the same
# relationship the C renderer uses, so a ship is the same size on screen as it
# was before the port.
func draw_ship(c: CanvasItem, tex: Texture2D, center: Vector2, rot_deg: float, world_per_px: float, tint: Color) -> void:
	if tex == null:
		return
	var w := tex.get_width() * world_per_px
	var h := tex.get_height() * world_per_px
	c.draw_set_transform(center, deg_to_rad(rot_deg), Vector2.ONE)
	_rect = Rect2(-w * 0.5, -h * 0.5, w, h)
	c.draw_texture_rect(tex, _rect, false, tint)
	c.draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)
