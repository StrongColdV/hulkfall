# score.gd — hulkfall's music, as arithmetic.
#
# There is no music file, for the same reason there is no texture file: this
# project generates what it shows and what it plays. What follows is a score
# rather than a loop — a clock, a chord progression and a set of layers whose
# gains come out of the snapshot, so the music is a reading of the run and not
# a track played over it.
#
# Five decisions are worth recording, because each one was a fork.
#
# **It is a score, not a player of one.** The simulation already publishes a flat
# description of the fight sixty times a second. The music reads that and
# nothing else: no callbacks from the C side, no hooks in the battle, no second
# copy of anything. If the snapshot says it, the music can hear it.
#
# **No generator it does not own, and no stream at all.** The simulation is
# deterministic down to a byte and the music must not be able to touch that, so
# it draws from nothing the simulation owns. It also keeps no random stream of
# its own: the small variations that stop a part sounding like a machine are a
# hash of the step number. A running stream makes the output depend on the order
# the caller asked for blocks in, which is exactly the coupling the C side
# spends its determinism avoiding — and it would have made "render seconds 30 to
# 60" impossible to compare with "render seconds 0 to 60 and take the tail".
#
# **48 kHz, whatever the device is.** The C mixer is 48 kHz and the effect bank
# is rendered at 48 kHz. Godot resamples a stream whose rate differs from the
# device's — AudioStreamGeneratorPlayback is an AudioStreamPlaybackResampled —
# so the score has exactly one rate, the same one offline and in the game, and
# the file the tools measure is the arithmetic the game plays.
#
# **Dark on purpose.** The effects are the information in this game: a railgun
# and an explosion have to be told apart by ear. So the bed lives underneath
# them — every voice is low-passed, the whole mix is low-passed again, and a
# blast ducks it. A bed that occupies the band the player is listening in is
# worse than silence.
#
# **Nothing here is taste, because taste was not available.** The numbers in the
# palette are levels: what carries the bed, what sits under it, and what is only
# there to be noticed when it stops. They were chosen to be measurable — peak,
# RMS, spectral centroid, onset rate — and tools/measure-wav.py reports all four
# on the rendered passages before any claim is made about them.
#
# The output is interleaved stereo float and is identical for identical input,
# which is what makes any of this checkable: battle.gd's `--score` renders it to
# a WAV with no audio device involved at all.
class_name HulkfallScore
extends RefCounted

# The snapshot layout, from the generated file rather than by hand: the same
# rule draw_layer.gd learned the hard way, that an offset typed twice is an
# offset that drifts.
const L := preload("res://scripts/hf_layout.gd")
const H_N_SHIPS := L.HF_SH_N_SHIPS
const H_N_FLASH := L.HF_SH_N_FLASH
const H_N_SHOCKS := L.HF_SH_N_SHOCKS
const H_OUTCOME := L.HF_SH_OUTCOME
const H_LEVEL := L.HF_SH_LEVEL
const H_BOSS_ALIVE := L.HF_SH_BOSS_ALIVE
const H_ORGANIC := L.HF_SH_ORGANIC
const ST := L.HF_SNAP_HEADER + L.HF_SNAP_CAMERA
const S_HULL := L.HF_SS_HULL_FRAC
const S_BOSSES := L.HF_SS_BOSSES
const CAM := L.HF_SNAP_HEADER
const C_BANNER := L.HF_SC_BANNER

const RATE := 48000

# Synthesis runs a block at a time. 256 frames is 5.3 ms: fine enough that a
# note starts where the grid says it does (a sixteenth at the fastest tempo here
# is 90 ms), coarse enough that the per-block work — smoothing, voice
# bookkeeping, the chorus LFO — costs nothing next to the sample loop.
const BLOCK := 256

# ── the wavetable oscillators ────────────────────────────────────────────────
#
# A phase is a 24-bit fixed-point number: 12 bits of table index and 12 of
# fraction. Float phase was the obvious way and it is wrong at the top of a
# table — a 16384-entry table held in a float32 has 0.001 of resolution at the
# far end, so a noise stride of 1.00006 rounds to 1.0 and the "noise" becomes a
# 340 ms loop. Integers do not do that, and the wraparound is one AND.
const TSIZE := 4096
const FRAC := 12
const PHASE_MASK := (TSIZE << FRAC) - 1
const PHASE_UNIT := float(TSIZE << FRAC)
const FRAC_MASK := TSIZE - 1
const FRAC_INV := 1.0 / float(TSIZE)

# Harmonics per table. Everything here is additive from one sine table, so a
# table is exact rather than approximated; the cap keeps the top harmonic under
# Nyquist for the highest note any layer plays (about 1.1 kHz), which is why
# nothing in this file aliases. A raw saw at 1.1 kHz folds its sixteenth
# harmonic back into the middle of the mix and takes the effects' space with it.
const HARM_SAW := 16
const HARM_TRI := 15

enum Wave { SINE, TRI, SAW, PAD, BASS, ORGAN, PULSE, NOISE, NOISE_BRIGHT }
const NWAVES := 9

# ── layers ───────────────────────────────────────────────────────────────────
#
# One gain per layer, smoothed continuously and multiplied into every voice of
# that layer while it sounds. That is what makes a transition a fade rather than
# a cut: nothing starts or stops, the layer's gain walks to its new value over a
# second or two, and the notes underneath it carry on.
enum Layer { PAD, DRONE, BASS, ARP, PERC, BOSS, LEAD, DANGER, FINALE, NLAYERS }

# ── voices ───────────────────────────────────────────────────────────────────
#
# A flat pool with a stride and named offsets, like the snapshot and for the
# same reason: a Dictionary per voice is an allocation and a hash lookup inside
# the innermost loop in the project. Phases live in their own integer array
# because the pool is float.
enum {
	V_ALIVE, V_TABLE, V_LAYER, V_STEP, V_STEP_TGT, V_GLIDE,
	V_ENV, V_TARGET, V_EK, V_K_DEC, V_HOLD,
	V_AMP, V_PANL, V_PANR, V_LP, V_LPK, V_SEND,
	V_LFO_PH, V_LFO_STEP, V_LFO_DEPTH,
	V_PITCH, V_PITCH_DEC, V_SWEEP,
}
const VS := 23
const MAX_VOICES := 36
const HOLD_FOREVER := -1.0
const SILENT := 1.0e-4 # -80 dB: below the floor of everything downstream of it

# ── the palette ──────────────────────────────────────────────────────────────
#
# A level is a key, a progression and a colour. Three keys a long way apart, so
# arriving somewhere new is audible without a new instrument: the first is minor
# rock, the second is minor with a major dominant (the liturgical one), the
# third drops a major sixth into phrygian, which is the same thing the fight
# does — something that grew rather than something that was built.
#
# Chord offsets are semitones from the level root, in the level's own frame.
const PROGS := [
	[[0, 0], [-4, 1], [3, 1], [-2, 1]], # Am  F   C   G
	[[0, 0], [5, 0], [-4, 1], [7, 1]],  # Dm  Gm  Bb  A
	[[0, 0], [1, 1], [-4, 1], [-2, 1]], # F#m G   D   E
]
const LEVEL_ROOT := [45, 50, 42] # A2, D3, F#2
const CHORD_MINOR := [0, 3, 7]
const CHORD_MAJOR := [0, 4, 7]
const PAD_ORDER := [0, 2, 1] # root, fifth, third-above-the-octave

# A boss is the same music a minor third up. It is the oldest trick there is and
# it is the right one: the listener already knows the tune, and now it is in the
# wrong place.
const BOSS_TRANSPOSE := 3

# Tempo per mode, in beats per minute. Smoothed like everything else, so a fight
# that starts during a calm passage accelerates into it rather than switching.
const BPM_CALM := 76.0
const BPM_FIGHT := 104.0
const BPM_BOSS := 132.0
const BPM_SPAN := 5.0 # seconds to travel the whole range

# A bar is sixteen steps. The grid is the only clock in the file; every part is
# fired from it, which is why the layers stay together when the tempo moves.
const STEPS_PER_BAR := 16
const BARS_PER_CHORD := 2

# Step patterns, sixteen steps to the bar. A rest is -1; for the bass the number
# is a semitone offset from the chord root, for the arpeggio an index into the
# chord's own notes. Content rather than code — tuning the music means editing a
# row, the same bargain waves.c makes with the waves.
const BASS_CALM := [0, -1, -1, -1, -1, -1, -1, -1, 0, -1, -1, -1, -1, -1, -1, -1]
const BASS_FIGHT := [0, -1, -1, -1, 0, -1, -1, -1, 4, -1, -1, -1, 0, -1, -1, -1]
const BASS_BOSS := [0, -1, 0, -1, 7, -1, 0, -1, 0, -1, 0, -1, 5, -1, 7, -1]
const ARP_FIGHT := [0, -1, 2, -1, 1, -1, 2, -1, 0, -1, 2, -1, 1, -1, 3, -1]
const ARP_BOSS := [0, 2, 1, 2, 3, 2, 1, 2, 0, 2, 1, 2, 3, 4, 3, 2]
const KICK_CALM := [3, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0]
const KICK_FIGHT := [3, 0, 0, 2, 0, 0, 2, 0, 3, 0, 0, 2, 0, 0, 2, 0]
const KICK_BOSS := [3, 0, 2, 0, 3, 0, 2, 0, 3, 0, 2, 0, 3, 0, 2, 2]
const SNARE_FIGHT := [0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0]
const SNARE_BOSS := [0, 0, 0, 0, 3, 0, 1, 0, 0, 0, 0, 2, 3, 0, 1, 1]
const HAT_BOSS := [0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1]
const LEAD_BOSS := [4, 3, 1, 2] # one note per beat, on the fourth bar of every four

# ── the instruments ──────────────────────────────────────────────────────────
#
# A row per voice the score can ask for. `cut` is the voice's own one-pole
# low-pass, which is what keeps a pad a pad and a hat a hat; `send` is how much
# of it goes to the delay; `detune`/`drift` are the slow pitch movement that
# stops three sustained notes from sounding like one organ; `sweep` is a pitch
# drop in Hz at note-on, which is the whole of what makes a kick a kick.
const LD_LAYER := 0
const LD_TABLE := 1
const LD_AMP := 2
const LD_ATK := 3
const LD_REL := 4
const LD_CUT := 5
const LD_PAN := 6
const LD_SEND := 7
const LD_DETUNE := 8
const LD_DRIFT := 9
const LD_GLIDE := 10
const LD_SWEEP := 11
const LAYERS := [
	# PAD — three notes per chord, wide, slow, the floor of the bed. The release
	# is shorter than the chord it belongs to, so chords overlap instead of
	# piling up.
	[Layer.PAD, Wave.PAD, 0.115, 1.30, 2.20, 780.0, 0.55, 0.30, 0.007, 0.11, 0.0, 0.0],
	# DRONE — one sub-octave sine that is never retriggered, only glided, so the
	# floor of the music is continuous across a level change.
	[Layer.DRONE, Wave.SINE, 0.170, 1.80, 3.20, 190.0, 0.0, 0.0, 0.0, 0.0, 1.10, 0.0],
	# BASS — short, round, and the part that says how fast the music is.
	[Layer.BASS, Wave.BASS, 0.300, 0.012, 0.17, 460.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0],
	# ARP — the pulse layer. Alternating pan, and the only part that goes to the
	# delay hard, because a dotted-eighth echo is what makes eight notes sound
	# like a part instead of a metronome.
	[Layer.ARP, Wave.PULSE, 0.150, 0.006, 0.20, 2400.0, 0.60, 0.55, 0.0, 0.0, 0.0, 0.0],
	# PERCUSSION. Four voices: a swept sine for the kick, bright noise and a
	# short body for the snare, and a hat that is mostly there to be taken away
	# again when a fight ends.
	[Layer.PERC, Wave.SINE, 0.520, 0.002, 0.20, 320.0, 0.0, 0.0, 0.0, 0.0, 0.0, 118.0],
	[Layer.PERC, Wave.NOISE_BRIGHT, 0.150, 0.002, 0.13, 3200.0, 0.0, 0.12, 0.0, 0.0, 0.0, 0.0],
	[Layer.PERC, Wave.SINE, 0.115, 0.002, 0.07, 420.0, 0.0, 0.0, 0.0, 0.0, 0.0, 60.0],
	[Layer.PERC, Wave.NOISE_BRIGHT, 0.050, 0.001, 0.04, 7000.0, 0.35, 0.18, 0.0, 0.0, 0.0, 0.0],
	# BOSS — a stacked organ on the root and the fifth, and a lead that only ever
	# plays on the fourth bar of a boss fight, so it stays an event.
	[Layer.BOSS, Wave.ORGAN, 0.170, 0.020, 0.55, 1100.0, 0.25, 0.20, 0.0, 0.0, 0.0, 0.0],
	[Layer.LEAD, Wave.ORGAN, 0.130, 0.030, 0.45, 1500.0, 0.20, 0.55, 0.0, 0.0, 0.0, 0.0],
	# DANGER — a heartbeat, and a minor second left ringing. Nothing about the
	# harmony says "you are about to die"; the interval and the thump do.
	[Layer.DANGER, Wave.SINE, 0.500, 0.002, 0.16, 260.0, 0.0, 0.0, 0.0, 0.0, 0.0, 88.0],
	[Layer.DANGER, Wave.SINE, 0.045, 0.35, 1.60, 1400.0, 0.45, 0.35, 0.004, 0.07, 0.0, 0.0],
	# FINALE — the last chord, on its own layer so that the run ending can
	# silence everything else without silencing the ending.
	[Layer.FINALE, Wave.ORGAN, 0.190, 0.10, 4.50, 900.0, 0.30, 0.40, 0.003, 0.09, 0.0, 0.0],
]

var rate := RATE
var seed_value := 7

var _tables: Array[PackedFloat32Array] = []
var _v := PackedFloat32Array()
var _ph := PackedInt32Array()
var _send := PackedFloat32Array()
var _dl := PackedFloat32Array()
var _dr := PackedFloat32Array()
var _dw := 0
var _delay_lp := 0.0
var _delay_lp_r := 0.0
var _out_lp := 0.0
var _out_lp_r := 0.0
var _out_hp := 0.0
var _out_hp_r := 0.0

var _lgain := PackedFloat32Array()
var _ltgt := PackedFloat32Array()
var _step_pos := 0.0
var _step_next := 0
var _bpm := BPM_CALM
var _steps_per_sec := BPM_CALM / 60.0 * 4.0

var _level := 0
var _chord_i := -1
var _mode := 0 # 0 calm, 1 fight, 2 boss — latched at bar lines
var _drive := 0.0
var _danger := 0.0
var _boss := 0.0
var _duck := 0.0
var _arrival := 0.0
var _finale := 0
var _finale_t := 0.0
var _finale_played := false
var _transpose := 0
var _drone_slot := -1
var _prev_boss := -1
var _prev_shocks := 0
var _prev_flash := 0
var _prev_bosses := 0
var _prev_level := 0
var _prev_outcome := 0
var note_count := 0

func configure(p_rate: int, p_seed: int) -> void:
	rate = p_rate
	seed_value = p_seed
	_build_tables()
	_v.resize(MAX_VOICES * VS)
	_ph.resize(MAX_VOICES)
	_send.resize(BLOCK)
	_lgain.resize(Layer.NLAYERS)
	_ltgt.resize(Layer.NLAYERS)
	_dl.resize(rate * 2)
	_dr.resize(rate * 2)
	_lgain[Layer.DRONE] = 0.5
	# Everything else fades up out of nothing over the first bars, which is what
	# a run starting should sound like.
	for i in Layer.NLAYERS:
		_ltgt[i] = _lgain[i]

# ── tables ───────────────────────────────────────────────────────────────────
#
# One sine, and every other table is integer harmonics of it read back out of
# the same array. Building each table with its own sin() calls would be half a
# million of them at startup; reading the sine at k times the phase is exact,
# because sin(2*pi*k*i/N) is the same table indexed at (k*i) mod N.
func _build_tables() -> void:
	var sine := PackedFloat32Array()
	sine.resize(TSIZE + 1)
	for i in TSIZE:
		sine[i] = sin(TAU * float(i) / float(TSIZE))
	sine[TSIZE] = sine[0] # one guard sample, so the interpolator never wraps

	_tables.resize(NWAVES)
	_tables[Wave.SINE] = sine
	_tables[Wave.TRI] = _partials(sine, _tri_partials())
	_tables[Wave.SAW] = _partials(sine, _saw_partials(HARM_SAW))

	# PAD: a saw, plus the same saw an octave up quieter and a third copy shifted
	# a sixteenth of a cycle. Three fixed copies is not a chorus — the voice does
	# that itself with a slow detune — it is a starting waveform with some comb
	# in it, which reads as "several of something" rather than "one buzzer".
	var saw: PackedFloat32Array = _tables[Wave.SAW]
	var pad := PackedFloat32Array()
	pad.resize(TSIZE + 1)
	for i in TSIZE:
		pad[i] = saw[i] + 0.45 * saw[(i * 2) & (TSIZE - 1)] + 0.55 * saw[(i + TSIZE / 16) & (TSIZE - 1)]
	pad[TSIZE] = pad[0]
	_tables[Wave.PAD] = _normalise(pad)

	_tables[Wave.BASS] = _normalise(_partials(sine, [[1, 1.0], [2, 0.30], [3, 0.16], [4, 0.07]]))
	_tables[Wave.ORGAN] = _normalise(_partials(sine, [[1, 1.0], [2, 0.55], [4, 0.30], [8, 0.14]]))

	# A pulse is a saw minus the same saw a quarter cycle later — a duty cycle
	# rather than a filter, and the shift is an integer number of table entries,
	# so the result is exact and band-limited to the saw's own harmonics.
	var pulse := PackedFloat32Array()
	pulse.resize(TSIZE + 1)
	for i in TSIZE:
		pulse[i] = saw[i] - saw[(i + TSIZE / 4) & (TSIZE - 1)]
	pulse[TSIZE] = pulse[0]
	_tables[Wave.PULSE] = _normalise(pulse)

	# Noise, from a generator this file owns and seeds from the run. Two of them:
	# white, and the same white with its low end taken out, because a snare built
	# from flat noise is a thump with a hiss on top and only the hiss reads as a
	# snare.
	var rng := (seed_value * 2654435761 + 1013904223) & 0x7FFFFFFF
	var white := PackedFloat32Array()
	white.resize(TSIZE + 1)
	for i in TSIZE:
		rng = (rng * 1103515245 + 12345) & 0x7FFFFFFF
		white[i] = float(rng) / 1073741824.0 - 1.0
	white[TSIZE] = white[0]
	_tables[Wave.NOISE] = white
	var bright := PackedFloat32Array()
	bright.resize(TSIZE + 1)
	var st := 0.0
	for i in TSIZE:
		st += 0.22 * (white[i] - st)
		bright[i] = white[i] - st
	bright[TSIZE] = bright[0]
	_tables[Wave.NOISE_BRIGHT] = _normalise(bright)

func _saw_partials(n: int) -> Array:
	var p := []
	for k in range(1, n + 1):
		p.append([k, 1.0 / float(k)])
	return p

func _tri_partials() -> Array:
	var p := []
	for k in range(1, HARM_TRI + 1, 2):
		var sign := 1.0 if (k % 4) == 1 else -1.0
		p.append([k, sign / float(k * k)])
	return p

func _partials(sine: PackedFloat32Array, parts: Array) -> PackedFloat32Array:
	var t := PackedFloat32Array()
	t.resize(TSIZE + 1)
	for part in parts:
		var mult := int(part[0])
		var amp := float(part[1])
		for i in TSIZE:
			t[i] += sine[(i * mult) & (TSIZE - 1)] * amp
	t[TSIZE] = t[0]
	return _normalise(t)

func _normalise(t: PackedFloat32Array) -> PackedFloat32Array:
	var peak := 0.0
	for i in TSIZE:
		peak = maxf(peak, absf(t[i]))
	if peak > 0.0:
		var k := 1.0 / peak
		for i in TSIZE + 1:
			t[i] *= k
	return t

# ── the run, as the music hears it ───────────────────────────────────────────
#
# One call per simulation tick, with the snapshot the renderer is already
# reading. Everything here is a fraction in [0, 1] or a count. Nothing here
# decides anything about the game.
func control(f: PackedFloat32Array) -> void:
	var enemies := maxi(0, int(f[H_N_SHIPS]) - 1) # the player is in the list too
	var hull := f[ST + S_HULL]
	var boss_alive := int(f[H_BOSS_ALIVE])
	var level := clampi(int(f[H_LEVEL]), 0, PROGS.size() - 1)
	var outcome := int(f[H_OUTCOME])

	# Density, not population: twelve enemies and forty are both "a fight" to the
	# ear, and the difference between an empty screen and a busy one is the first
	# few. The curve is deliberately shallow at the top.
	var density := pow(clampf((float(enemies) - 2.0) / 16.0, 0.0, 1.0), 0.75)
	# Guns are the other half of it. A screen full of enemies that is not
	# shooting is not yet a fight, and the muzzle flashes are the loudest thing
	# in the effects mix, so they are also the honest thing to listen to.
	var fire := clampf(float(f[H_N_FLASH]) / 3.0, 0.0, 1.0)
	_drive = clampf(density * 0.75 + fire * 0.45, 0.0, 1.0)

	# Danger starts before the interface's own red line at 34% and is full at
	# 15%, so the music is already telling the player before the HUD changes
	# colour. That ordering is the entire reason to have it.
	_danger = clampf((0.45 - hull) / 0.30, 0.0, 1.0) if outcome == 0 else 0.0
	_boss = 1.0 if boss_alive >= 0 else 0.0

	# Arrivals. A level banner and a boss dying both pull the music back to the
	# pad for a moment, which is the cheapest way to make a change of scene land.
	if level != _prev_level:
		_arrival = 7.0
		_level = level
		_prev_level = level
		_chord_i = -1
		_fire_chord()
	if _prev_boss >= 0 and boss_alive < 0:
		_arrival = maxf(_arrival, 3.0)
	if _prev_boss < 0 and boss_alive >= 0:
		_arrival = 0.0
		_blast()
	_prev_boss = boss_alive
	_prev_bosses = int(f[ST + S_BOSSES])
	if f[CAM + C_BANNER] > 0.02:
		_arrival = maxf(_arrival, 2.0)

	# The run ending. The score does not stop; it plays one chord and lets go of
	# everything else, because a run that ends mid-phrase should end.
	if outcome != _prev_outcome:
		_prev_outcome = outcome
		if outcome != 0:
			_finale = outcome
			_finale_t = 0.0

	# Ducking. An explosion or a burst of fire gets the bed out of the way for a
	# quarter of a second: the attack is immediate because the effect's own
	# attack is, and the release is slow enough not to pump. This is what "the
	# effects are the information, the music is the bed" means in numbers.
	var shocks := int(f[H_N_SHOCKS])
	var flash := int(f[H_N_FLASH])
	var trig := 0.0
	if shocks > _prev_shocks:
		trig += float(shocks - _prev_shocks) * 0.5
	if flash > _prev_flash:
		trig += float(flash - _prev_flash) * 0.09
	_prev_shocks = shocks
	_prev_flash = flash
	_duck = maxf(_duck, clampf(trig, 0.0, 1.0))

	# Layer targets. `arrival` empties the mix down to the pad; danger pulls the
	# busy layers back so the heartbeat has room; a boss takes everything up.
	var calm := 1.0 - _drive
	var arrival := clampf(_arrival / 2.0, 0.0, 1.0)
	var thin := 1.0 - 0.40 * _danger
	_ltgt[Layer.PAD] = (0.60 + 0.30 * _boss) * (0.62 + 0.38 * calm)
	_ltgt[Layer.DRONE] = 0.50 + 0.22 * _boss
	_ltgt[Layer.BASS] = (0.25 + 0.60 * _drive + 0.20 * _boss) * arrival
	_ltgt[Layer.ARP] = (0.85 * _drive + 0.25 * _boss) * arrival * thin
	_ltgt[Layer.PERC] = (0.30 + 0.70 * _drive) * arrival * thin
	_ltgt[Layer.BOSS] = _boss
	_ltgt[Layer.LEAD] = _boss
	_ltgt[Layer.DANGER] = _danger * maxf(arrival, 0.45)
	if _finale != 0:
		for i in Layer.NLAYERS:
			_ltgt[i] = 0.0
		_ltgt[Layer.FINALE] = 1.0

# A boss arriving is a noise hit rather than a note: the one moment in the run
# allowed to be an event instead of a phrase.
func _blast() -> void:
	_note_on(Wave.NOISE_BRIGHT, 220.0, 0.20, 0.004, 1.30, 5200.0, 0.0, 0.5, 0.0, 0.0,
			Layer.PERC, 0.0, 0.0)
	_note_on(Wave.ORGAN, _freq(_root_midi() - 12), 0.30, 0.020, 1.60, 700.0, 0.0, 0.1, 0.0, 0.0,
			Layer.BOSS, 0.0, 0.0)

# ── the clock ────────────────────────────────────────────────────────────────
#
# Sixteenth notes, integrated from a tempo that is itself smoothed, so a change
# of mode is an accelerando and not a splice.
func _control_block(secs: float) -> void:
	var smooth := secs / BPM_SPAN
	_bpm += (BPM_CALM + (BPM_FIGHT - BPM_CALM) * _drive + (BPM_BOSS - BPM_FIGHT) * _boss - _bpm) * smooth
	_steps_per_sec = _bpm / 60.0 * 4.0

	var glide := clampf(secs / 1.5, 0.0, 1.0)
	for i in Layer.NLAYERS:
		_lgain[i] += (_ltgt[i] - _lgain[i]) * glide
	_duck *= pow(0.05, secs / 0.35) # a 350 ms release, applied per block
	_arrival = maxf(0.0, _arrival - secs)
	if _finale != 0:
		_finale_t += secs
		if not _finale_played:
			_finale_played = true
			_finale_chord()
	_transpose = BOSS_TRANSPOSE if _boss > 0.5 else 0

	_step_pos += _steps_per_sec * secs
	# A long stall must not spiral: past a bar of catch-up the grid is pulled
	# forward instead, which at worst drops a bar of music nobody heard.
	if float(_step_next) + float(STEPS_PER_BAR * 4) < _step_pos:
		_step_next = int(_step_pos) - STEPS_PER_BAR
	while float(_step_next) <= _step_pos:
		_fire(_step_next)
		_step_next += 1

func _fire(step: int) -> void:
	var sub := step % STEPS_PER_BAR
	var bar := step / STEPS_PER_BAR
	if sub == 0:
		_mode = 0 if _drive < 0.28 else (2 if _boss > 0.5 else 1)
	if _finale != 0:
		return
	# Arrival, and the first bars of a run: pad and drone only, so the fight has
	# somewhere to come from.
	if _arrival > 0.05:
		if step % (STEPS_PER_BAR * BARS_PER_CHORD) == 0:
			_fire_chord()
		return
	if step % (STEPS_PER_BAR * BARS_PER_CHORD) == 0:
		_fire_chord()
	match _mode:
		1:
			_bass(BASS_FIGHT, sub, step)
			if int(ARP_FIGHT[sub]) >= 0:
				_arp(int(ARP_FIGHT[sub]), sub, step)
			_kick(int(KICK_FIGHT[sub]))
			_snare(int(SNARE_FIGHT[sub]))
		2:
			_bass(BASS_BOSS, sub, step)
			if int(ARP_BOSS[sub]) >= 0:
				_arp(int(ARP_BOSS[sub]), sub, step)
			_kick(int(KICK_BOSS[sub]))
			_snare(int(SNARE_BOSS[sub]))
			_hat(int(HAT_BOSS[sub]), step)
			if sub % 4 == 0 and bar % 4 == 3:
				_lead(int(LEAD_BOSS[sub / 4]))
		_:
			_bass(BASS_CALM, sub, step)
			_kick(int(KICK_CALM[sub]))
	if _danger > 0.25 and (sub == 0 or sub == 3):
		_heart(sub == 0)

# Everything that changes with the chord: the pad, the drone, the danger
# interval. Called every two bars — four to six seconds at these tempos, which
# is longer than the pad's attack, so the bed never has a gap in it.
func _fire_chord() -> void:
	_chord_i = (_chord_i + 1) % PROGS[_level].size()
	var chord: Array = PROGS[_level][_chord_i]
	var notes: Array = CHORD_MINOR if int(chord[1]) == 0 else CHORD_MAJOR
	var base := _root_midi() + int(chord[0]) + _transpose
	var bars := float(BARS_PER_CHORD) * 4.0 * 60.0 / _bpm
	for k in PAD_ORDER.size():
		var idx: int = int(PAD_ORDER[k])
		var n: int = base + int(notes[idx]) + (12 if k == 2 else 0)
		_note_on_def(0, _freq(n), 1.0, (float(k) - 1.0) * 0.55, bars)

	# The drone is one voice for the whole run, glided rather than retriggered,
	# so a key change is a bend and not a gap.
	var drone_step := _freq(base - 12) * PHASE_UNIT / float(rate)
	if _drone_slot < 0 or _v[_drone_slot * VS + V_ALIVE] < 0.5:
		# Row 1 is DRONE, and it is a row of the table rather than a stride into
		# it: see _note_on_def.
		var drone_def: Array = LAYERS[Layer.DRONE]
		_drone_slot = _note_on(Wave.SINE, _freq(base - 12), float(drone_def[LD_AMP]),
				float(drone_def[LD_ATK]), float(drone_def[LD_REL]),
				float(drone_def[LD_CUT]), 0.0, 0.0, 0.0, 0.0, Layer.DRONE,
				float(drone_def[LD_GLIDE]), 0.0, HOLD_FOREVER)
	else:
		_v[_drone_slot * VS + V_STEP_TGT] = drone_step

	if _danger > 0.25:
		# A minor second, left to beat against itself. Two sines a semitone apart
		# pulse at a few hertz, which the ear reads as an alarm and the harmony
		# does not have to explain.
		_note_on_def(11, _freq(base + 12), _danger, 0.0, bars)
		_note_on_def(11, _freq(base + 13), _danger * 0.8, 0.0, bars)

# The last chord of the run. Losing gets a minor chord a tone down and a long
# tail; winning gets the same chord major, an octave up, with a bell on top.
func _finale_chord() -> void:
	_release_all()
	var root := _root_midi() + int(PROGS[_level][_chord_i][0])
	var notes: Array = [0, 3, 7] if _finale == 1 else [0, 4, 7, 14]
	if _finale == 1:
		root -= 2
	for k in notes.size():
		_note_on(Wave.ORGAN, _freq(root + int(notes[k]) - 12), 0.19, 0.10, 4.50, 900.0,
				(float(k) - 1.5) * 0.5, 0.40, 0.003, 0.09, Layer.FINALE, 0.0, 0.0, 2.0)
	if _finale == 2:
		_note_on(Wave.SINE, _freq(root + 26), 0.16, 0.010, 3.50, 4000.0, 0.3, 0.6, 0.0, 0.0,
				Layer.FINALE, 0.0, 0.0, 2.0)

# Everything with a hand on the envelope lets go at once. Without this the drone
# — which is told to hold forever — outlives the run and holds it there.
func _release_all() -> void:
	for i in MAX_VOICES:
		var b := i * VS
		if _v[b + V_ALIVE] > 0.5:
			_v[b + V_TARGET] = 0.0
			_v[b + V_EK] = _v[b + V_K_DEC]

func _bass(pattern: Array, sub: int, step: int) -> void:
	var deg := int(pattern[sub])
	if deg < 0:
		return
	var root := _root_midi() + int(PROGS[_level][_chord_i][0]) + _transpose
	var v := 1.0 + 0.18 * _jit(step, 1)
	_note_on_def(2, _freq(root + deg - 12), v, 0.0, 0.0)

func _arp(idx: int, sub: int, step: int) -> void:
	var chord: Array = PROGS[_level][_chord_i]
	var notes: Array = CHORD_MINOR if int(chord[1]) == 0 else CHORD_MAJOR
	var base := _root_midi() + int(chord[0]) + _transpose
	var ext := [int(notes[0]), int(notes[1]), int(notes[2]), int(notes[0]) + 12, int(notes[1]) + 12]
	var v := 1.0 + 0.25 * _jit(step, 2)
	var pan := 0.6 * (1.0 if (step % 8) < 4 else -1.0)
	_note_on(Wave.PULSE, _freq(base + 12 + int(ext[idx])), 0.150 * v, 0.006, 0.20, 2400.0,
			pan, 0.55, 0.0, 0.0, Layer.ARP, 0.0, 0.0, 0.0)

func _kick(vel: int) -> void:
	if vel <= 0:
		return
	_note_on_def(4, 48.0, float(vel) / 3.0, 0.0, 0.0)

func _snare(vel: int) -> void:
	if vel <= 0:
		return
	var a := float(vel) / 3.0
	_note_on_def(5, 0.0, a, 0.0, 0.0)
	_note_on_def(6, 186.0, a * 0.8, 0.0, 0.0)

func _hat(vel: int, step: int) -> void:
	if vel <= 0:
		return
	_note_on_def(7, 0.0, float(vel) / 3.0 * (1.0 + 0.3 * _jit(step, 4)), 0.0, 0.0)

func _heart(strong: bool) -> void:
	_note_on_def(10, 62.0, 1.0 if strong else 0.62, 0.0, 0.0)

func _lead(idx: int) -> void:
	var chord: Array = PROGS[_level][_chord_i]
	var notes: Array = CHORD_MINOR if int(chord[1]) == 0 else CHORD_MAJOR
	var base := _root_midi() + int(chord[0]) + _transpose
	var ext := [int(notes[0]), int(notes[1]), int(notes[2]), int(notes[0]) + 12, int(notes[1]) + 12]
	_note_on_def(9, _freq(base + 12 + int(ext[idx])), 1.0, 0.15 * _jit(_step_next, 5), 1.0)

func _root_midi() -> int:
	return int(LEVEL_ROOT[_level])

# ── voices ───────────────────────────────────────────────────────────────────

func _note_on_def(def: int, freq: float, amp: float, pan: float, hold: float) -> void:
	# `LAYERS` is written as rows — one row per voice definition, twelve fields
	# each — so this reads a row. It used to stride into the table as if it were
	# flat (`def * row width + LD_AMP`), which on a table of thirteen rows is a
	# constant index out of range: a *parse* error, so the whole score could not
	# load, and nothing noticed because nothing instantiates it yet.
	var ld: Array = LAYERS[def]
	_note_on(int(ld[LD_TABLE]), freq, float(ld[LD_AMP]) * amp,
			float(ld[LD_ATK]), float(ld[LD_REL]), float(ld[LD_CUT]),
			float(ld[LD_PAN]) if pan == 0.0 else pan, float(ld[LD_SEND]),
			float(ld[LD_DETUNE]), float(ld[LD_DRIFT]),
			int(ld[LD_LAYER]), float(ld[LD_GLIDE]), float(ld[LD_SWEEP]),
			hold)

# The pool. When it is full the quietest voice is the one that goes, which is
# the same rule the C mixer uses and for the same reason: in a dense mix the
# newest note is the one the music is asking for. The drone is never stolen —
# it is the one voice whose absence would be audible as a hole.
func _note_on(wave: int, freq: float, amp: float, atk: float, rel: float, cut: float,
		pan: float, send: float, detune: float, drift: float, layer: int = 0,
		glide: float = 0.0, sweep: float = 0.0, hold: float = 0.0) -> int:
	var slot := -1
	var quietest := 1.0e9
	for i in MAX_VOICES:
		if i == _drone_slot and _v[i * VS + V_ALIVE] > 0.5:
			continue
		if _v[i * VS + V_ALIVE] < 0.5:
			slot = i
			break
		var e := _v[i * VS + V_ENV] * _v[i * VS + V_AMP]
		if e < quietest:
			quietest = e
			slot = i
	if slot < 0:
		return -1
	var b := slot * VS
	var step := freq * PHASE_UNIT / float(rate)
	_v[b + V_ALIVE] = 1.0
	_v[b + V_TABLE] = float(wave)
	_v[b + V_LAYER] = float(layer)
	_v[b + V_STEP] = step
	_v[b + V_STEP_TGT] = step
	_v[b + V_GLIDE] = 0.0 if glide <= 0.0 else clampf(BLOCK / (glide * float(rate)), 0.0005, 1.0)
	_v[b + V_ENV] = 0.0
	_v[b + V_TARGET] = 1.0
	_v[b + V_AMP] = amp
	# Exponential segments rather than linear ones: one multiply-add per sample,
	# no branch and no clamp, and a release that is continuous in time instead of
	# ending on a step. A linear ramp per sample was the first version and its
	# release had to be clamped at zero, which is a click at exactly the moment
	# the mix is quietest.
	_v[b + V_EK] = 1.0 - exp(-1.0 / maxf(0.0005, atk) / float(rate))
	_v[b + V_K_DEC] = 1.0 - exp(-1.0 / maxf(0.0005, rel) / float(rate))
	_v[b + V_HOLD] = HOLD_FOREVER if hold < 0.0 else hold * float(rate)
	_v[b + V_PANL] = sqrt(0.5 * (1.0 - pan))
	_v[b + V_PANR] = sqrt(0.5 * (1.0 + pan))
	_v[b + V_LPK] = 1.0 - exp(-TAU * cut / float(rate))
	_v[b + V_LP] = 0.0
	_v[b + V_SEND] = send
	_v[b + V_LFO_PH] = 0.0
	_v[b + V_LFO_STEP] = drift
	_v[b + V_LFO_DEPTH] = detune
	_v[b + V_PITCH] = sweep * PHASE_UNIT / float(rate)
	_v[b + V_PITCH_DEC] = exp(-1.0 / (0.05 * float(rate)))
	_v[b + V_SWEEP] = 1.0 if sweep > 0.0 else 0.0
	_ph[slot] = 0
	note_count += 1
	return slot

func _freq(midi: int) -> float:
	return 440.0 * pow(2.0, (float(midi) - 69.0) / 12.0)

# The small variations that keep a part from sounding like a machine, derived
# rather than drawn: the same step of the same bar gets the same value in every
# process and on every render, so nothing about the music depends on the order
# it was asked for.
func _jit(a: int, b: int) -> float:
	var h := (a * 73856093) ^ (b * 19349663)
	h = (h ^ (h >> 13)) * 1274126177
	return float((h >> 8) & 1023) * (1.0 / 511.5) - 1.0

# ── synthesis ────────────────────────────────────────────────────────────────
#
# Adds `frames` interleaved stereo samples into `out`. The caller decides where
# they go: a generator stream in the game, a file in the offline render.
func advance(frames: int, out: PackedFloat32Array) -> void:
	var done := 0
	while done < frames:
		var n := mini(BLOCK, frames - done)
		_control_block(float(n) / float(rate))
		_render(n, out, done * 2)
		done += n

func _render(n: int, out: PackedFloat32Array, o: int) -> void:
	for i in n:
		_send[i] = 0.0
	for slot in MAX_VOICES:
		var b := slot * VS
		if _v[b + V_ALIVE] > 0.5:
			_render_voice(slot, b, n, out, o)
	_delay(n, out, o)
	_master(n, out, o)

func _render_voice(slot: int, b: int, n: int, out: PackedFloat32Array, o: int) -> void:
	var env := _v[b + V_ENV]
	var target := _v[b + V_TARGET]
	var ek := _v[b + V_EK]
	# The envelope is bookkeeping once a block, not once a sample. The segments
	# are exponential, so switching from hold to release 5 ms late is a change of
	# a hundredth of a second in a shape that takes a tenth.
	var hold := _v[b + V_HOLD]
	if target > 0.5 and hold >= 0.0:
		hold -= float(n)
		_v[b + V_HOLD] = hold
		if hold <= 0.0:
			target = 0.0
			ek = _v[b + V_K_DEC]
			_v[b + V_TARGET] = 0.0
			_v[b + V_EK] = ek

	# Glide and chorus are per-block too: a pitch that moves in 5 ms steps is not
	# audible as steps, and a chorus that updates at 187 Hz is a chorus.
	var stepf := _v[b + V_STEP]
	var tgt := _v[b + V_STEP_TGT]
	if absf(tgt - stepf) > 0.001:
		stepf += (tgt - stepf) * _v[b + V_GLIDE]
		_v[b + V_STEP] = stepf
	var depth := _v[b + V_LFO_DEPTH]
	if depth > 0.0:
		var ph := _v[b + V_LFO_PH] + _v[b + V_LFO_STEP] * float(n) / float(rate)
		ph -= floor(ph)
		_v[b + V_LFO_PH] = ph
		stepf *= 1.0 + depth * sin(TAU * ph)
	var step := maxi(1, int(stepf))
	var tbl: PackedFloat32Array = _tables[int(_v[b + V_TABLE])]
	var pos := _ph[slot]
	var lp := _v[b + V_LP]
	var lpk := _v[b + V_LPK]
	var lg := _lgain[int(_v[b + V_LAYER])]
	var panl := _v[b + V_PANL] * _v[b + V_AMP] * lg
	var panr := _v[b + V_PANR] * _v[b + V_AMP] * lg
	var send := _v[b + V_SEND]
	var pitch := _v[b + V_PITCH]
	var pdec := _v[b + V_PITCH_DEC]
	var j := o
	if _v[b + V_SWEEP] > 0.5:
		# A kick is a pitch that falls, so this voice updates its own step every
		# sample. It is the only branch in the loop and it is outside it.
		for f in n:
			pos = (pos + step + int(pitch)) & PHASE_MASK
			pitch *= pdec
			var idx := pos >> FRAC
			var s := tbl[idx] + (tbl[idx + 1] - tbl[idx]) * float(pos & FRAC_MASK) * FRAC_INV
			lp += lpk * (s - lp)
			env += (target - env) * ek
			var val := lp * env
			out[j] += val * panl
			out[j + 1] += val * panr
			if send > 0.0:
				_send[f] += val * send
			j += 2
		_v[b + V_PITCH] = pitch
	else:
		for f in n:
			pos = (pos + step) & PHASE_MASK
			var idx := pos >> FRAC
			var s := tbl[idx] + (tbl[idx + 1] - tbl[idx]) * float(pos & FRAC_MASK) * FRAC_INV
			lp += lpk * (s - lp)
			env += (target - env) * ek
			var val := lp * env
			out[j] += val * panl
			out[j + 1] += val * panr
			if send > 0.0:
				_send[f] += val * send
			j += 2
	_ph[slot] = pos
	_v[b + V_LP] = lp
	_v[b + V_ENV] = env
	if env < SILENT and target < 0.5:
		_v[b + V_ALIVE] = 0.0

# Ping-pong delay, tapped at a dotted eighth. The tap follows the tempo, and it
# follows it slowly, so a change of mode bends the repeats instead of clicking
# them. Dark in the feedback path: repeats that stay bright pile up in the band
# the effects need.
func _delay(n: int, out: PackedFloat32Array, o: int) -> void:
	var size := _dl.size()
	var beat := 60.0 / maxf(40.0, _bpm)
	var tap_f := clampf(beat * 0.75, 0.04, 1.4) * float(rate)
	var fb := 0.34 if _mode != 0 else 0.26
	var j := o
	for f in n:
		var rp := float(_dw) - tap_f
		if rp < 0.0:
			rp += float(size)
		var ri := int(rp)
		var rf := rp - float(ri)
		var ri2 := ri + 1
		if ri2 >= size:
			ri2 = 0
		var dl := _dl[ri] + (_dl[ri2] - _dl[ri]) * rf
		var dr := _dr[ri] + (_dr[ri2] - _dr[ri]) * rf
		var s := _send[f]
		_dl[_dw] = s + dr * fb
		_dr[_dw] = s * 0.6 + dl * fb
		_delay_lp += 0.30 * (dl - _delay_lp)
		_delay_lp_r += 0.30 * (dr - _delay_lp_r)
		out[j] += _delay_lp * 0.9
		out[j + 1] += _delay_lp_r * 0.9
		_dw += 1
		if _dw >= size:
			_dw = 0
		j += 2

# The last stage: sub-sonic out, top end out, soft clip, duck, master level.
#
# The low-pass is not a taste decision. The effects are the information in this
# game and most of what tells one weapon from another lives above 2 kHz; a bed
# that keeps its energy under that leaves them the room. The high-pass is the
# other half of the same argument — a sub-bass bed eats the headroom an
# explosion needs in order to sound like one.
func _master(n: int, out: PackedFloat32Array, o: int) -> void:
	var lpk := 1.0 - exp(-TAU * 4200.0 / float(rate))
	var hpk := 1.0 - exp(-TAU * 32.0 / float(rate))
	var gain := 0.90 * (1.0 - 0.35 * _duck)
	var j := o
	for f in n:
		var l := out[j]
		var r := out[j + 1]
		_out_lp += lpk * (l - _out_lp)
		_out_lp_r += lpk * (r - _out_lp_r)
		_out_hp += hpk * (_out_lp - _out_hp)
		_out_hp_r += hpk * (_out_lp_r - _out_hp_r)
		out[j] = _clip((_out_lp - _out_hp) * gain)
		out[j + 1] = _clip((_out_lp_r - _out_hp_r) * gain)
		j += 2

func _clip(x: float) -> float:
	if x > 1.4:
		x = 1.4
	elif x < -1.4:
		x = -1.4
	return x - x * x * x / 3.0

# True once the run's last chord has rung out. The player node stops pushing
# samples when this holds, which is how the music costs nothing on the summary
# screen and in the hangar.
func finished() -> bool:
	if _finale == 0 or _finale_t < 4.0:
		return false
	for i in MAX_VOICES:
		if _v[i * VS + V_ALIVE] > 0.5:
			return false
	return true

# The control signals, for the tools and for the report. `--score-trace` writes
# one row a second of these, which is how a passage for a rendered file gets
# chosen by measurement instead of by guessing a second.
const SIGNAL_NAMES := ["bpm", "drive", "danger", "boss", "duck", "pad", "bass", "arp",
	"perc", "bossl", "dangerl", "mode", "xpose", "notes", "arrival"]
func signals() -> PackedFloat32Array:
	return PackedFloat32Array([
		_bpm, _drive, _danger, _boss, _duck, _lgain[Layer.PAD], _lgain[Layer.BASS],
		_lgain[Layer.ARP], _lgain[Layer.PERC], _lgain[Layer.BOSS], _lgain[Layer.DANGER],
		float(_mode), float(_transpose), float(note_count), _arrival,
	])
