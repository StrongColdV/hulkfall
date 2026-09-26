# hf_layout.gd — the snapshot layout, GENERATED from ext/hf_bridge.h.
#
# Do not edit. Run `make layout` in godot/ext after changing the C header, and
# `make check-layout` to confirm this file is current.
#
# The simulation writes a flat array of floats and a parallel array of ints, and
# this file is how GDScript reads them. It is generated rather than written by
# hand because the two copies drifted once already: the shot record gained a
# fourth colour component in C and the reader kept a stride of three, so every
# projectile field after the colour was read one float late. The visible result
# was a glow quad the size of the screen. A generator is cheaper than that.
class_name HfLayout
extends RefCounted


# HF_SNAP
const HF_SNAP_CAMERA := 8
const HF_SNAP_DEBRIS := 9
const HF_SNAP_DRONE := 6
const HF_SNAP_FLASH := 12
const HF_SNAP_FX := 12
const HF_SNAP_HEADER := 18
const HF_SNAP_LOOT := 5
const HF_SNAP_MAX_FLASH := 40
const HF_SNAP_MAX_STRIKE := 32
const HF_SNAP_RIPPLE := 4
const HF_SNAP_SHIP := 26
const HF_SNAP_SHOCK := 8
const HF_SNAP_SHOT := 14
const HF_SNAP_SHOTFX := 10
const HF_SNAP_STATS := 21
const HF_SNAP_STRIKE := 8
const HF_SNAP_STRIKE_INT_STRIDE := 2
const HF_SNAP_VERSION := 10

# HF_SH
const HF_SH_BOSS_ALIVE := 14
const HF_SH_GROWTH := 12
const HF_SH_LEVEL := 11
const HF_SH_LEVEL_TIME := 13
const HF_SH_N_DEBRIS := 4
const HF_SH_N_DRONES := 7
const HF_SH_N_FLASH := 17
const HF_SH_N_FX := 3
const HF_SH_N_LOOT := 8
const HF_SH_N_SHIPS := 1
const HF_SH_N_SHOCKS := 5
const HF_SH_N_SHOTFX := 6
const HF_SH_N_SHOTS := 2
const HF_SH_N_STRIKE := 16
const HF_SH_ORGANIC := 15
const HF_SH_OUTCOME := 9
const HF_SH_PAUSED := 10
const HF_SH_VERSION := 0

# HF_SS
const HF_SS_ARMOR_FRAC := 3
const HF_SS_BOSSES := 9
const HF_SS_CARDS := 20
const HF_SS_CHESTS := 14
const HF_SS_CHUNKS := 8
const HF_SS_ELITES := 15
const HF_SS_HULL_FRAC := 0
const HF_SS_HULL_HP := 16
const HF_SS_HULL_HP_MAX := 17
const HF_SS_KILLS := 6
const HF_SS_LEVEL := 4
const HF_SS_MODS_DESTROYED := 7
const HF_SS_N_WEAPONS := 12
const HF_SS_PENDING_LEVELS := 13
const HF_SS_PHASE_POWER := 11
const HF_SS_SHIELD_FRAC := 1
const HF_SS_SHIELD_HP := 18
const HF_SS_SHIELD_HP_MAX := 19
const HF_SS_SHIELD_STATE := 2
const HF_SS_SURVIVED := 10
const HF_SS_XP_FRAC := 5

# HF_SC
const HF_SC_BANNER := 7
const HF_SC_FLASH := 4
const HF_SC_RUN_TIME := 6
const HF_SC_SHAKE := 3
const HF_SC_TIME := 5
const HF_SC_X := 0
const HF_SC_Y := 1
const HF_SC_ZOOM := 2

# HF_SSH
const HF_SSH_BEAM := 18
const HF_SSH_BURN := 12
const HF_SSH_DRIVE := 24
const HF_SSH_FLASH := 11
const HF_SSH_FUSE := 22
const HF_SSH_HULL_FRAC := 10
const HF_SSH_LENGTH := 17
const HF_SSH_MANOEUVRE := 23
const HF_SSH_RADIUS := 14
const HF_SSH_ROT := 2
const HF_SSH_SCALE := 3
const HF_SSH_SHIELD_BREAK := 20
const HF_SSH_SHIELD_FRAC := 9
const HF_SSH_SHIELD_MAX := 21
const HF_SSH_SHIELD_STATE := 8
const HF_SSH_SPAWN_ANIM := 13
const HF_SSH_STEER := 25
const HF_SSH_TINT_A := 7
const HF_SSH_TINT_B := 6
const HF_SSH_TINT_G := 5
const HF_SSH_TINT_R := 4
const HF_SSH_VX := 15
const HF_SSH_VY := 16
const HF_SSH_WORLD_PER_PX := 19
const HF_SSH_X := 0
const HF_SSH_Y := 1

# HF_SSI
const HF_SSI_DESIGN := 3
const HF_SSI_FACTION := 4
const HF_SSI_FLAGS := 1
const HF_SSI_INT_STRIDE := 8
const HF_SSI_MATERIAL := 6
const HF_SSI_MODS_ALIVE := 7
const HF_SSI_SIZE := 5
const HF_SSI_SPRITE := 0
const HF_SSI_TIER := 2

# HF_SP
const HF_SP_A := 9
const HF_SP_B := 8
const HF_SP_G := 7
const HF_SP_KIND := 12
const HF_SP_LIFE := 11
const HF_SP_PX := 2
const HF_SP_PY := 3
const HF_SP_R := 6
const HF_SP_RADIUS := 10
const HF_SP_SPIN := 13
const HF_SP_VX := 4
const HF_SP_VY := 5
const HF_SP_X := 0
const HF_SP_Y := 1

# HF_SPI
const HF_SPI_DAMAGE := 2
const HF_SPI_FROM_PLAYER := 0
const HF_SPI_KIND := 1
const HF_SPI_STYLE := 3

# HF_SF
const HF_SF_A := 7
const HF_SF_B := 6
const HF_SF_G := 5
const HF_SF_GROWTH := 11
const HF_SF_LIFE := 9
const HF_SF_LIFE_MAX := 10
const HF_SF_R := 4
const HF_SF_SIZE := 8
const HF_SF_VX := 2
const HF_SF_VY := 3
const HF_SF_X := 0
const HF_SF_Y := 1

# HF_SFI
const HF_SFI_KIND := 0

# HF_SM
const HF_SM_AIM := 2
const HF_SM_B := 6
const HF_SM_FIRED := 11
const HF_SM_G := 5
const HF_SM_PATTERN := 8
const HF_SM_PELLETS := 9
const HF_SM_R := 4
const HF_SM_SIZE := 3
const HF_SM_SPREAD := 10
const HF_SM_T := 7
const HF_SM_X := 0
const HF_SM_Y := 1

# HF_SD
const HF_SD_BURN := 6
const HF_SD_H := 8
const HF_SD_LIFE := 4
const HF_SD_LIFE_MAX := 5
const HF_SD_ROT := 2
const HF_SD_SCALE := 3
const HF_SD_W := 7
const HF_SD_X := 0
const HF_SD_Y := 1

# HF_SK
const HF_SK_DAMAGE := 7
const HF_SK_FLESH := 6
const HF_SK_LIFE := 4
const HF_SK_LIFE_MAX := 5
const HF_SK_MAX_RADIUS := 3
const HF_SK_RADIUS := 2
const HF_SK_X := 0
const HF_SK_Y := 1

# HF_SX
const HF_SX_A := 7
const HF_SX_B := 6
const HF_SX_G := 5
const HF_SX_LIFE := 9
const HF_SX_R := 4
const HF_SX_WIDTH := 8
const HF_SX_X0 := 0
const HF_SX_X1 := 2
const HF_SX_Y0 := 1
const HF_SX_Y1 := 3

# HF_SXI
const HF_SXI_KIND := 0

# HF_SDR
const HF_SDR_ANGLE := 2
const HF_SDR_FIRE_READY := 4
const HF_SDR_RADIUS := 3
const HF_SDR_RESERVED := 5
const HF_SDR_X := 0
const HF_SDR_Y := 1

# HF_SL
const HF_SL_B := 4
const HF_SL_G := 3
const HF_SL_R := 2
const HF_SL_X := 0
const HF_SL_Y := 1

# HF_SLI
const HF_SLI_KIND := 0
const HF_SLI_VALUE := 1

# HF_ST
const HF_ST_CLEAR := 7
const HF_ST_HP := 5
const HF_ST_LIFE := 6
const HF_ST_ROT := 4
const HF_ST_VX := 2
const HF_ST_VY := 3
const HF_ST_X := 0
const HF_ST_Y := 1

# HF_STI
const HF_STI_FROM_PLAYER := 0
const HF_STI_RESERVED := 1

# HF_PROJ
const HF_PROJ_BOLT := 4
const HF_PROJ_BULLET := 0
const HF_PROJ_DRAW := 0.45
const HF_PROJ_DRAW_KINETIC := 0.3
const HF_PROJ_KIND_COUNT := 5
const HF_PROJ_MAX := 2048
const HF_PROJ_MISSILE := 3
const HF_PROJ_SHELL := 2
const HF_PROJ_SLUG := 1
const HF_PROJ_STYLE_ARC := 4
const HF_PROJ_STYLE_BLOOM := 3
const HF_PROJ_STYLE_CHARGE := 5
const HF_PROJ_STYLE_COUNT := 7
const HF_PROJ_STYLE_DRONE := 6
const HF_PROJ_STYLE_LANCE := 2
const HF_PROJ_STYLE_NEEDLE := 1
const HF_PROJ_STYLE_PLAIN := 0

# HF_SPREAD
const HF_SPREAD_CONE := 0
const HF_SPREAD_LANCE := 6
const HF_SPREAD_PATTERN_COUNT := 8
const HF_SPREAD_RING := 1
const HF_SPREAD_RIPPLE := 5
const HF_SPREAD_SCATTER := 7
const HF_SPREAD_SPIRAL := 3
const HF_SPREAD_STAR := 2
const HF_SPREAD_SWEEP := 4

# HF_SHIELD
const HF_SHIELD_BREAK_DELAY := 6.5
const HF_SHIELD_BROKEN := 2
const HF_SHIELD_REGEN_DELAY := 3.2
const HF_SHIELD_RIPPLES := 4
const HF_SHIELD_RISING := 3
const HF_SHIELD_STRESSED := 1
const HF_SHIELD_UP := 0

# HF_SR
const HF_SR_AGE := 2
const HF_SR_LX := 0
const HF_SR_LY := 1
const HF_SR_POWER := 3

# HF_SHIPF
const HF_SHIPF_BOSS := 2
const HF_SHIPF_ELITE := 4
const HF_SHIPF_FIRING := 16
const HF_SHIPF_ORGANIC := 8
const HF_SHIPF_PLAYER := 1

# HF_FX
const HF_FX_BLOOD := 4
const HF_FX_EMBER := 2
const HF_FX_FLARE := 6
const HF_FX_FLARE_MIN := 60.0
const HF_FX_FLASH := 3
const HF_FX_ICHOR := 5
const HF_FX_INT_STRIDE := 1
const HF_FX_KIND_COUNT := 7
const HF_FX_SMOKE := 1
const HF_FX_SPARK := 0

# HF_SIZE
const HF_SIZE_CAPITAL := 4
const HF_SIZE_COUNT := 5
const HF_SIZE_CRUISER := 3
const HF_SIZE_DESTROYER := 2
const HF_SIZE_FIGHTER := 0
const HF_SIZE_FRIGATE := 1

# HF_TICK
const HF_TICK_HZ := 60

# HF_SHIP
const HF_SHIP_INT_STRIDE := 8

# HF_SHOT
const HF_SHOT_INT_STRIDE := 4

# HF_SHOTFX
const HF_SHOTFX_INT_STRIDE := 1

# HF_DEBRIS
const HF_DEBRIS_INT_STRIDE := 1

# HF_LOOT
const HF_LOOT_INT_STRIDE := 2

# HF_UI_FIT
const HF_UI_FIT_HEADER := 9
const HF_UI_FIT_STRIDE := 9

# HF_UI_GUN
const HF_UI_GUN_STRIDE := 9

# HF_UI_FIX
const HF_UI_FIX_STRIDE := 11

# derived
const HF_TICK_DT := 1.0 / HF_TICK_HZ
