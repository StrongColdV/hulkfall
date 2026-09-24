# quality.gd — the quality profile, in one place.
#
# Everything expensive this project can turn on is turned on here or not at all.
# The plan for the expensive graphics path (docs/plan-graphics.md) says why: the
# machine this is developed on has a virtualised GPU, the software fallback has
# already frozen a desktop once, and the same build has to run on a real card at
# the other end. A setting that is read from four scripts is a setting that
# drifts, so the numbers live here and the readers ask.
#
# Three rules, and the first is the one that matters:
#
#   * **Nothing here changes the simulation.** Not one of these values is read
#     by the C core, by the snapshot, or by anything that decides a hit. A
#     profile decides what is drawn, never what happens. Two runs of the same
#     seed at different qualities are the same fight.
#   * **`low` is the floor, not a punishment.** It is today's look: the same
#     hulls, the same lights, the same explosions. It exists so that a machine
#     without a GPU — or a session that must not lose its desktop — still plays.
#   * **A profile is chosen once, before the scene is built.** Reading the flag
#     after the glow threshold has been set is how a `--quality` switch appears
#     to work and does nothing.
#
# `auto` asks the renderer rather than the hardware: a Vulkan context means
# Forward+ is doing the work on a real driver, and that is what `high` needs.
class_name HFQuality

enum Level { LOW, HIGH }

# The name of the profile in force, for printing and for a frame's caption.
static var name := "low"
# `auto`, `low` or `high`. Kept beside the resolved level so a run can report
# that it asked and what it got.
static var requested := "auto"
# Why the level is what it is, in one line, for the startup log. A profile that
# cannot say why it is on is a profile nobody can debug.
static var reason := "not resolved yet"

static var _resolved := false

# ── what a profile decides ───────────────────────────────────────────────────
#
# The bloom numbers used to live in battle.gd's _build_scene. They are here now
# because the profile is what varies them: at 0.92 the threshold catches the
# hull lighting as well as the flashes, and a fighter's engine plume glows like
# a capital's death.
static var glow_enabled := true
static var glow_threshold := 0.92
static var glow_intensity := 1.05
static var glow_bloom := 0.22

# The most lights one hull is told about. The shader declares twelve and loops
# over them per fragment; a fight with a dozen hulls on screen multiplies that
# by the number of hulls. Twelve is worth it on a card and not on llvmpipe.
static var light_max := 12

# How many particles the *renderer* will draw out of the snapshot this frame.
# The simulation's own pool is HF_FX_MAX (4096) and is untouched by this: a
# budget that reached the simulation would change what happens, and this one
# only changes what is drawn. Set to 0 for no limit.
static var particle_budget := 0

# Particles drawn as GPU particles rather than as immediate-mode canvas calls.
# The simulation still owns where each one is; this only decides whether the
# drawing of them is batched on the GPU.
static var gpu_particles := false

# Trails on fast particles, which double the drawn geometry of a spark.
static var streaks := true

# Camera shake from blasts and deaths. It is a presentation effect with a
# physiological cost, so it is a profile setting rather than a constant.
static var shake := true
static var shake_gain := 1.0

# Whether the hull shader treats the brightest paint on a hull as a lit panel.
# Pure invention on top of what C drew — see the note in hull.gdshader — so it is
# the first thing the low profile switches off.
static var emissive := true

# How hard the hull shader works the charred edge of a wreck: the ember glow on
# a freshly broken seam and the soot that creeps back from it. Off leaves the
# sprite exactly as C baked it, which is what --no-char records.
static var charred_edges := true

# Smoothed linear filtering and mipmaps on hull sprites. Off keeps the crisp
# pixel-art look of the reference; on is for the 3x artwork.
static var texture_smoothing := false

# A frame's caption for screenshots: the profile, so a picture cannot be
# mistaken for the other profile's.
static func caption() -> String:
	return "quality=%s (%s)" % [name, requested]


# Resolve once. `args` is OS.get_cmdline_user_args(), passed in rather than read
# here so the caller can decide when the command line is parsed.
static func resolve(args: PackedStringArray = PackedStringArray()) -> void:
	if _resolved:
		return
	_resolved = true

	# The environment first: it is how a test or a wrapper sets the profile
	# without reaching into the game's command line.
	var env := OS.get_environment("HF_QUALITY").strip_edges().to_lower()
	if env == "low" or env == "high":
		requested = env
	for i in args.size():
		if args[i] == "--quality" and i + 1 < args.size():
			requested = args[i + 1].strip_edges().to_lower()

	var want := requested
	if want != "low" and want != "high":
		want = _detect()
		reason = "auto: %s" % _detect_reason
	else:
		reason = "asked for %s" % want

	_apply(want)


# Which profile the machine can carry.
#
# The renderer, not the card: `high` needs Forward+ glow, per-hull shader
# materials and (later) GPU particles, and all three arrive with a Vulkan
# context. llvmpipe reports itself as Vulkan too, so the adapter name is
# consulted as well — a software device is the one case where the honest answer
# is no.
static var _detect_reason := ""

static func _detect() -> String:
	var driver := ""
	if RenderingServer.has_method("get_current_rendering_driver_name"):
		driver = str(RenderingServer.get_current_rendering_driver_name()).to_lower()
	var adapter := ""
	if RenderingServer.has_method("get_video_adapter_name"):
		adapter = str(RenderingServer.get_video_adapter_name()).to_lower()
	_detect_reason = "driver=%s adapter=%s" % [driver if driver != "" else "?", adapter if adapter != "" else "?"]
	if adapter.contains("llvmpipe") or adapter.contains("swiftshader") or adapter.contains("software"):
		return "low"
	if driver.contains("vulkan") or driver.contains("d3d12") or driver.contains("metal"):
		return "high"
	return "low"


static func _apply(level: String) -> void:
	name = level
	if level == "high":
		glow_enabled = true
		# Only genuinely bright things bloom, and on a real card the threshold
		# can sit where the reference's did.
		glow_threshold = 0.92
		glow_intensity = 1.05
		glow_bloom = 0.22
		light_max = 12
		particle_budget = 0
		gpu_particles = true
		streaks = true
		shake = true
		shake_gain = 1.0
		charred_edges = true
		emissive = true
		texture_smoothing = false
	else:
		glow_enabled = true
		# Higher threshold, less intensity: the same flashes, a smaller halo.
		glow_threshold = 1.02
		glow_intensity = 0.85
		glow_bloom = 0.12
		light_max = 8
		particle_budget = 900
		gpu_particles = false
		streaks = true
		shake = true
		shake_gain = 0.6
		charred_edges = true
		# Off in the cheap profile: it is the one term in the hull shader that is
		# invention rather than a correction, and it is the cheapest to lose.
		emissive = false
		texture_smoothing = false
