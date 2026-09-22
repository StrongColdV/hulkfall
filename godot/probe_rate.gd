extends SceneTree

# Throwaway probe. Two questions:
#   1. Does an AudioStreamGenerator get resampled when its mix_rate differs
#      from the audio server's? (Decides whether the score can run at a fixed
#      48 kHz in the game, or has to follow the device.)
#   2. How fast does the dummy driver actually consume frames?

var player: AudioStreamPlayer
var gen: AudioStreamGenerator
var rate := 0
var drained_at := 0
var total := 0
var t0 := 0

func _initialize() -> void:
	print("server rate: ", AudioServer.get_mix_rate(), " driver: ", AudioServer.get_driver_name())
	print("gen playback parent: ", ClassDB.get_parent_class("AudioStreamGeneratorPlayback"))
	player = AudioStreamPlayer.new()
	gen = AudioStreamGenerator.new()
	rate = 48000
	gen.mix_rate = float(rate)
	gen.buffer_length = 1.0
	player.stream = gen
	player.bus = "Master"
	root.add_child(player)

func _process(_delta: float) -> bool:
	if t0 == 0:
		player.play()
		var pb := player.get_stream_playback() as AudioStreamGeneratorPlayback
		var buf := PackedVector2Array()
		buf.resize(rate) # exactly one second at the generator's own rate
		for n in rate:
			buf[n] = Vector2(0.1, 0.1)
		print("pushed ", rate, " frames at mix_rate ", gen.mix_rate, " -> ok=", pb.push_buffer(buf))
		total = rate
		t0 = Time.get_ticks_usec()
		drained_at = 0
		return false
	var pb := player.get_stream_playback() as AudioStreamGeneratorPlayback
	var avail := pb.get_frames_available()
	if avail >= total - 64:
		var secs := float(Time.get_ticks_usec() - t0) / 1e6
		print("drained %d frames at mix_rate %d in %.3f s of wall clock" % [total, rate, secs])
		print("  if resampled to the server rate, expect ~%.3f s; if played raw at 44100, expect ~%.3f s" % [
			float(total) / float(rate), float(total) / 44100.0])
		if rate == 48000:
			rate = 24000
			gen.mix_rate = 24000.0
			t0 = 0
			total = 0
			return false
		return true
	if Time.get_ticks_usec() - t0 > 6000000:
		print("timed out, available=", avail)
		return true
	return false
