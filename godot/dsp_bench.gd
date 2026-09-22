extends SceneTree

# Throwaway benchmark: how many oscillator-samples per second can GDScript do?
# Written to choose an architecture, not to be kept.

const N := 48000 * 4

func _initialize() -> void:
	var voices := 16
	var table := PackedFloat32Array()
	table.resize(2048)
	for i in 2048:
		table[i] = sin(TAU * float(i) / 2048.0)

	var out := PackedFloat32Array()
	out.resize(N * 2)

	var t0 := Time.get_ticks_usec()
	for vi in voices:
		var phase := float(vi) * 0.01
		var inc := 0.003 + float(vi) * 0.0001
		var amp := 0.06
		var env := 1.0
		var lp := 0.0
		var k := 0.35
		var pan := float(vi % 2)
		for i in N:
			var idx := int(phase) & 2047
			var s := table[idx]
			phase += inc
			if phase >= 2048.0:
				phase -= 2048.0
			env *= 0.99999
			lp += k * (s * amp * env - lp)
			var v := lp
			out[i * 2] += v * (1.0 - pan)
			out[i * 2 + 1] += v * pan
	var us := Time.get_ticks_usec() - t0
	var voice_samples := float(voices) * float(N)
	print("voices=%d frames=%d  %d us  -> %.2f M voice-samples/s, realtime x%.1f" % [
		voices, N, us, voice_samples / float(us), float(us) / 1e6 / (float(N) / 48000.0)])
	quit(0)
