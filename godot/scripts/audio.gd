# audio.gd — the game's voice, played by Godot.
#
# The C mixer is a synthesiser: every weapon's report is a waveform, a pitch
# sweep and an envelope, and seven of the sounds are CC0 recordings layered over
# those. Rewriting that in GDScript would be a second implementation of
# something that already works, so it is not rewritten. Instead the mixer is
# used for its *design*: each sound is rendered through it once at startup, and
# from then on Godot plays the result.
#
# That also solves the thing that actually mattered. Two engines cannot share an
# audio device, so the C side opens none; it captures the list of events it would
# have played, and this script plays them. The alternative — a second audio
# thread inside a game engine — is a category of bug worth not having.
extends Node

const RATE := 48000
const MAX_FRAMES := RATE * 3
const EVENT_STRIDE := 5
const EVENT_CAP := 128 * 5

# Several renders of each sound, picked at random per play. The mixer detunes
# and re-seeds every voice deliberately, so a single recording per weapon would
# undo the one thing that keeps a long burst of fire from sounding like a loop.
const VARIANTS := 3

# Voices. The C pool had thirty-two; a fight rarely has more than a handful of
# sounds worth hearing at once, and past that they are only adding mud.
const VOICES := 16

# Most sounds started in one frame. A big explosion produces a burst of impact
# events, and playing all of them is louder than it is informative.
const PER_FRAME := 6

var battle: HulkfallBattle
var bank: Array = [] # [sound id][variant] -> AudioStreamWAV
var voices: Array[AudioStreamPlayer2D] = []
var events := PackedFloat32Array()
var scratch := PackedFloat32Array()
var cursor := 0

func bind(b: HulkfallBattle) -> void:
	battle = b
	events.resize(EVENT_CAP)
	scratch.resize(MAX_FRAMES * 2)
	for i in VOICES:
		# The 2D variant rather than the plain one, because it is the only one
		# that pans. Distance is already in the gain the mixer worked out, so
		# its own falloff is switched off and it is used purely for placement.
		var p := AudioStreamPlayer2D.new()
		p.bus = "Master"
		p.attenuation = 0.0
		p.max_distance = 20000.0
		p.panning_strength = 0.9
		b.add_child(p)
		voices.append(p)
	_build_bank()

# Renders every sound through the mixer. Costs a few milliseconds once, and
# nothing after that.
func _build_bank() -> void:
	var n: int = battle.sim.sound_count()
	for id in n:
		var variants: Array = []
		for v in VARIANTS:
			var frames: int = battle.sim.sound_render(id, scratch)
			if frames <= 0:
				break
			variants.append(_to_wav(scratch, frames))
		bank.append(variants)
	# Reported the way the C mixer reports its own startup: the one claim about
	# audio that can be checked without hearing it is that every event has a
	# sound behind it.
	var empty := 0
	for v in bank:
		if (v as Array).is_empty():
			empty += 1
	print("hulkfall: audio bank %d sounds x %d variants, %d silent" % [bank.size(), VARIANTS, empty])

func _to_wav(frames_buf: PackedFloat32Array, frames: int) -> AudioStreamWAV:
	# 16-bit rather than float: half the memory for something nobody will A/B,
	# and it is what the recordings inside the mixer already are.
	var bytes := PackedByteArray()
	bytes.resize(frames * 4)
	for f in frames:
		for ch in 2:
			var v := clampf(frames_buf[f * 2 + ch], -1.0, 1.0)
			# A gentle soft clip rather than a hard one: a burst of overlapping
			# explosions should get louder and thicker, not crackle.
			v = v - (v * v * v) / 3.0
			bytes.encode_s16((f * 2 + ch) * 2, int(clampf(v, -1.0, 1.0) * 32767.0))
	var wav := AudioStreamWAV.new()
	wav.format = AudioStreamWAV.FORMAT_16_BITS
	wav.stereo = true
	wav.mix_rate = RATE
	wav.data = bytes
	return wav

# Plays one sound by itself, for the screen that auditions the bank.
#
# Not through the event list: nothing in the simulation asked for this, and
# routing it that way would mean inventing an event, which is a lie about what
# happened in the fight. It borrows the same voices, so what is heard is what
# the game would play and not a second, differently-shaped path to the same WAV.
func preview(id: int, gain: float = 0.7) -> void:
	if id < 0 or id >= bank.size():
		return
	var variants: Array = bank[id]
	if variants.is_empty():
		return
	var voice: AudioStreamPlayer2D = voices[cursor]
	cursor = (cursor + 1) % VOICES
	voice.stream = variants[preview_variant % variants.size()]
	preview_variant += 1
	voice.volume_db = linear_to_db(clampf(gain, 0.0001, 1.0)) - 4.0
	voice.global_position = Vector2.ZERO
	voice.play()
	last_preview = id

var preview_variant := 0
var last_preview := -1

# True while a preview is still making noise, so the audition screen can show
# which one is sounding.
func preview_active() -> bool:
	if last_preview < 0:
		return false
	for v in voices:
		if v.playing:
			return true
	return false

func _process(_delta: float) -> void:
	if battle == null or bank.is_empty():
		return
	var count: int = battle.sim.sound_events(events)
	var listener := Vector2(battle.floats[HulkfallBattle.CAM + HulkfallBattle.C_X],
			battle.floats[HulkfallBattle.CAM + HulkfallBattle.C_Y])
	var played := 0
	for i in count:
		if played >= PER_FRAME:
			break
		var b := i * EVENT_STRIDE
		var id := int(events[b + 0])
		if id < 0 or id >= bank.size():
			continue
		var variants: Array = bank[id]
		if variants.is_empty():
			continue
		var gain := events[b + 3]
		if gain <= 0.01:
			continue

		var voice: AudioStreamPlayer2D = voices[cursor]
		cursor = (cursor + 1) % VOICES
		voice.stream = variants[randi() % variants.size()]
		voice.volume_db = linear_to_db(clampf(gain, 0.0001, 1.0)) - 4.0
		# The mixer already worked out the distance; what is left is where the
		# sound sits relative to the listener, which only the renderer knows.
		# A non-positional sound is placed on the listener, so it lands in the
		# middle of the frame.
		voice.global_position = Vector2(events[b + 1], events[b + 2]) if events[b + 4] > 0.5 else listener
		voice.play()
		played += 1
