# shot_fx.gd — what a round looks like in flight, what a gun's flash looks like,
# and what a hit landing looks like.
#
# One subject, three parts, and one rule they all follow: a shape is decided by
# what the simulation said a thing *is* — its style, its kind, its spread
# pattern — and never by anything this file invents. A renderer that invents is
# a renderer that eventually disagrees with the other one.
#
# It lives in its own file because `draw_layer.gd` is one pass over a snapshot
# and its two effect functions had grown into most of a file on their own, with
# the section arithmetic they have to sit next to. The arithmetic stays there;
# the shapes are here.
#
# Everything below is drawn onto a CanvasItem whose material is additive, and
# that is the constraint the whole file is written around. A dark pixel added to
# the framebuffer is not a dark pixel, it is nothing at all — so matter cannot be
# drawn as a filled body. It is drawn as a lit rim around an empty middle, which
# is what the eye needs to read "solid object" anyway. That is why a mine, a
# shell and a missile are rings and outlines rather than discs.
#
# Determinism, because a screenshot is evidence: nothing here reads the clock,
# the frame counter, the frame rate or the simulation's RNG. Every value drawn
# comes out of the snapshot, and where a shape needs a phase — a rotary mount's
# barrels, a raking burst — it is a pure function of the muzzle's own position
# and aim. That is not the same as an index into the flash buffer, which is
# compacted: an index shifts the moment another gun's flash expires, and the
# barrels would jump.
extends RefCounted

# The generated snapshot layout, read here directly instead of through
# HulkfallBattle.
#
# That is not a style preference, it is the bug that caused half of this file to
# exist. HulkfallBattle re-exports the layout for the drawing code, and it
# re-exports six of the eight spread patterns: HF_SPREAD_SWEEP and
# HF_SPREAD_SPIRAL were never carried across. Those two are the starting
# autocannon and the point-defence laser — the most-fired weapons in the game —
# and a pattern the drawing code cannot name is a pattern that falls through to
# the generic branch, which is exactly what had happened to both of them. The
# constants below come from the same generated file the re-export does, so this
# is the copy that cannot be missing one.
const L := preload("res://scripts/hf_layout.gd")


# ── primitives ───────────────────────────────────────────────────────────────

# One glowing disc, from the same radial falloff sprite the rest of the layer
# uses: a squared ramp, because a linear one reads as a flat disc with a hard
# edge once it is blended additively.
static func blob(c: CanvasItem, soft: Texture2D, centre: Vector2, r: float, col: Color) -> void:
	if r <= 0.02 or col.a <= 0.004:
		return
	c.draw_texture_rect(soft, Rect2(centre.x - r, centre.y - r, r * 2.0, r * 2.0), false, col)

# A stroked circle: the outline that makes a body read as a body under a blend
# mode that cannot draw one, and the front leaving a hit.
static func ring(c: CanvasItem, centre: Vector2, r: float, width: float, col: Color) -> void:
	if r <= 0.05 or col.a <= 0.004:
		return
	c.draw_arc(centre, r, 0.0, TAU, 32, col, lw(width), true)

# A line width in world units, floored so that a hairline stays visible.
static func lw(w: float) -> float:
	return maxf(0.7, w)

# Enemy fire, told apart from the player's without throwing away what the round
# says about itself.
#
# The player has to be able to tell, at a glance, which tracers are theirs and
# which are about to hit them — and they also have to be able to tell an ion
# bolt from a railgun slug, which is what "you can see what is being fired at
# you" means in practice. The version this replaces bought the first with the
# second: it squeezed every enemy round towards a warm grey, so a cyan ion and an
# amber autocannon arrived looking like the same dull tracer, and the only thing
# left to read was direction.
#
# Cooling the round by *scaling* it keeps both. Same hue, same ratio between the
# channels, slightly lower brightness and a touch more blue than red: enemy fire
# still reads cooler and dimmer than the player's, and it still reads as the
# weapon that fired it.
static func hostile(col: Color) -> Color:
	return Color(col.r * 0.72, col.g * 0.74, col.b * 0.80, col.a)

# A phase for shapes that need one, stable from frame to frame for one hardpoint
# and different between two guns firing on the same frame. See the note at the
# top about why this is not the flash's index.
static func phase_of(pos: Vector2, aim: float) -> float:
	return aim + pos.x * 0.017 + pos.y * 0.021


# ── rounds in flight ─────────────────────────────────────────────────────────

# How large a round is drawn, as a fraction of its collision radius.
#
# The user's words were "снаряды меньше" — make the rounds smaller — and the
# measurement says something more specific than that. Counted off a reference
# frame and off one of ours (`tools/look-at-frame.py`, tables in
# docs/reference.md §4), a round in flight is 2 to 3 pixels wide and 5 to 6 long
# in both games: the bright core is already the right size and always was.
#
# What is not the right size is what the core is drawn on top of. An autocannon
# round is a white blob of `radius * 1.1` sitting inside a glow of
# `radius * 4.0`, which at zoom 1.35 is a 7-pixel head in a 27-pixel halo. The
# eye reads the halo, so the round reads as a fat pill — and no threshold that
# finds the core will ever report that, which is why this took a measurement
# rather than an opinion. Starsector's rounds have almost no halo: they are a
# bright line with a bright head and the dark is right up against them.
#
# Scaling `radius` once, here, is deliberately the whole implementation. Every
# shape below is expressed as a multiple of `radius`, so one factor shrinks the
# heads, the halos, the shell bodies and the tracer underlays together and
# cannot leave one of them out. The two hard-coded lengths below — the needle's
# 11-unit hairline and the missile's 12-unit exhaust — are *not* multiples of
# the radius and are *not* scaled, because length is the one dimension the
# reference has more of than we do, not less.
#
# The number itself is not written here. It lives in src/game/projectile.h and
# arrives through the generated layout, because the C renderer draws the same
# rounds and two copies of a constant is how the two renderers stop agreeing —
# which this project has already paid for once.
#
# The collision radius in the simulation is untouched: this is the fourth
# question a round is asked (what it is, what it does, what it looks like, how
# big it is drawn), and only the last one moves.
const ROUND_DRAW := L.HF_PROJ_DRAW

# And the second scale, for the rounds that are lumps of metal.
#
# The kinetic styles are shrunk again — "сделай кинетические боеприпасы меньше" —
# and the energy ones stay where the measurement above put them: what is drawn
# for plasma, ion, a mine or a drone gun is the light the round is made of, and
# what is drawn for a bullet, a needle and a railgun slug is the round. Both
# numbers come from the generated layout, so only the classification lives here;
# its C twin is hf_proj_draw_scale in src/game/projectile.h, next to the styles
# themselves, and the two lists are the same three styles.
static func round_draw(style: int) -> float:
	match style:
		HulkfallBattle.PS_PLAIN, HulkfallBattle.PS_NEEDLE, HulkfallBattle.PS_LANCE:
			return L.HF_PROJ_DRAW_KINETIC
		_:
			return ROUND_DRAW

# One round. `style` is what the weapon declared itself to be; `kind` is how the
# collision layer treats it. Style wins, because an ion bolt, a plasma bolt and a
# point-defence needle are all "a bullet" to the collision code and nothing alike
# to the eye — and telling them apart is most of what a player reads in a fight.
#
# `u` is the unit direction of travel and `sp` the speed, both handed in by the
# caller so the arithmetic that has to know them happens once.
static func shot(c: CanvasItem, soft: Texture2D, style: int, kind: int, pos: Vector2, prev: Vector2, u: Vector2,
		sp: float, radius: float, spin: float, col: Color) -> void:
	var side := u.orthogonal()
	radius *= round_draw(style)
	match style:
		HulkfallBattle.PS_BLOOM:
			# Plasma: a ball of light that swells as it flies, not a streak. The
			# breathing is driven by the round's own spin, so it pulses at a fixed
			# rate rather than flickering with the frame rate. The wake behind it
			# is what says it is moving: without one, a ball of light is a lamp,
			# and a lamp gives the player no idea which way the shot is going.
			var pulse := 1.0 + 0.16 * sin(spin * 1.7)
			var r := radius * pulse
			blob(c, soft, pos - u * r * 1.6, r * 1.05, Color(col.r, col.g, col.b, 0.20))
			blob(c, soft, pos - u * r * 3.4, r * 0.62, Color(col.r, col.g, col.b, 0.10))
			blob(c, soft, pos, r * 2.6, Color(col.r, col.g, col.b, 0.22))
			blob(c, soft, pos, r * 1.5, Color(col.r, col.g, col.b, 0.45))
			blob(c, soft, pos, r * 0.7, Color(1.0, 1.0, 1.0, 1.0))

		HulkfallBattle.PS_ARC:
			# Ion: a bolt rather than a streak. Short segments hung off the line of
			# travel and jittered by the round's own spin, so it crackles as it
			# goes instead of sliding along like a tracer. Drawn three times — a
			# wide sheath, the bolt, and a white filament inside it — because a
			# single hairline at this zoom is what made the ion cannon read as
			# nothing at all next to the autocannon's tracer.
			var len := radius * 4.4
			var pts := PackedVector2Array([pos])
			for seg in range(1, 4):
				var frac := float(seg) / 3.0
				var j := sin(spin * 2.7 + float(seg) * 2.1) * radius * 0.85
				pts.append(pos - u * len * frac - side * j)
			c.draw_polyline(pts, Color(col.r, col.g, col.b, 0.30), lw(radius * 1.5), true)
			c.draw_polyline(pts, Color(col.r, col.g, col.b, 0.85), lw(radius * 0.5), true)
			c.draw_polyline(pts, Color(1.0, 1.0, 1.0, 0.50), lw(radius * 0.16), true)
			blob(c, soft, pos, radius * 1.7, Color(col.r, col.g, col.b, 0.55))
			blob(c, soft, pos, radius * 0.9, Color(1.0, 1.0, 1.0, 1.0))

		HulkfallBattle.PS_CHARGE:
			# A mine is matter, not light, so it cannot be drawn as light: a
			# filled disc under an additive blend is a grey smudge, while a closed
			# outline with a dim middle is read as a body. The blink is the whole
			# tell that the charge is live and not a piece of someone's wreckage,
			# and the spines turning with the round's own spin are what make it
			# look like it is tumbling rather than sliding.
			var blink := 0.22 + 0.78 * maxf(0.0, sin(spin * 1.1))
			c.draw_circle(pos, radius * 0.8, Color(58.0 / 255.0, 54.0 / 255.0, 50.0 / 255.0, 240.0 / 255.0))
			ring(c, pos, radius * 0.92, radius * 0.18, Color(col.r, col.g, col.b, 0.28 + 0.55 * blink))
			for spine in 6:
				var sa := spin * 0.35 + TAU * float(spine) / 6.0
				var dir := Vector2(cos(sa), sin(sa))
				c.draw_line(pos + dir * radius * 0.9, pos + dir * radius * 1.6,
						Color(col.r, col.g, col.b, 0.18 + 0.45 * blink), lw(radius * 0.13), true)
			blob(c, soft, pos, radius * 0.55, Color(col.r, col.g, col.b, 0.25 + 0.75 * blink))

		HulkfallBattle.PS_PLAIN:
			# The declared plain round: a bullet. Same rule as the fallback below
			# — a streak with a floor under it and a head brighter than the body,
			# because a round that is a dot is a round nobody watches — drawn a
			# little tighter, since a bullet is smaller than a shell.
			var bspan := clampf(9.0 + sp * 0.018, 9.0, 22.0)
			var btail := pos - u * bspan
			c.draw_line(btail, pos, Color(col.r, col.g, col.b, 0.28), lw(radius * 2.0), true)
			c.draw_line(btail, pos, col, lw(radius * 0.9), true)
			blob(c, soft, pos, radius * 3.6, Color(col.r, col.g, col.b, 0.40))
			blob(c, soft, pos, radius * 1.1, Color(1.0, 1.0, 1.0, 0.98))

		HulkfallBattle.PS_NEEDLE:
			# Thin, very fast, barely there: a long hairline and a small head. The
			# halo is kept tight so the needle stays the smallest round on screen —
			# that smallness is the tell that it is a point-defence round and not a
			# main gun.
			c.draw_line(pos, pos - u * 11.0, Color(col.r, col.g, col.b, 0.90), lw(0.3), true)
			blob(c, soft, pos, radius * 3.0, Color(col.r, col.g, col.b, 0.35))
			blob(c, soft, pos, radius * 1.4, Color(1.0, 1.0, 1.0, 1.0))

		HulkfallBattle.PS_DRONE:
			# An escort's gun: small, cool, green. Rounder and dimmer than a
			# needle, with the glow doing more of the work than the streak — and
			# with the same small white head every round carries, so that even the
			# quietest gun on the field is unmistakably a live round.
			c.draw_line(pos, pos - u * 9.0, Color(col.r, col.g, col.b, 0.85), lw(0.4), true)
			blob(c, soft, pos, radius * 2.6, Color(col.r, col.g, col.b, 0.40))
			blob(c, soft, pos, radius * 0.85, Color(1.0, 1.0, 1.0, 0.95))

		HulkfallBattle.PS_LANCE:
			# A lance is a line rather than a dot, and its length comes from its
			# own speed, so the lance battery draws a longer one than the railgun
			# without either of them stating a length. The wide dim pass under the
			# two bright ones is the light coming off the round rather than the
			# round itself.
			var llen := 18.0 + sp * 0.022
			c.draw_line(pos, pos - u * llen, Color(col.r, col.g, col.b, 0.22), lw(2.4), true)
			c.draw_line(pos, pos - u * llen, Color(col.r, col.g, col.b, 0.95), lw(0.5), true)
			c.draw_line(pos, pos - u * llen * 0.55, Color(1.0, 1.0, 1.0, 1.0), lw(0.5), true)
			blob(c, soft, pos, radius * 2.4, Color(col.r, col.g, col.b, 0.45))
			blob(c, soft, pos, radius * 1.7, Color(1.0, 1.0, 1.0, 1.0))

		_:
			# No style declared, so fall back on what the round is. Kind is the
			# older and coarser of the two questions, and it still has to answer
			# for anything the style list does not cover.
			match kind:
				HulkfallBattle.PK_SLUG:
					# A railgun round is a line, not a dot: the length is the tell
					# that it will go through whatever it meets.
					var slen := 26.0
					c.draw_line(pos, pos - u * slen, Color(col.r, col.g, col.b, 0.25), lw(2.4), true)
					c.draw_line(pos, pos - u * slen, Color(col.r, col.g, col.b, 0.95), lw(0.5), true)
					c.draw_line(pos, pos - u * slen * 0.5, Color(1.0, 1.0, 1.0, 1.0), lw(0.5), true)
					blob(c, soft, pos, radius * 2.2, Color(col.r, col.g, col.b, 0.40))

				HulkfallBattle.PK_SHELL:
					# A shell is matter with a burning base. Drawn as one blob it
					# was indistinguishable at a glance from a plasma round, which
					# is the one thing an HE round must not be: the rim says
					# "body", the white nose says "coming at you", and the warm
					# trail behind it says which way it is going.
					c.draw_line(pos, pos - u * radius * 5.0, Color(1.0, 0.60, 0.26, 0.28), lw(radius * 0.7), true)
					blob(c, soft, pos, radius * 2.8, Color(col.r, col.g, col.b, 0.22))
					ring(c, pos, radius * 1.05, radius * 0.24, Color(col.r, col.g, col.b, 0.95))
					blob(c, soft, pos, radius * 0.70, Color(1.0, 0.96, 0.86, 0.95))

				HulkfallBattle.PK_MISSILE:
					# A missile is a body, a plume and a wisp of exhaust smoke. It
					# used to be a 12-unit line and a dot, which is why a salvo in
					# flight read as sparks rather than as four tubes of ordnance
					# crossing the screen toward something.
					var tail := pos - u * radius * 2.4
					c.draw_line(pos, tail, Color(0.86, 0.84, 0.80, 0.50), lw(radius * 0.75), true)
					c.draw_line(tail, tail - u * radius * 1.5, Color(1.0, 0.60, 0.24, 0.70), lw(radius * 1.05), true)
					blob(c, soft, tail - u * radius * 0.9, radius * 1.7, Color(1.0, 0.56, 0.20, 0.40))
					blob(c, soft, pos, radius * 1.3, Color(1.0, 0.95, 0.88, 0.95))

				_:
					# Everything else is a tracer: the streak from last tick's
					# position to this one, which is what makes fast fire legible.
					# Three passes, brightest at the head, so the round has a front
					# and a back instead of being a line of even weight.
					# The streak is as long as the round is fast.
					#
					# A tracer drawn from last tick's position is as long as the
					# round travelled in a tick, which is the right shape and the
					# wrong length: at sixty ticks a second a 460-unit round moves
					# under eight units a frame, and a dash eight units long is a
					# dot with a smear on it. Measured against the reference
					# frames, a round there reads as a dash of ten to twenty
					# pixels with a bright head — so the streak has a floor and
					# grows with speed, and the head is drawn brighter and larger
					# than the body. What a player needs from a round in flight is
					# not its exact position but which way it is going and how
					# fast, and both of those are the streak.
					var span := clampf(10.0 + sp * 0.020, 10.0, 26.0)
					var tailp := pos - u * span
					c.draw_line(tailp, pos, Color(col.r, col.g, col.b, 0.30), lw(radius * 2.4), true)
					c.draw_line(tailp, pos, col, lw(radius * 1.0), true)
					c.draw_line(tailp, pos - u * span * 0.35, Color(1.0, 0.97, 0.90, 0.85), lw(radius * 0.5), true)
					blob(c, soft, pos, radius * 4.2, Color(col.r, col.g, col.b, 0.42))
					blob(c, soft, pos, radius * 2.6, Color(col.r, col.g, col.b, 0.55))
					blob(c, soft, pos, radius * 1.2, Color(1.0, 1.0, 1.0, 0.98))


# ── muzzle flashes ───────────────────────────────────────────────────────────
#
# The shape of a gun's flash is decided by the pattern it fires, not by the gun:
# a shotgun blooms down its cone, a launcher throws a ring, a rotary mount shows
# its barrels going round, a mine layer coughs backward because that is where the
# canister goes. A player reads what is being fired from the flash as well as
# from the rounds, and that matters most in the fraction of a second before the
# rounds arrive.
#
# Eight patterns, eight shapes. Five of them used to share one: RING and STAR
# were the same picture, RIPPLE was drawn as a LANCE it has nothing in common
# with, and SWEEP and SPIRAL — the starting autocannon and the point-defence
# gun, the two most-fired weapons in the game — fell through to a generic blob
# with no shape of their own at all. That is the whole of "you can tell what is
# shooting at you from the flash": a player who never sees two patterns differ
# never learns there was anything to read.
#
# `t` is the flash strength: 1 on the tick the gun fired, decaying to 0. The star
# is biggest immediately and shrinks with `t`, while a heat ball expands behind
# it, so the flash reads as something that happened rather than as a lamp.
#
# `fired` is 1 on the barrel that actually fired and 0 on its idle siblings. The
# snapshot already scales an idle barrel's flash to a quarter; this draws that
# quarter as what it is — a hot barrel — instead of as the same shape at a
# quarter alpha, which on a two-gun hull reads as four guns.
static func flash(c: CanvasItem, soft: Texture2D, pos: Vector2, aim: float, cal: float, hot: Color, t: float,
		pattern: int, pellets: int, spread: float, fired: bool) -> void:
	if t <= 0.004:
		return
	var fwd := Vector2(cos(aim), sin(aim))
	var side := fwd.orthogonal()

	if not fired:
		blob(c, soft, pos, cal * 0.34, Color(hot.r, hot.g, hot.b, 0.18 * t))
		blob(c, soft, pos, cal * 0.13, Color(1.0, 1.0, 1.0, 0.30 * t))
		return

	# The heat ball, left behind by the star. It grows while the star shrinks,
	# and it is the part of a volley still visible a moment later.
	blob(c, soft, pos + fwd * cal * 0.4, cal * (0.9 + 1.9 * (1.0 - t)),
			Color(1.0, 0.72, 0.44, 0.06 + 0.10 * (1.0 - t)))

	# Then the shape the pattern asks for. `r` is the star's radius.
	var r := cal * (0.75 + 1.35 * t)

	match pattern:
		L.HF_SPREAD_CONE:
			if pellets > 1:
				# A fan of light down the cone the pellets just went down, with
				# the lines drawn: the lobes alone say "several", the lines say
				# "spread", which is the thing a shotgun has to say before the
				# pellets arrive.
				for j in range(-1, 2):
					var a := aim + float(j) * spread * 0.75
					var dir := Vector2(cos(a), sin(a))
					var rr := r if j == 0 else r * 0.62
					c.draw_line(pos, pos + dir * cal * 1.1, Color(hot.r, hot.g, hot.b, 0.35 * t), lw(cal * 0.10), true)
					blob(c, soft, pos + dir * 7.0, rr, Color(hot.r, hot.g, hot.b, 0.75 * t))
			else:
				# One round down a cone a hair wide: a beam, not a bang. It gets a
				# long thin line down the bore rather than a puff, because that is
				# the difference between a beam weapon and a cannon and it is
				# visible before the beam itself is.
				c.draw_line(pos, pos + fwd * cal * 2.6, Color(hot.r, hot.g, hot.b, 0.45 * t), lw(cal * 0.13), true)
				blob(c, soft, pos, r * 0.85, Color(hot.r, hot.g, hot.b, 0.85 * t))

		L.HF_SPREAD_RING:
			# A launcher that fires on every bearing at once: the tubes are the
			# shape, so the flash is a ring of lobes with the ring itself drawn.
			# STAR shares the lobes and not the circle — a burst that goes
			# everywhere and a pod that fires on bearings are different weapons,
			# and the stroked circle is what keeps them apart.
			var count := 8 if pellets > 6 else 5
			ring(c, pos, r * 1.1, maxf(1.0, cal * 0.10), Color(hot.r, hot.g, hot.b, 0.45 * t))
			for j in count:
				var a := TAU * float(j) / float(count) + aim
				blob(c, soft, pos + Vector2(cos(a), sin(a)) * r * 1.1, r * 0.45, Color(hot.r, hot.g, hot.b, 0.75 * t))
			blob(c, soft, pos, r * 0.8, Color(1.0, 1.0, 1.0, t))

		L.HF_SPREAD_STAR:
			# The same idea taken further: lobes all round *and* two long spines,
			# so a shrapnel burst and a missile pod are not the same picture. The
			# spines are the tell that this one is not aimed anywhere, and the
			# irregular spacing is what stops it reading as a drawn asterisk.
			for j in 6:
				var a := TAU * float(j) / 6.0 + aim * 0.5
				blob(c, soft, pos + Vector2(cos(a), sin(a)) * r * 0.95, r * 0.40, Color(hot.r, hot.g, hot.b, 0.70 * t))
			for j in 2:
				var a := aim + float(j) * PI * 0.5 + 0.4
				c.draw_line(pos, pos + Vector2(cos(a), sin(a)) * r * 1.9, Color(hot.r, hot.g, hot.b, 0.55 * t),
						lw(cal * 0.16), true)
			blob(c, soft, pos, r * 0.7, Color(1.0, 1.0, 1.0, t))

		L.HF_SPREAD_LANCE:
			# A rail weapon: two rails flanking a bright line, so the flash is as
			# long as the thing it just launched. The rails are the tell that the
			# round is accelerated rather than thrown.
			var llen := r * (2.2 + float(pellets) * 0.55)
			c.draw_line(pos + side * cal * 0.22, pos + fwd * llen + side * cal * 0.22,
					Color(hot.r, hot.g, hot.b, 0.45 * t), lw(cal * 0.13), true)
			c.draw_line(pos - side * cal * 0.22, pos + fwd * llen - side * cal * 0.22,
					Color(hot.r, hot.g, hot.b, 0.45 * t), lw(cal * 0.13), true)
			c.draw_line(pos, pos + fwd * llen * 1.15, Color(hot.r, hot.g, hot.b, 0.75 * t), lw(cal * 0.22), true)
			c.draw_line(pos, pos + fwd * llen * 0.7, Color(1.0, 1.0, 1.0, t), lw(cal * 0.12), true)
			blob(c, soft, pos, r, Color(1.0, 1.0, 1.0, t))

		L.HF_SPREAD_RIPPLE:
			# A mine layer is not a gun: the canister leaves slowly and the tube
			# coughs. Drawing this as a lance, which is what it used to be, put a
			# long bright line out of a weapon that fires at forty units a second
			# — the flash said "railgun" while the round said "mine", and the
			# round is the slower thing to arrive.
			blob(c, soft, pos + fwd * cal * 0.6, r * 1.1, Color(hot.r, hot.g, hot.b, 0.55 * t))
			for j in range(-1, 2):
				var a := aim + PI + float(j) * 0.55
				c.draw_line(pos, pos + Vector2(cos(a), sin(a)) * r * 1.5, Color(hot.r, hot.g, hot.b, 0.45 * t),
						lw(cal * 0.16), true)
			ring(c, pos + fwd * cal * 0.5, r * 0.75, maxf(1.0, cal * 0.10), Color(1.0, 0.90, 0.75, 0.35 * t))

		L.HF_SPREAD_SWEEP:
			# The autocannon — the gun the player starts with and fires most — and
			# it had no shape here at all. Its volley walks from one side of its
			# cone to the other, so its flash does too: the star kicks sideways
			# with the aim the turret is already sweeping, and the two dimmer
			# lobes trailing it are the rounds before this one in the burst. What
			# a burst of autocannon should look like is a rake, not a pulse, and
			# the sideways smear is the difference.
			var kick := sin(aim * 2.0) * r * 0.5
			blob(c, soft, pos + side * kick, r * 0.95, Color(hot.r, hot.g, hot.b, 0.85 * t))
			blob(c, soft, pos + side * (kick - r * 0.55), r * 0.38, Color(hot.r, hot.g, hot.b, 0.40 * t))
			blob(c, soft, pos + side * (kick + r * 0.55), r * 0.38, Color(hot.r, hot.g, hot.b, 0.40 * t))
			c.draw_line(pos, pos + fwd * r * 1.8, Color(hot.r, hot.g, hot.b, 0.65 * t), lw(cal * 0.22), true)
			blob(c, soft, pos, r * 0.45, Color(1.0, 1.0, 1.0, t))

		L.HF_SPREAD_SPIRAL:
			# A rotary mount: three muzzles going round. The point-defence laser
			# and the gatling battery both fire faster than a flash decays, so
			# this one is on screen almost continuously and it is the picture the
			# player sees most of. The phase rides on the mount's own aim and on
			# where the hardpoint is, which is what makes the barrels turn as the
			# gun tracks instead of standing still.
			var ph := phase_of(pos, aim)
			for j in 3:
				var a := ph + TAU * float(j) / 3.0
				blob(c, soft, pos + Vector2(cos(a), sin(a)) * r * 0.72, r * 0.42, Color(hot.r, hot.g, hot.b, 0.80 * t))
			blob(c, soft, pos, r * 0.72, Color(hot.r, hot.g, hot.b, 0.60 * t))
			blob(c, soft, pos, r * 0.42, Color(1.0, 1.0, 1.0, t))

		L.HF_SPREAD_SCATTER:
			# Crude: one big, off-centre flash. The offset walks with the aim
			# rather than with any random stream, because the renderer must never
			# draw from the simulation's RNG — doing so would make the frame rate
			# part of the simulation. The shock ring is what separates a mortar
			# from the plasma cannon, which shares this pattern: a mortar is a
			# blast, and a blast arrives with a front.
			var wob := sin(aim * 2.0) * r * 0.35
			ring(c, pos, r * (1.5 + 1.4 * (1.0 - t)), maxf(1.0, cal * 0.09), Color(hot.r, hot.g, hot.b, 0.30 * t))
			blob(c, soft, pos + Vector2(wob, -wob * 0.6), r * 1.35, Color(hot.r, hot.g, hot.b, 0.80 * t))

		_:
			# A plain barrel: a compact star with a spike down the bore.
			c.draw_line(pos, pos + fwd * r * 1.3, Color(hot.r, hot.g, hot.b, 0.60 * t), lw(cal * 0.20), true)
			blob(c, soft, pos, r * 0.85, Color(hot.r, hot.g, hot.b, 0.85 * t))

	# The star itself, over whatever shape the pattern drew: a cross of two spikes
	# along the bore and across it, with a white core. A gun flash is directional
	# and it is a point, and this is the part that says so — it is shared by every
	# pattern because a player has to be able to tell "a gun fired at me" before
	# they can tell which gun. It is also the only part an idle barrel gets, one
	# branch above.
	c.draw_line(pos, pos + fwd * cal * (1.4 + 1.1 * t), Color(1.0, 0.96, 0.88, 0.85 * t), lw(cal * 0.20), true)
	c.draw_line(pos - side * cal * 0.55 * t, pos + side * cal * 0.55 * t, Color(1.0, 0.94, 0.86, 0.55 * t),
			lw(cal * 0.13), true)
	blob(c, soft, pos, cal * (0.45 + 0.45 * t), Color(1.0, 1.0, 1.0, minf(1.0, 1.35 * t)))
	blob(c, soft, pos, cal * (1.5 + 0.6 * t), Color(hot.r, hot.g, hot.b, 0.30 + 0.35 * t))

	# A capital's gun is a shock, not a spark: only the big bores get a front, so
	# the ring stays a size cue rather than decoration on every pistol.
	if cal >= 9.0:
		ring(c, pos, cal * (1.2 + 2.4 * (1.0 - t)), maxf(1.0, cal * 0.07), Color(hot.r, hot.g, hot.b, 0.28 * t))


# ── hits ─────────────────────────────────────────────────────────────────────
#
# A hit has to feel like it landed, and the particle pass on its own does not do
# that. It draws the simulation's own flash as a soft, wide puff — the glow of
# the thing that was hit — and it draws sparks as one-pixel lines in their own
# colour; what is missing is a *point*. A hit with no point is a bruise rather
# than a strike, and a ricochet that throws eighteen hairlines reads as scratches
# on the screen rather than as hot metal coming off a plate.
#
# So this adds the two things that make an arrival read: a saturated core exactly
# where the round connected, and a thin front leaving it. It is additive, so it
# brightens what the particle pass already drew rather than replacing it.
#
# It is drawn from the muzzle-flash pass rather than from the particle pass
# because the two are one subject — the light a shot makes — and that subject has
# two moments: the one at the muzzle and the one at the far end. The particle
# pass keeps drawing the smoke and the body of it. This is the light.
static func impact_light(c: CanvasItem, soft: Texture2D, f: PackedFloat32Array, i: PackedInt32Array, fx_at: int,
		i_fx: int, n_fx: int) -> void:
	for p in n_fx:
		var kind := i[i_fx + p * HulkfallBattle.SFI_STRIDE]
		# Smoke and blood are matter, and the ships pass already owns them.
		if kind == HulkfallBattle.FX_SMOKE or kind == HulkfallBattle.FX_BLOOD:
			continue
		var b := fx_at + p * HulkfallBattle.SH_FX
		var life := f[b + HulkfallBattle.SF_LIFE]
		if life <= 0.02:
			continue
		var pos := Vector2(f[b + HulkfallBattle.SF_X], f[b + HulkfallBattle.SF_Y])
		var size := f[b + HulkfallBattle.SF_SIZE]
		var col := Color(f[b + HulkfallBattle.SF_R], f[b + HulkfallBattle.SF_G], f[b + HulkfallBattle.SF_B], 1.0)

		if kind == HulkfallBattle.FX_FLASH:
			# The impact itself: a white-hot point, the colour of what was hit
			# around it, and — for anything with size to it, a wound or a module
			# coming apart or a hull going up — a front travelling outward. A
			# graze throws a spark and a point, and a hit that took a plate off
			# throws a ring, so the size of the wound is readable from the hit.
			var lit := minf(1.0, life * 1.35)
			var core := maxf(1.0, size * 0.42)
			blob(c, soft, pos, core * 2.1, Color(col.r, col.g, col.b, 0.50 * lit))
			blob(c, soft, pos, core, Color(1.0, 0.98, 0.94, lit))
			if size > 4.0:
				ring(c, pos, size * (0.30 + 0.80 * (1.0 - life)), maxf(1.0, size * 0.10),
						Color(col.r, col.g, col.b, 0.55 * life * life))
		elif kind == HulkfallBattle.FX_SPARK:
			# Every spark gets a head. The particle pass draws the streak, which
			# says which way the metal went; the head is what says it is hot, and
			# it is the difference between a ricochet and a scratch.
			blob(c, soft, pos, size * 1.7, Color(col.r, col.g, col.b, 0.35 * life))
			blob(c, soft, pos, maxf(0.9, size * 0.55), Color(1.0, 0.96, 0.90, minf(1.0, life * 1.4)))
