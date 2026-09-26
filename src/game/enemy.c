// enemy.c — see enemy.h.
#include "enemy.h"

#include "game/weapons.h"

#include <math.h>
#include <string.h>

void hf_enemy_pool_init(hf_enemy_pool *p) { memset(p, 0, sizeof *p); }

hf_enemy *hf_enemy_claim(hf_enemy_pool *p, float px, float py) {
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    if (!p->items[i].alive) {
      p->items[i].alive = true;
      p->live++;
      return &p->items[i];
    }
  }

  // Full. Take the one furthest away: recycling the nearest would make an
  // enemy vanish in front of the player.
  hf_enemy *worst = NULL;
  float worst_d2 = -1.0f;
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    hf_enemy *e = &p->items[i];
    const float dx = e->ship.x - px, dy = e->ship.y - py;
    const float d2 = dx * dx + dy * dy;
    if (d2 > worst_d2) {
      worst_d2 = d2;
      worst = e;
    }
  }
  if (worst) {
    hf_ship_detach(&worst->ship);
    memset(worst, 0, sizeof *worst);
    worst->alive = true;
  }
  return worst;
}

// Shortest signed angle from a to b, in [-pi, pi]. Turning the long way round
// is what makes a ship look like it is panicking.
static float angle_delta(float a, float b) {
  float d = b - a;
  while (d > 3.14159265f) d -= 6.28318531f;
  while (d < -3.14159265f) d += 6.28318531f;
  return d;
}

// The heading that points the nose at (dx, dy).
//
// The nose is along -Y at rot 0, so forward is (sin rot, -cos rot) and the
// inverse is atan2(dx, -dy). Getting this wrong is the classic three-in-the-
// morning bug: the ship flies sideways and looks broken.
static float heading_towards(float dx, float dy) { return atan2f(dx, -dy); }

// What each faction fields, by size.
//
// The class is the job and the faction is the accent. A screen closes, a line
// circles, a heavy closes and unloads, a capital stands off — that is what the
// words mean, and it is what a player learns to read at a glance. Then the fleet
// moves it by at most one step, because the same job done by different fleets is
// what a faction *is*: TRI never stands still, Ludd never circles, a pirate
// never holds a line, and the swarm has one idea.
//
// It used to be the other way round: a role per faction, with the size deciding
// only between two of them. A pirate fighter and a pirate cruiser were then the
// same enemy at different sizes, and ORBIT — the circling behaviour — was
// assigned to one hull in the whole game, which is why it had never been seen
// working.
hf_ai_kind hf_enemy_role_for(hf_faction faction, hf_size_class size) {
  hf_ai_kind role;
  switch (size) {
    case HF_SIZE_FIGHTER:
      role = HF_AI_SEEK; // the screen: it comes at you and it does not stop
      break;
    case HF_SIZE_FRIGATE:
    case HF_SIZE_DESTROYER:
      role = HF_AI_ORBIT; // the line: circles the fight and shoots into it
      break;
    case HF_SIZE_CRUISER:
      role = HF_AI_BRAWL; // the heavy: closes, takes the hits, unloads
      break;
    case HF_SIZE_CAPITAL:
    default:
      role = HF_AI_KITE; // the capital: stands off and bombards
      break;
  }

  // One step at most, and only for the classes the player did not name.
  //
  // A cruiser that closes and a capital that stands off are the two behaviours
  // the user asked for by name, so they are not the fleet's to move: whatever
  // the colours, a heavy comes in and a capital does not. Everything smaller is
  // where a fleet's character is visible.
  const bool fixed_by_the_brief = (size == HF_SIZE_CRUISER || size == HF_SIZE_CAPITAL);
  if (fixed_by_the_brief) return role;

  switch (faction) {
    case HF_FACTION_TRI:
      // Nothing stands, nothing comes inside its own reach.
      if (role == HF_AI_SEEK) role = HF_AI_ORBIT;
      else if (role == HF_AI_ORBIT) role = HF_AI_KITE;
      break;
    case HF_FACTION_LUDD:
      // Fanatics, and slow with it: they do not circle.
      if (role == HF_AI_ORBIT) role = HF_AI_BRAWL;
      break;
    case HF_FACTION_PIRATE:
      // No plan worth the name — but a destroyer still circles, because that is
      // what the hull is for, and a pirate's character is already in its speed,
      // its gunnery and how close it likes to be.
      break;
    case HF_FACTION_SWARM:
      // Everything comes.
      role = HF_AI_SEEK;
      break;
    case HF_FACTION_REMNANT:
      // Grown over a hull that was built: it keeps the hull's discipline.
      break;
    case HF_FACTION_HEGEMONY:
    default:
      // Orthodox: the class table as written, which is the fleet's character.
      break;
  }
  return role;
}

float hf_enemy_role_standoff(hf_ai_kind role, hf_faction faction) {
  float base = 0.0f;
  switch (role) {
    case HF_AI_KITE: base = 400.0f; break;
    // A brawler is inside a kiter's reach and outside contact: it closes to
    // where its short guns work and *shoots*. The first value tried here was
    // 145, and measured on the swarm bot it turned brawlers into rams — the bot
    // died at 13 s where it had lasted 16, with no kill at all. Ramming is the
    // screen's job; a heavy that closes and unloads has to stop short of it.
    case HF_AI_BRAWL: base = 185.0f; break;
    case HF_AI_ORBIT: base = 240.0f; break;
    case HF_AI_SEEK:
    default: return 0.0f;
  }
  switch (faction) {
    case HF_FACTION_PIRATE: return base * 0.85f;  // in your face, by preference
    case HF_FACTION_TRI: return base * 1.15f;     // and then further out again
    case HF_FACTION_LUDD: return base * 0.95f;
    case HF_FACTION_SWARM: return base * 0.85f;
    case HF_FACTION_REMNANT: return base * 1.05f;
    case HF_FACTION_HEGEMONY:
    default: return base;
  }
}

void hf_enemy_tick(hf_enemy *e, float dt, const hf_ship *player, hf_proj_pool *shots, hf_rng *rng) {
  if (!e->alive) return;
  hf_ship *s = &e->ship;

  if (e->spawn_anim > 0.0f) e->spawn_anim = fmaxf(0.0f, e->spawn_anim - dt * 2.0f);
  if (s->flash > 0.0f) s->flash = fmaxf(0.0f, s->flash - dt * 4.5f);
  if (e->muzzle > 0.0f) e->muzzle = fmaxf(0.0f, e->muzzle - dt * 4.5f);

  float want_x = 0.0f, want_y = 0.0f;
  float dist = 1e9f;

  if (player) {
    const float dx = player->x - s->x, dy = player->y - s->y;
    dist = sqrtf(dx * dx + dy * dy) + 1e-3f;
    const float nx = dx / dist, ny = dy / dist;

    switch (e->ai) {
      case HF_AI_KITE:
        // Close in if too far, back off if too close, and slide sideways in
        // between so it is not a stationary target.
        if (dist > e->standoff * 1.15f) {
          want_x = nx;
          want_y = ny;
        } else if (dist < e->standoff * 0.85f) {
          want_x = -nx;
          want_y = -ny;
        }
        want_x += -ny * 0.7f;
        want_y += nx * 0.7f;
        break;
      case HF_AI_ORBIT:
        // A ring, not a spiral.
        //
        // This wanted the tangent and nothing else, so a hull held whatever
        // radius it happened to arrive at and drifted inward every time its turn
        // lagged. Measured, it ended up inside the player's guns — a gift — and
        // that is why the behaviour had been assigned to almost nobody. The
        // tangent is still the motion; the radial term is what makes it a circle
        // instead of a decay, and it is normalised so the correction is the same
        // strength whether the ring is large or small.
        {
          const float band = fmaxf(60.0f, e->standoff);
          float radial = (dist - e->standoff) / band;
          // Clamped, but not symmetrically: being outside the ring is corrected
          // harder than being inside it. An orbiter that drifts out of the fight
          // is useless to the player and to itself, and the tangential term is
          // what carries it out — the two are the same speed, so a hull that is
          // far out and still turning ends up widening its circle rather than
          // closing it. Measured: a frigate told to orbit swept a fine angle and
          // finished nine hundred units away.
          const float out_k = 2.2f, in_k = 1.0f;
          radial = (radial > 0.0f ? radial * out_k : radial * in_k);
          radial = radial < -1.0f ? -1.0f : (radial > 1.0f ? 1.0f : radial);
          want_x = -ny + nx * radial;
          want_y = nx + ny * radial;
        }
        break;
      case HF_AI_BRAWL:
        // Close to a middling range and hold there. Distinct from the seeker,
        // which never stops coming, and from the kiter, which never commits:
        // the brawler takes ground and then makes the player come to it.
        if (dist > e->standoff * 1.2f) {
          want_x = nx;
          want_y = ny;
        } else if (dist < e->standoff * 0.7f) {
          want_x = -nx * 0.6f - ny * 0.5f;
          want_y = -ny * 0.6f + nx * 0.5f;
        } else {
          want_x = -ny * 0.8f;
          want_y = nx * 0.8f;
        }
        break;
      case HF_AI_SEEK:
      default:
        want_x = nx;
        want_y = ny;
        break;
    }
  }

  // Turn towards the wanted heading, never instantly.
  //
  // An orbiter is the exception, and it was a bug not to make it one: ORBIT
  // steers along the tangent, so the nose followed the tangent too, and the fire
  // gate wants the nose within 0.55 radians of the target. A frigate ordered to
  // circle therefore could not shoot at all — measured, five seconds of a
  // frigate circling a stationary player at 264 units produced exactly zero
  // rounds. The nose now stays on the player while the hull thrusts along its
  // tangent, which is what "circles and shoots" means, and what a warship with
  // turrets does.
  const bool strafe = (e->ai == HF_AI_ORBIT) && player != NULL;
  const float want_rot =
      strafe ? heading_towards(player->x - s->x, player->y - s->y) : heading_towards(want_x, want_y);
  const float d = angle_delta(s->rot, want_rot);
  // The same loss the player suffers: a hull that has lost its manoeuvring
  // thrusters turns like a barge, on both sides of the fight.
  //
  // And the same inertia: the nozzles wind up towards the commanded rate instead
  // of the hull snapping to it, so a frigate is on its new heading in a third of
  // a second and a capital leans into the turn over about a second and a half.
  // Both sides run the same two numbers — see hf_ship.drive.
  const float max_turn = e->turn_rate * hf_ship_manoeuvre(s) * dt;
  const float turn_demand = d / 0.35f;
  const float turn_clamped = turn_demand > 1.0f ? 1.0f : (turn_demand < -1.0f ? -1.0f : turn_demand);
  const float spool = hf_ship_spool(s->design);
  s->steer = hf_ship_spool_step(s->steer, turn_clamped, spool * 1.6f, dt);
  s->rot += max_turn * s->steer;

  // Thrust only once roughly aligned: a ship that accelerates while still
  // turning carves a wide arc and looks like it is sliding. A strafing orbiter
  // is the exception again — it *is* sliding, on purpose, and its thrust is its
  // tangent rather than its nose.
  float ax = 0.0f, ay = 0.0f;
  if (strafe) {
    // Lateral thrust spools up rather than appearing: an orbiter that switches
    // from closing to sliding across used to reverse its velocity in one tick,
    // which is what "no mass" looks like on screen. The lag is the thruster
    // answering, and it is the same number for every hull because it is a
    // property of the model rather than of the ship.
    // Nimble hulls answer the stick, heavy ones lean into it: see
    // hf_enemy_strafe_rate. A flat rate made every orbiter drift instead of
    // circle, because its steering direction turns with the circle.
    const float spool = s->design ? hf_enemy_strafe_rate(s->design->size) : 6.0f;
    e->strafe_lag += ((1.0f) - e->strafe_lag) * fminf(1.0f, dt * spool);
    const float wl = sqrtf(want_x * want_x + want_y * want_y) + 1e-4f;
    ax = (want_x / wl) * e->speed * e->strafe_lag;
    ay = (want_y / wl) * e->speed * e->strafe_lag;
    // What the drawing reads: the drive is how hard the hull is pushing, the
    // thrusters are which way. An orbiter's push is its tangent rather than its
    // nose, and the side plumes are drawn on that side already.
    s->drive = hf_ship_spool_step(s->drive, e->strafe_lag, spool, dt);
  } else {
    const float spool_off = s->design ? hf_enemy_strafe_rate(s->design->size) : 6.0f;
    e->strafe_lag += (0.0f - e->strafe_lag) * fminf(1.0f, dt * spool_off * 0.6f);
    const float align = cosf(d);
    const float thrust = align > 0.35f ? (align - 0.35f) / 0.65f : 0.0f;
    ax = sinf(s->rot) * e->speed * thrust;
    ay = -cosf(s->rot) * e->speed * thrust;
    // The engine's own wind-up, which is what the plume is drawn from: a hull
    // that has just been given the order shows a small flame that grows, rather
    // than an instant torch under a ship that has not moved yet.
    s->drive = hf_ship_spool_step(s->drive, thrust, spool_off * 0.5f, dt);
  }

  // Same drag model as the player, so the two feel like they share a universe.
  const float k = 1.0f / (1.0f + 2.4f * dt);
  s->vx = (s->vx + ax * dt) * k;
  s->vy = (s->vy + ay * dt) * k;
  // A hull has a top speed of its own, and it is the ship's, not the blast's.
  // Without this an enemy thrown by a detonation crossed the field at whatever
  // speed the explosion gave it, which read as weightless and made knockback
  // useless as a tactic.
  {
    const float vmax = fmaxf(e->speed * HF_ENEMY_SPEED_MUL, HF_ENEMY_MIN_KNOCKBACK);
    const float v2 = s->vx * s->vx + s->vy * s->vy;
    if (v2 > vmax * vmax) {
      const float scale = vmax / sqrtf(v2);
      s->vx *= scale;
      s->vy *= scale;
    }
  }
  s->x += s->vx * dt;
  s->y += s->vy * dt;

  // Shoot, if it shoots and the player is in front of it.
  if (player && shots && e->fire_rate > 0.0f && !s->destroyed) {
    e->fire_cd -= dt;
    if (e->fire_cd <= 0.0f && dist < 620.0f) {
      // Which of this hull's guns is next, and how long its round takes to
      // arrive. Both come from the hull's own muzzle velocity, which is what the
      // lead below is measured against: a slow gun has to be aimed further
      // ahead, and aiming a slow gun as if it were a fast one is how a faction
      // ends up hitting nothing at all.
      //
      // The gun is read here and advanced only when a shot actually leaves, so a
      // hull that spends a second turning does not walk through its set without
      // firing any of it.
      const uint8_t gun_id = e->n_guns > 0 ? e->guns[e->gun % e->n_guns] : (uint8_t)HF_WPN_AUTOCANNON;
      // A battery that has been shot up fires worse, and this is the half of
      // "damaged modules work worse" that the player can see from outside: the
      // enemy that has been chewed on visibly slows down before it dies. The
      // floor is well above zero — a wrecked mount that stops firing entirely
      // reads as a dead module, and a dead module is already a thing this game
      // knows how to draw.
      const float battery = 0.45f + 0.55f * hf_ship_system_health(&e->ship, HF_CELL_WEAPON);
      const hf_weapon_def *w = &HF_WEAPONS[gun_id < HF_WPN_COUNT ? gun_id : HF_WPN_AUTOCANNON];
      // The weapon keeps its own character — a railgun is still the fastest
      // thing on the field — but every enemy round is slower than the player's
      // version of the same gun. See hf_enemy.shot_speed.
      const float muzzle_speed = e->shot_speed * (w->speed / 520.0f);

      // Where to point the gun, which is not where the player is.
      //
      // Aiming at the player's current position meant a pilot who kept moving
      // was never hit by anything: at 390 units a round takes three quarters of
      // a second to arrive, and in three quarters of a second a ship at full
      // thrust has moved a hundred and ninety units. Measured, that produced a
      // twenty-minute run won without taking a single point of damage, on full
      // shields and full armour — which is not a difficulty setting, it is the
      // absence of one.
      //
      // `lead` is how much of that flight time the gunner accounts for. It is
      // the faction's character expressed as gunnery rather than as a stat: the
      // Hegemony calculate, Ludd spray, and the difference is legible in a fight
      // without a single number being shown to the player.
      const float flight = dist / (muzzle_speed > 1.0f ? muzzle_speed : 1.0f);
      const float aim_x = player->x + player->vx * flight * e->lead;
      const float aim_y = player->y + player->vy * flight * e->lead;
      const float to_aim = heading_towards(aim_x - s->x, aim_y - s->y);
      // The turret still has to be facing the target itself — a ship that fires
      // at a point behind it because the player is sliding sideways looks broken.
      const float to_target = heading_towards(player->x - s->x, player->y - s->y);
      if (fabsf(angle_delta(s->rot, to_target)) < 0.55f) {
        // From a mount, not from the nose.
        //
        // Every enemy used to fire from a single point at the bow, which is
        // most of why they read as one weapon on different hulls even after the
        // table was wired in: a broadside fired out of the ship's nose is not a
        // broadside. The mount cycles, so a hull with four guns walks its fire
        // along them.
        //
        // And a hull with no guns left does not fire at all. It used to fall
        // back to the nose, which meant that shooting every weapon module off a
        // cruiser changed where its fire came from and nothing else: the gun on
        // the section was gone but the damage was not. "If a section carried a
        // gun and the section broke, that gun is gone" — so the search below has
        // to find a living mount or the volley does not happen.
        float mx = 0.0f, my = 0.0f;
        bool has_mount = false;
        {
          const int n_mods = s->design->n_mods;
          for (int k = 0; k < n_mods; k++) {
            const int idx = ((int)e->mount + k) % n_mods;
            if (!s->alive[idx] || s->design->mods[idx].kind != HF_CELL_WEAPON) continue;
            e->mount = (uint8_t)(idx + 1);
            const float c = cosf(s->rot), sn = sinf(s->rot);
            mx = s->x + s->design->mods[idx].wx * c - s->design->mods[idx].wy * sn;
            my = s->y + s->design->mods[idx].wx * sn + s->design->mods[idx].wy * c;
            has_mount = true;
            break;
          }
        }
        if (!has_mount) {
          e->fire_cd = (e->fire_rate / battery) * hf_rng_range(rng, 0.85f, 1.2f);
          return;
        }
        e->fire_cd = (e->fire_rate / battery) * hf_rng_range(rng, 0.85f, 1.2f);
        e->muzzle = 1.0f;

        // One volley, with the table's own pattern. Damage is divided between
        // the pellets so a four-round flak burst is not four times the gun.
        //
        // The gun advances here, on the shot that is actually leaving, and the
        // mounts walk with it: a three-gun capital fires its railgun from one
        // turret, its missiles from the next, and its autocannon from a third,
        // which is what makes the set visible rather than a hidden statistic.
        e->gun = (uint8_t)(e->n_guns > 0 ? (e->gun + 1) % e->n_guns : 0);
        const int pellets = w->pellets < 1 ? 1 : (w->pellets > 6 ? 6 : w->pellets);
        for (int k = 0; k < pellets; k++) {
          const float ang = to_aim + hf_rng_spread(rng, w->spread_rad > 0.0f ? w->spread_rad : 0.05f);
          hf_proj proto;
          memset(&proto, 0, sizeof proto);
          proto.x = mx;
          proto.y = my;
          proto.vx = sinf(ang) * muzzle_speed;
          proto.vy = -cosf(ang) * muzzle_speed;
          // A slow round that expires on the player's weapon's clock dies in
          // mid-air before it has crossed the gap it was fired across.
          proto.life = (w->life > 0.0f ? w->life : 2.0f) * (520.0f / (muzzle_speed > 1.0f ? muzzle_speed : 1.0f));
          proto.damage = e->shot_damage / (float)pellets;
          proto.radius = w->radius > 0.0f ? w->radius : 3.0f;
          proto.blast = w->blast;
          proto.kind = (uint8_t)w->kind;
          proto.style = w->style;
          // The same rule the player's guns obey, from the same function: an
          // enemy round stops on the hull it hit unless the weapon is one of
          // the two superweapons, and no faction carries one of those. The old
          // clamp here — "at most one hull" — was a second copy of a rule that
          // had already stopped being true.
          proto.pierce = (int8_t)hf_weapon_pierce(w);
          proto.drift = w->dispersion > 0.0f ? hf_rng_spread(rng, w->dispersion) : 0.0f;
          proto.from_player = 0;
          proto.weapon = gun_id;
          proto.target = -1;
          proto.color = hf_rgb((uint8_t)w->rgb[0], (uint8_t)w->rgb[1], (uint8_t)w->rgb[2]);
          hf_proj_spawn(shots, &proto);
        }
      }
    }
  }
}

// ── keeping hulls out of each other ──────────────────────────────────────────
//
// Every steering formula above is a function of one thing: where the player is.
// The kiter slides anticlockwise, the brawler takes a tangent, the orbiter
// circles. That makes a wing deterministic, and it also makes it a wing of
// clones — with nothing in the arithmetic that knows the others exist, they
// converge on the same curve at the same phase and finish the manoeuvre inside
// each other.
//
// This is measured rather than reasoned about. Over a hundred and eighty seconds
// of seed 7 flown by the duel bot, ten hulls sat within sixty units of a single
// point, the closest two were at 0.00 of the distance at which they would touch,
// and the pile had been there for most of the run. On screen that is not ten
// ships; it is one horizontally smeared mass of plating, which is exactly what a
// broken sprite looks like and is not one.
//
// Three terms, because no two of them are enough. The hard term moves hulls
// apart once their circles overlap, which is what stops the pile existing. The
// soft term is a shove felt well before that, which is what makes a wing arrive
// spread out instead of arriving stacked and being sorted out afterwards. The
// third takes the closing part out of their relative velocity, without which the
// first two lose to a head-on pass.
//
// Both are arithmetic on positions and indices. No RNG is involved, so the run
// stays a pure function of its seed — the property every other decision in this
// file is careful about.
void hf_enemy_separate(hf_enemy_pool *p, float dt) {
  // The live ones, in slot order. Iterating the slots directly would be the same
  // order, but it would also be a quarter of a million comparisons per tick on
  // the frames where the pool is full.
  int live[HF_ENEMY_MAX];
  int n = 0;
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &p->items[i];
    if (e->alive && e->ship.design) live[n++] = i;
  }

  // How hard the soft term pushes, in units per second at contact range, and how
  // far away it is felt as a multiple of the touching distance. A hull's own
  // half-length is the radius here: it is not the shape, but it is the distance
  // at which two hulls lying end to end or side by side are exactly touching,
  // which is the question being asked.
  const float shove_rate = 220.0f;
  const float feel = 2.8f;

  for (int a = 0; a < n; a++) {
    hf_enemy *ea = &p->items[live[a]];
    for (int b = a + 1; b < n; b++) {
      hf_enemy *eb = &p->items[live[b]];
      const float touch = (ea->ship.design->length + eb->ship.design->length) * 0.5f;
      if (touch <= 0.0f) continue;
      const float reach = touch * feel;
      float dx = eb->ship.x - ea->ship.x;
      float dy = eb->ship.y - ea->ship.y;
      float d2 = dx * dx + dy * dy;
      if (d2 >= reach * reach) continue;

      float d = sqrtf(d2);
      if (d < 1e-3f) {
        // Exactly on top of each other, which is the state this exists to end.
        // The direction comes from the two slot numbers rather than from the
        // generator: an arbitrary choice, but a reproducible one.
        const float ang = (float)((live[a] * 7 + live[b] * 13) % 360) * 0.017453292f;
        dx = cosf(ang);
        dy = sinf(ang);
        d = 1.0f;
      }
      const float nx = dx / d, ny = dy / d;

      if (d < touch) {
        // A fraction of the overlap per tick rather than all of it: resolving
        // the whole overlap at once turns a crowd into a popcorn machine.
        const float push = (touch - d) * 0.5f * 0.55f;
        ea->ship.x -= nx * push;
        ea->ship.y -= ny * push;
        eb->ship.x += nx * push;
        eb->ship.y += ny * push;

        // Separating them is not enough on its own, because they are still
        // flying at each other. Two fighters closing head-on cover six hundred
        // units a second, so they cross the whole touching distance in three
        // ticks and a positional push only gets three goes at it. Taking the
        // closing part out of their relative velocity is what actually stops a
        // pass-through, and it leaves the sideways part alone, so a glancing
        // meeting still slides instead of sticking.
        const float rvx = eb->ship.vx - ea->ship.vx;
        const float rvy = eb->ship.vy - ea->ship.vy;
        const float closing = rvx * nx + rvy * ny;
        if (closing < 0.0f) {
          const float j = closing * 0.5f;
          ea->ship.vx += nx * j;
          ea->ship.vy += ny * j;
          eb->ship.vx -= nx * j;
          eb->ship.vy -= ny * j;
        }
      }

      // Strongest at contact, falling to nothing at the edge of the feel. Added
      // to the velocity and not to the position, so a ship that is being pushed
      // still has to fly its own way out.
      float w = 1.0f - d / reach;
      w *= w;
      const float shove = w * shove_rate * dt;
      ea->ship.vx -= nx * shove;
      ea->ship.vy -= ny * shove;
      eb->ship.vx += nx * shove;
      eb->ship.vy += ny * shove;
    }
  }
}
