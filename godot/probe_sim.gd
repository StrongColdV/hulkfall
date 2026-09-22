extends SceneTree

# Throwaway probe: how long does a whole run take to step headlessly, and does
# an AudioStreamGenerator playback work with the dummy driver?

func _initialize() -> void:
	var sim := HulkfallSim.new()
	var caps := PackedInt32Array()
	caps.resize(4)
	sim.snapshot_caps(caps)
	print("caps: ", caps)
	var f := PackedFloat32Array()
	var i := PackedInt32Array()
	f.resize(int(caps[0]))
	i.resize(int(caps[1]))
	if not sim.start(7, "duel", 1600):
		print("start failed: ", sim.last_error())
		quit(1)
		return
	# Whole run, snapshot at 4 Hz.
	var t0 := Time.get_ticks_usec()
	var ticks := 0
	var snaps := 0
	var maxt := 0
	for k in 81000:
		sim.step(1.0 / 60.0)
		ticks += 1
		if k % 15 == 0:
			sim.snapshot(f, i, int(caps[0]), int(caps[1]))
			snaps += 1
			maxt = maxi(maxt, int(f[6]))
		if sim.outcome() != 0:
			break
	var us := Time.get_ticks_usec() - t0
	print("stepped %d ticks, %d snapshots, outcome=%d last run_time=%d in %d ms" % [
		ticks, snaps, sim.outcome(), maxt, us / 1000])

	# The live path: does a generator playback exist and consume?
	var player := AudioStreamPlayer.new()
	var gen := AudioStreamGenerator.new()
	gen.mix_rate = 48000.0
	gen.buffer_length = 0.4
	player.stream = gen
	player.bus = "Master"
	root.add_child(player)
	player.play()
	var pb := player.get_stream_playback()
	print("playback: ", pb, "  driver: ", AudioServer.get_driver_name(), "  rate: ", AudioServer.get_mix_rate())
	if pb is AudioStreamGeneratorPlayback:
		var g := pb as AudioStreamGeneratorPlayback
		print("frames available before: ", g.get_frames_available())
		var buf := PackedVector2Array()
		buf.resize(4800)
		for n in 4800:
			buf[n] = Vector2(sin(float(n) * 0.05), sin(float(n) * 0.05)) * 0.2
		print("push: ", g.push_buffer(buf), "  after: ", g.get_frames_available())
		await process_frame
		await process_frame
		print("after 2 frames: ", g.get_frames_available(), " playing: ", player.playing)
	quit(0)
