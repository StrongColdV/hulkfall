extends SceneTree

# Throwaway probe: how far does each seed get? Used to pick seeds for the
# rendered passages, so the level-2 and level-3 palettes are reachable.

func _initialize() -> void:
	var caps := PackedInt32Array()
	caps.resize(4)
	var f := PackedFloat32Array()
	var i := PackedInt32Array()
	for seed in range(1, 25):
		for bot in ["duel"]:
			var sim := HulkfallSim.new()
			sim.snapshot_caps(caps)
			f.resize(int(caps[0]))
			i.resize(int(caps[1]))
			if not sim.start(seed, bot, 1600):
				continue
			var ticks := 0
			var lvl := 0
			var low := 1.0
			while ticks < 81000 and sim.outcome() == 0:
				sim.step(1.0 / 60.0)
				ticks += 1
				if ticks % 30 == 0:
					sim.snapshot(f, i, int(caps[0]), int(caps[1]))
					lvl = maxi(lvl, int(f[HulkfallBattle.H_LEVEL]))
					low = minf(low, f[HulkfallBattle.ST + HulkfallBattle.S_HULL])
			sim.snapshot(f, i, int(caps[0]), int(caps[1]))
			lvl = maxi(lvl, int(f[HulkfallBattle.H_LEVEL]))
			low = minf(low, f[HulkfallBattle.ST + HulkfallBattle.S_HULL])
			print("seed %2d bot %-5s  died at %6.1fs  level %d  outcome %d  min hull %.2f" % [
				seed, bot, float(ticks) / 60.0, lvl, sim.outcome(), low])
			sim.stop()
	quit(0)
