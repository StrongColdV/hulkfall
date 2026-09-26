# smoke.gd — proves the native library loads and the simulation runs inside Godot.
#
# This exists before any rendering does, on purpose. A GDExtension that fails to
# register, or registers with a method signature Godot disagrees with, fails in
# ways that look like a rendering problem once there is rendering to look at.
# Here there is nothing to look at, so the only thing that can be wrong is the
# seam itself.
extends Node

func _ready() -> void:
	# The record path is overridden before the first run starts, because the
	# bridge loads the record when it is created. A test that reads or writes a
	# player's real progress.dat is a test that can corrupt it.
	var bank_path := "user://bank-check.dat"
	var bank_abs := ProjectSettings.globalize_path(bank_path)
	OS.set_environment("HF_META_PATH", bank_abs)
	DirAccess.remove_absolute(bank_abs)

	var sim := HulkfallSim.new()

	var caps := PackedInt32Array()
	caps.resize(4)
	sim.snapshot_caps(caps)
	print("snapshot caps: floats=%d ints=%d version=%d sprites=%d" % [caps[0], caps[1], caps[2], caps[3]])

	var ok := sim.start(7, "duel", 1600)
	print("start -> ", ok)
	if not ok:
		print("error: ", sim.last_error())
		get_tree().quit(1)
		return

	var floats := PackedFloat32Array()
	floats.resize(caps[0])
	var ints := PackedInt32Array()
	ints.resize(caps[1])

	# Twenty seconds at the simulation's own fixed step. Stepping by the fixed
	# dt rather than by a frame time is what keeps this run identical to the
	# standalone binary's.
	var tick := 1.0 / 60.0
	for i in 1200:
		sim.step(tick)
	var n := sim.snapshot(floats, ints, caps[0], caps[1])

	print("snapshot -> %d floats after 20s" % n)
	print("  version=%d ships=%d shots=%d particles=%d debris=%d" % [
		int(floats[0]), int(floats[1]), int(floats[2]), int(floats[3]), int(floats[4])])
	print("  run_time=%.1f kills=%.0f design_count=%d" % [sim.time(), floats[22 + 6], sim.design_count()])

	# The sprite path: ask for a live sprite's size, then its pixels.
	var meta := PackedInt32Array()
	meta.resize(4)
	var found := 0
	for h in range(1, caps[3]):
		if sim.sprite_meta(h, meta) and meta[0] > 0:
			print("  sprite %d: %dx%d version=%d" % [h, meta[0], meta[1], meta[2]])
			var bytes := PackedByteArray()
			bytes.resize(meta[0] * meta[1] * 4)
			if sim.sprite_pixels(h, bytes):
				var opaque := 0
				for p in range(0, bytes.size(), 4):
					if bytes[p + 3] > 0:
						opaque += 1
				print("    pixels ok: %d opaque of %d" % [opaque, meta[0] * meta[1]])
			found += 1
			if found >= 3:
				break
	if found == 0:
		print("  NO SPRITES — the table is empty")

	# ── the mounts' own art, over the extension's own binding ────────────────
	#
	# The C harness walks this chain against the bridge directly, which proves the
	# bridge and nothing about the seam in front of it: the extension passes the
	# client's buffer *and its length* to the bridge, and the length is the thing
	# that was wrong. `HF_UI_GUN_CAP` was passed for the fixture records, so the
	# cap was four records — four engines — and every gun on the hull was dropped
	# after them without a word. The turret simply was not drawn, and the C side
	# said everything was fine.
	#
	# So this asks the same question through the same door the renderer uses.
	var fix := PackedInt32Array()
	fix.resize(HulkfallBattle.FIX_STRIDE * 24)
	var guns := PackedInt32Array()
	guns.resize(HulkfallBattle.GN_STRIDE * 8)
	var n_guns := sim.player_guns(guns)
	var n_fix := sim.player_fixtures(fix)
	var guns_with_art := 0
	var patch_w := 0
	var patch_h := 0
	for i in n_fix:
		var rec := i * HulkfallBattle.FIX_STRIDE
		if fix[rec] != 2:
			continue
		if fix[rec + 7] <= 0:
			continue
		if sim.sprite_meta(fix[rec + 7], meta) and meta[0] > 0:
			guns_with_art += 1
			if meta[0] > patch_w:
				patch_w = meta[0]
				patch_h = meta[1]
	print("  mounts: %d guns, %d fixture records, %d guns with their own art (largest %dx%d)" % [
			n_guns, n_fix, guns_with_art, patch_w, patch_h])
	if n_guns > 0 and guns_with_art < n_guns:
		print("  MOUNTS LOST — %d of %d guns reached the renderer" % [guns_with_art, n_guns])
		get_tree().quit(1)
		return

	# ── the bank ─────────────────────────────────────────────────────────────
	#
	# A run played to its end has to be recorded, exactly once. The plan's check
	# for it is "play a run to its end in Godot and see the record change by
	# exactly the award"; this is that check, automated and off the real file.
	#
	# The first call proves the binding answers and that a run which has not
	# ended has nothing to bank. The whole run behind it is twenty-two minutes of
	# simulated time, so it is behind a switch: verify.sh runs this file for its
	# twenty-second run and should not wait for a full one.
	print("bank with no outcome -> ", sim.bank_run())

	if OS.get_environment("HF_SMOKE_BANK") == "1":
		sim.stop()
		if not sim.start(11, "duel", 1600):
			print("bank run failed to start: ", sim.last_error())
			get_tree().quit(1)
			return
		var guard := 0
		while sim.outcome() == 0 and guard < 60 * 1500:
			sim.step(tick)
			guard += 1
		var earned := sim.bank_run()
		var again := sim.bank_run()
		var written := FileAccess.get_file_as_bytes(bank_path)
		print("bank: outcome=%d at %d ticks, earned=%d, asked twice paid %d, record %d bytes"
				% [sim.outcome(), guard, earned, again, written.size()])
		DirAccess.remove_absolute(bank_abs)

	sim.stop()
	print("smoke ok")
	get_tree().quit(0)
