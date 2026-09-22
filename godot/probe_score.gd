extends SceneTree

# Throwaway smoke test for score.gd: does it make sound, how loud, and how fast?

func _initialize() -> void:
	var caps := PackedInt32Array()
	caps.resize(4)
	var f := PackedFloat32Array()
	var i := PackedInt32Array()
	var sim := HulkfallSim.new()
	sim.snapshot_caps(caps)
	f.resize(int(caps[0]))
	i.resize(int(caps[1]))
	if not sim.start(19, "duel", 1600):
		print("start failed")
		quit(1)
		return

	var score := HulkfallScore.new()
	score.configure(48000, 19)

	var at := float(OS.get_environment("HF_AT").to_float()) if OS.get_environment("HF_AT") != "" else 200.0
	var secs := float(OS.get_environment("HF_SECS").to_float()) if OS.get_environment("HF_SECS") != "" else 10.0

	# Fast-forward without rendering: the sequencer and the smoothing still run,
	# the sample loop does not.
	var t0 := Time.get_ticks_usec()
	var ticks := int(at * 60.0)
	var buf := PackedFloat32Array()
	buf.resize(800 * 2)
	for k in ticks:
		sim.step(1.0 / 60.0)
		sim.snapshot(f, i, int(caps[0]), int(caps[1]))
		score.control(f)
		score.advance(800, buf)
	print("fast-forward %.1fs in %d ms" % [at, (Time.get_ticks_usec() - t0) / 1000])

	var frames := int(secs * 48000.0)
	var out := PackedFloat32Array()
	out.resize(frames * 2)
	t0 = Time.get_ticks_usec()
	var o := 0
	var block := 800
	while o < frames:
		var n := mini(block, frames - o)
		var seg := PackedFloat32Array()
		seg.resize(n * 2)
		for k in n:
			sim.step(1.0 / 60.0)
			sim.snapshot(f, i, int(caps[0]), int(caps[1]))
			score.control(f)
			score.advance(800 if n == 800 else 800, seg)
		for k in n * 2:
			out[(o) * 2 + k] = seg[k]
		o += n
		break
	# simpler: render in whole ticks
	out.resize(0)
	var ticks2 := int(secs * 60.0)
	var whole := PackedFloat32Array()
	whole.resize(ticks2 * 800 * 2)
	t0 = Time.get_ticks_usec()
	for k in ticks2:
		sim.step(1.0 / 60.0)
		sim.snapshot(f, i, int(caps[0]), int(caps[1]))
		score.control(f)
		var seg := PackedFloat32Array()
		seg.resize(800 * 2)
		score.advance(800, seg)
		for j in 1600:
			whole[k * 1600 + j] = seg[j]
	var us := Time.get_ticks_usec() - t0
	var peak := 0.0
	var sumsq := 0.0
	var nan := 0
	for j in whole.size():
		var v := whole[j]
		if is_nan(v) or is_inf(v):
			nan += 1
			continue
		peak = maxf(peak, absf(v))
		sumsq += v * v
	print("%.1fs rendered in %d ms (%.2fx realtime), peak %.4f (%.2f dBFS), rms %.5f (%.1f dBFS), nan %d" % [
		secs, us / 1000, (secs * 1e6) / float(maxi(1, us)), peak,
		20.0 * log(maxf(peak, 1e-9)) / log(10.0), sqrt(sumsq / float(whole.size())),
		20.0 * log(maxf(sqrt(sumsq / float(whole.size())), 1e-9)) / log(10.0), nan])
	print("signals: ", score.signals())
	print("names:   ", HulkfallScore.SIGNAL_NAMES)
	quit(0)
