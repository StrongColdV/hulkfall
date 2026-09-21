# smoke.gd — proves the native library loads and the simulation runs inside Godot.
#
# This exists before any rendering does, on purpose. A GDExtension that fails to
# register, or registers with a method signature Godot disagrees with, fails in
# ways that look like a rendering problem once there is rendering to look at.
# Here there is nothing to look at, so the only thing that can be wrong is the
# seam itself.
extends Node

func _ready() -> void:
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

	sim.stop()
	print("smoke ok")
	get_tree().quit(0)
