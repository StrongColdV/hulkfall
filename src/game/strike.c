// strike.c — see strike.h for why this is not the drone bay.
#include "strike.h"

#include "engine/snd.h"

#include <math.h>
#include <string.h>

// ── small geometry ───────────────────────────────────────────────────────────

// Shortest signed angle from a to b, in [-pi, pi].
static float angle_delta(float a, float b) {
  float d = b - a;
  while (d > 3.14159265f) d -= 6.28318531f;
  while (d < -3.14159265f) d += 6.28318531f;
  return d;
}

// The rotation that points a nose along (dx, dy). The hulls' convention, and the
// craft keep it: nose towards -Y at rot 0, so forward is (sin rot, -cos rot).
static float heading_towards(float dx, float dy) { return atan2f(dx, -dy); }

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Squared distance from a point to a segment. A craft is nine units across and a
// point-defence round covers twenty a tick, so testing the point a round ended
// on would miss more often than it hit.
static float seg_point_d2(float x0, float y0, float x1, float y1, float px, float py) {
  const float dx = x1 - x0, dy = y1 - y0;
  const float len2 = dx * dx + dy * dy;
  float t = 0.0f;
  if (len2 > 1e-6f) t = clampf(((px - x0) * dx + (py - y0) * dy) / len2, 0.0f, 1.0f);
  const float cx = x0 + dx * t, cy = y0 + dy * t;
  const float ex = px - cx, ey = py - cy;
  return ex * ex + ey * ey;
}

// ── the hull side: decks and point defence ───────────────────────────────────

static bool module_is_deck(const hf_ship *s, int idx) {
  return idx >= 0 && idx < s->design->n_mods && s->alive[idx] && s->design->mods[idx].kind == HF_CELL_HANGAR;
}

// Is there a living hangar cell at this grid square? The grid is what makes a
// deck readable as a run rather than as a bag of cells.
static bool deck_at(const hf_ship *s, int i, int j) {
  const hf_ship_design *d = s->design;
  if (i < 0 || i >= d->gw || j < 0 || j >= d->gh) return false;
  return module_is_deck(s, d->grid[j * d->gw + i]);
}

int hf_strike_decks(const hf_ship *s) {
  if (!s || !s->design || s->destroyed) return 0;
  const hf_ship_design *d = s->design;
  int decks = 0;
  for (int n = 0; n < d->n_mods; n++) {
    if (!module_is_deck(s, n)) continue;
    const hf_module *m = &d->mods[n];
    // Counted at the cell that *begins* a run, which is the one with nothing
    // ahead of it. `deck_doors` picks the door the same way, so the number of
    // wings and the number of places they leave from can never disagree.
    if (!deck_at(s, m->gx, m->gy - 1)) decks++;
  }
  return decks;
}

bool hf_strike_hull_has_pd(const hf_ship_design *d) {
  // A cruiser and up: the hulls the game calls capitals. The class is the whole
  // test, and deriving it from the hull rather than from a flag means no capital
  // can be generated without an answer to aircraft — a battleship that quietly
  // ignored a wing of bombers is a bug the player would read as the game being
  // unfair, and it is exactly the mistake the hull generator is supposed to make
  // impossible rather than leave for the player to fix.
  //
  // A destroyer is deliberately *not* on this list. Destroyers are the most
  // common large hull in the late waves, and fitting every one of them with
  // point defence would make a wing of aircraft worthless against the whole
  // second half of a run: the counterplay has to be a decision about which
  // ships to bring aircraft against, not a blanket answer.
  return d && d->size >= HF_SIZE_CRUISER;
}

// The envelope a hull's own point defence covers, in world units. Short, and
// deliberately scaled with the hull: this is the last line, not a shield.
static float hull_pd_range(const hf_ship_design *d) {
  switch (d->size) {
    case HF_SIZE_CAPITAL: return 380.0f;
    case HF_SIZE_CRUISER: return 300.0f;
    default: return 210.0f;
  }
}

// ── pool ─────────────────────────────────────────────────────────────────────

void hf_strike_pool_init(hf_strike_pool *p) { memset(p, 0, sizeof *p); }

static hf_strike *craft_claim(hf_strike_pool *p, bool from_player) {
  if (p->live >= HF_STRIKE_MAX) return NULL;
  for (int i = 0; i < HF_STRIKE_MAX; i++) {
    if (p->items[i].alive) continue;
    hf_strike *c = &p->items[i];
    memset(c, 0, sizeof *c);
    c->alive = true;
    c->from_player = from_player;
    c->target = -1;
    p->live++;
    if (from_player) p->live_player++;
    else p->live_enemy++;
    return c;
  }
  return NULL;
}

static void craft_release(hf_strike_pool *p, hf_strike *c) {
  if (!c->alive) return;
  if (c->from_player) p->live_player--;
  else p->live_enemy--;
  p->live--;
  c->alive = false;
}

// Which craft the other side can shoot at, nearest first.
static int nearest_hostile_craft(const hf_strike_pool *p, bool from_player, float x, float y, float range) {
  int best = -1;
  float best_d2 = range * range;
  for (int i = 0; i < HF_STRIKE_MAX; i++) {
    const hf_strike *c = &p->items[i];
    if (!c->alive || c->from_player == from_player) continue;
    const float dx = c->x - x, dy = c->y - y;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = i;
    }
  }
  return best;
}

// Shoots a craft down. Debris would be the honest thing to leave and is not
// worth a texture: what a player needs from a kill is that the thing stopped
// being a threat, and a puff plus a flash says that in one frame.
static void craft_kill(hf_strike_pool *p, const hf_strike_ctx *ctx, hf_strike *c) {
  const float x = c->x, y = c->y;
  const bool mine = c->from_player;
  hf_fx_mini_blast(ctx->fx, ctx->rng, x, y, 12.0f, false);
  hf_fx_sparks(ctx->fx, ctx->rng, x, y, -c->vx, -c->vy, 10, 190.0f,
               mine ? hf_rgba(255, 214, 150, 240) : hf_rgba(255, 140, 110, 240));
  hf_fx_smoke(ctx->fx, ctx->rng, x, y, 2, 14.0f, 5.0f);
  // Rate limited by a draw from the run's own stream, not by a clock: a wing
  // being cut down together should sound like a burst rather than like twelve
  // detonations on one tick, and every sound here still has to be reproducible.
  if (hf_rng_chance(ctx->rng, 0.5f)) {
    hf_snd_play_at(HF_SND_EXPLOSION_SMALL, x, y, ctx->listener_x, ctx->listener_y);
  }
  craft_release(p, c);
  p->lost++;
}

// Damages a craft, and kills it if that was enough. Craft are not mini-tanks:
// seven points is one autocannon round, two point-defence hits, or one flak
// pellet that happens to land.
static void craft_damage(hf_strike_pool *p, const hf_strike_ctx *ctx, hf_strike *c, float amount) {
  c->hp -= amount;
  if (c->hp > 0.0f) {
    hf_fx_sparks(ctx->fx, ctx->rng, c->x, c->y, -c->vx, -c->vy, 4, 120.0f, hf_rgba(255, 200, 160, 220));
    return;
  }
  craft_kill(p, ctx, c);
}

// ── launching ────────────────────────────────────────────────────────────────

// Flies one craft off one deck. `door` is the module index of the forward-most
// cell of a living deck, so the aircraft comes out of the door the artwork draws
// rather than out of the middle of the ship.
static void launch_from_deck(hf_strike_pool *p, const hf_strike_ctx *ctx, const hf_ship *carrier, bool from_player,
                             int door, float speed) {
  hf_strike *c = craft_claim(p, from_player);
  if (!c) return;

  const hf_ship_design *d = carrier->design;
  const hf_module *m = &d->mods[door];
  const float cr = cosf(carrier->rot), sr = sinf(carrier->rot);
  c->x = carrier->x + m->wx * cr - m->wy * sr;
  c->y = carrier->y + m->wx * sr + m->wy * cr;

  // A deck is on one flank, so the local sign of the cell's x says which way the
  // aircraft points when it leaves — sideways out of the hull, which is what a
  // carrier looks like from above.
  const float side = (m->wx < 0.0f) ? -1.0f : 1.0f;
  const float ux = cosf(carrier->rot) * side;
  const float uy = sinf(carrier->rot) * side;
  const float ang = atan2f(uy, ux) + hf_rng_spread(ctx->rng, 0.12f);

  c->rot = heading_towards(cosf(ang), sinf(ang));
  c->vx = cosf(ang) * speed + carrier->vx;
  c->vy = sinf(ang) * speed + carrier->vy;
  c->hp = HF_STRIKE_HP;
  c->life = HF_STRIKE_LIFE * hf_rng_range(ctx->rng, 0.85f, 1.15f);
  c->clear = HF_STRIKE_CLEAR;
  c->wobble = hf_rng_range(ctx->rng, 0.0f, 6.2831853f);
  c->cd = hf_rng_range(ctx->rng, 0.25f, 0.7f);
  c->retarget = 0.0f;

  hf_fx_impact(ctx->fx, ctx->rng, c->x, c->y, from_player ? hf_rgb(255, 226, 170) : hf_rgb(255, 150, 120), 7.0f);
  hf_fx_sparks(ctx->fx, ctx->rng, c->x, c->y, ux, uy, 5, 90.0f,
               from_player ? hf_rgba(255, 220, 170, 220) : hf_rgba(255, 150, 120, 220));
  p->launched++;
  if (from_player) p->launched_player++;
  else p->launched_enemy++;
}

// The forward-most living cell of each deck — the door. Returns how many.
static int deck_doors(const hf_ship *s, int *out, int cap) {
  const hf_ship_design *d = s->design;
  int n = 0;
  for (int i = 0; i < d->n_mods && n < cap; i++) {
    if (!module_is_deck(s, i)) continue;
    const hf_module *m = &d->mods[i];
    // Forward is -Y, and the door is the forward end of the run, so a deck is
    // launched from where its aircraft would come out.
    if (deck_at(s, m->gx, m->gy - 1)) continue;
    out[n++] = i;
  }
  return n;
}

// Finds the enemy hull that should fly off the next wing: the carrier nearest
// the player, so that launches happen where the player can see them. A carrier
// launching off-camera is a mechanic nobody learns.
//
// It has to be a hull that still has decks, not merely the nearest hull. The
// first version of this returned the nearest enemy of any kind, and since the
// nearest enemy in any real wave is a fighter with no deck at all, an enemy
// carrier only ever launched when it happened to be the closest thing on the
// field: a carrier sitting behind its own screen was silent for the whole run.
// The deck count is taken here rather than cached, so shooting a deck off
// removes the hull from this list on the same tick.
static const hf_ship *nearest_carrier(const hf_enemy_pool *enemies, float px, float py) {
  const hf_ship *best = NULL;
  float best_d2 = 1e18f;
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &enemies->items[i];
    if (!e->alive || e->ship.destroyed || !e->ship.design) continue;
    if (hf_strike_decks(&e->ship) <= 0) continue;
    const float dx = e->ship.x - px, dy = e->ship.y - py;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = &e->ship;
    }
  }
  return best;
}

int hf_strike_nearest_hostile(const hf_strike_pool *p, bool from_player, float x, float y, float range, float *ox,
                              float *oy, float *ovx, float *ovy) {
  const int i = nearest_hostile_craft(p, from_player, x, y, range);
  if (i < 0) return -1;
  const hf_strike *c = &p->items[i];
  *ox = c->x;
  *oy = c->y;
  *ovx = c->vx;
  *ovy = c->vy;
  return i;
}

int hf_strike_spawn(hf_strike_pool *p, bool from_player, float x, float y, float rot) {
  hf_strike *c = craft_claim(p, from_player);
  if (!c) return -1;
  c->x = x;
  c->y = y;
  c->rot = rot;
  c->hp = HF_STRIKE_HP;
  c->life = HF_STRIKE_LIFE;
  c->cd = HF_STRIKE_ROUND_CD;
  return (int)(c - p->items);
}

int hf_strike_launch_wing(hf_strike_pool *p, const hf_strike_ctx *ctx, const hf_ship *carrier, bool from_player) {
  // The count is taken *now*, off the live hull. This is the counterplay: a
  // carrier whose deck has been shot off has no decks, so nothing launches, and
  // there is no cached number anywhere that could disagree with the wreck.
  const int decks = carrier ? hf_strike_decks(carrier) : 0;
  if (decks <= 0) return 0;

  const int room = HF_STRIKE_SIDE_MAX - (from_player ? p->live_player : p->live_enemy);
  int wing = decks > HF_STRIKE_WING_MAX ? HF_STRIKE_WING_MAX : decks;
  if (wing > room) wing = room;
  if (wing <= 0) return 0;

  int doors[HF_STRIKE_WING_MAX + 4];
  const int n_doors = deck_doors(carrier, doors, HF_STRIKE_WING_MAX + 4);
  int flown = 0;
  for (int k = 0; k < wing && k < n_doors; k++) {
    launch_from_deck(p, ctx, carrier, from_player, doors[k], 170.0f + 14.0f * (float)k);
    flown++;
  }
  if (flown > 0) {
    hf_snd_play_at(HF_SND_SHOT_DRONE, carrier->x, carrier->y, ctx->listener_x, ctx->listener_y);
  }
  return flown;
}

void hf_strike_launch_tick(hf_strike_pool *p, const hf_strike_ctx *ctx, float dt) {
  for (int side = 0; side < 2; side++) {
    const bool from_player = (side == 0);
    p->due[side] -= dt;
    if (p->due[side] > 0.0f) continue;

    const hf_ship *carrier = NULL;
    if (from_player) {
      if (ctx->player && !ctx->player->destroyed) carrier = ctx->player;
    } else {
      carrier = nearest_carrier(ctx->enemies, ctx->player ? ctx->player->x : 0.0f,
                                ctx->player ? ctx->player->y : 0.0f);
    }

    const int flown = hf_strike_launch_wing(p, ctx, carrier, from_player);
    if (flown <= 0) {
      // Nothing to fly, or no room for it. Look again shortly rather than every
      // tick: finding a carrier scans the whole enemy pool, and this is not a
      // per-frame question.
      p->due[side] = carrier ? 0.8f : 0.4f;
      continue;
    }
    p->due[side] = HF_STRIKE_LAUNCH_INTERVAL;
  }
}

// ── flying ───────────────────────────────────────────────────────────────────

static int pick_enemy_target(const hf_enemy_pool *enemies, float x, float y, float range) {
  int best = -1;
  float best_d2 = range * range;
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &enemies->items[i];
    if (!e->alive || e->ship.destroyed) continue;
    const float dx = e->ship.x - x, dy = e->ship.y - y;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = i;
    }
  }
  return best;
}

// Turns the craft towards a heading and thrusts. Same shape as the enemy
// steering, an order of magnitude more agile: a strike craft that flew like a
// frigate would be a frigate.
static void craft_fly(hf_strike *c, float want_x, float want_y, float dt) {
  const float want_rot = heading_towards(want_x, want_y);
  const float d = angle_delta(c->rot, want_rot);
  const float max_turn = HF_STRIKE_TURN * dt;
  c->rot += clampf(d, -max_turn, max_turn);

  const float align = cosf(d);
  const float thrust = align > 0.25f ? (align - 0.25f) / 0.75f : 0.0f;
  const float ax = sinf(c->rot) * HF_STRIKE_SPEED * 1.4f * thrust;
  const float ay = -cosf(c->rot) * HF_STRIKE_SPEED * 1.4f * thrust;

  const float k = 1.0f / (1.0f + 1.4f * dt);
  c->vx = (c->vx + ax * dt) * k;
  c->vy = (c->vy + ay * dt) * k;
  const float sp2 = c->vx * c->vx + c->vy * c->vy;
  if (sp2 > HF_STRIKE_SPEED * HF_STRIKE_SPEED) {
    const float s = HF_STRIKE_SPEED / sqrtf(sp2);
    c->vx *= s;
    c->vy *= s;
  }
  c->x += c->vx * dt;
  c->y += c->vy * dt;
}

// One round from one craft, led by the same fixed-point trick the guns use: a
// craft is a small platform, and a frigate crossing at speed is a long way from
// where it was when the trigger was pulled.
static void craft_fire(hf_strike *c, float tx, float ty, float tvx, float tvy, hf_proj_pool *shots, hf_rng *rng) {
  float ax = tx, ay = ty;
  for (int i = 0; i < 2; i++) {
    const float dx = ax - c->x, dy = ay - c->y;
    const float t = sqrtf(dx * dx + dy * dy) / HF_STRIKE_ROUND_SPEED;
    ax = tx + tvx * t;
    ay = ty + tvy * t;
  }
  const float ang = atan2f(ay - c->y, ax - c->x) + hf_rng_spread(rng, HF_STRIKE_SPREAD);

  hf_proj proto;
  memset(&proto, 0, sizeof proto);
  proto.x = c->x + cosf(ang) * 7.0f;
  proto.y = c->y + sinf(ang) * 7.0f;
  proto.vx = cosf(ang) * HF_STRIKE_ROUND_SPEED + c->vx * 0.35f;
  proto.vy = sinf(ang) * HF_STRIKE_ROUND_SPEED + c->vy * 0.35f;
  proto.life = 1.1f;
  proto.damage = HF_STRIKE_ROUND_DAMAGE;
  proto.radius = 2.4f;
  proto.kind = HF_PROJ_BULLET;
  proto.from_player = c->from_player ? 1 : 0;
  proto.target = -1;
  proto.color = c->from_player ? hf_rgb(255, 216, 150) : hf_rgb(255, 128, 96);
  hf_proj_spawn(shots, &proto);
}

void hf_strike_tick(hf_strike_pool *p, const hf_strike_ctx *ctx, float dt) {
  for (int i = 0; i < HF_STRIKE_MAX; i++) {
    hf_strike *c = &p->items[i];
    if (!c->alive) continue;

    c->life -= dt;
    if (c->life <= 0.0f) {
      // Out of fuel. It leaves rather than vanishing: a wing that breaks off and
      // runs for home is a thing the player can watch, and it also stops a craft
      // from being a permanent free gun.
      craft_release(p, c);
      continue;
    }

    // The catapult stroke: straight out of the deck, no turning, for long enough
    // that the launch reads as a launch.
    if (c->clear > 0.0f) {
      c->clear -= dt;
      c->x += c->vx * dt;
      c->y += c->vy * dt;
      const float k = 1.0f / (1.0f + 1.1f * dt);
      c->vx *= k;
      c->vy *= k;
      continue;
    }

    const bool leaving = c->life < HF_STRIKE_DEPART;
    float tx = 0.0f, ty = 0.0f, tvx = 0.0f, tvy = 0.0f;
    float standoff = HF_STRIKE_STANDOFF;
    bool have = false;

    if (c->from_player) {
      // Hunt the nearest hull. A wing is not a sniper: it goes for whatever is
      // closest, which is also what makes it useful against a swarm.
      if (ctx->enemies) {
        c->retarget -= dt;
        const hf_enemy *t = (c->target >= 0 && c->target < HF_ENEMY_MAX) ? &ctx->enemies->items[c->target] : NULL;
        if (!t || !t->alive || t->ship.destroyed || c->retarget <= 0.0f) {
          c->target = (int16_t)pick_enemy_target(ctx->enemies, c->x, c->y, 1100.0f);
          c->retarget = 0.6f;
          t = (c->target >= 0) ? &ctx->enemies->items[c->target] : NULL;
        }
        if (t) {
          tx = t->ship.x;
          ty = t->ship.y;
          tvx = t->ship.vx;
          tvy = t->ship.vy;
          standoff = t->ship.design->length * 0.45f + 105.0f;
          have = true;
        }
      }
    } else if (ctx->player && !ctx->player->destroyed) {
      // Enemy craft go for the player and hold a standoff: they are aircraft, not
      // kamikazes, and a craft that rams is a craft the player kills by standing
      // still.
      c->target = -1;
      tx = ctx->player->x;
      ty = ctx->player->y;
      tvx = ctx->player->vx;
      tvy = ctx->player->vy;
      standoff = HF_STRIKE_STANDOFF;
      have = true;
    }

    if (have) {
      float dx = tx - c->x, dy = ty - c->y;
      const float dist = sqrtf(dx * dx + dy * dy) + 1e-3f;
      dx /= dist;
      dy /= dist;

      if (leaving) {
        // Running for home: away from the fight, and nothing gets shot at on the
        // way out.
        craft_fly(c, -dx, -dy, dt);
        continue;
      }

      // A wobble on the standoff keeps a wing from stacking up on one point and
      // reading as a single blob.
      const float ring = standoff + sinf(c->wobble + c->life * 1.7f) * 26.0f;
      const float spin = (c->wobble > 3.14159265f) ? 1.0f : -1.0f;
      float want_x, want_y;
      if (dist > ring * 1.25f) {
        want_x = dx;
        want_y = dy;
      } else if (dist < ring * 0.75f) {
        want_x = -dx * 0.8f - dy * spin;
        want_y = -dy * 0.8f + dx * spin;
      } else {
        want_x = -dy * spin;
        want_y = dx * spin;
      }
      craft_fly(c, want_x, want_y, dt);

      c->cd -= dt;
      if (c->cd <= 0.0f && dist < HF_STRIKE_RANGE) {
        const float off = fabsf(angle_delta(c->rot, heading_towards(tx - c->x, ty - c->y)));
        if (off < 0.5f) {
          c->cd = HF_STRIKE_ROUND_CD * hf_rng_range(ctx->rng, 0.85f, 1.15f);
          craft_fire(c, tx, ty, tvx, tvy, ctx->shots, ctx->rng);
        }
      }
    } else {
      // Nothing to fight: fly out and wait, which is what a picket does.
      craft_fly(c, sinf(c->rot), -cosf(c->rot), dt);
    }
  }
}

// ── being shot at ────────────────────────────────────────────────────────────

bool hf_strike_hit_by_round(hf_strike_pool *p, const hf_strike_ctx *ctx, bool from_player, float x0, float y0, float x1,
                            float y1, float radius, float damage, float fuse) {
  if (p->live <= 0) return false;
  bool hit = false;
  // The fuse is the flak's whole advantage: a shell that passes within it bursts
  // and counts, so the gun does not have to put a round through a five-unit
  // aircraft that is weaving. Everything else fires with fuse 0 and still has to
  // touch it.
  const float reach = HF_STRIKE_RADIUS + radius + fuse;
  for (int i = 0; i < HF_STRIKE_MAX; i++) {
    hf_strike *c = &p->items[i];
    // Friendlies are not in the way. A round passing a friendly aircraft is the
    // ordinary case in a fight, and drawing it as a hit would make every wing
    // look like it was shooting itself.
    if (!c->alive || c->from_player == from_player) continue;
    if (seg_point_d2(x0, y0, x1, y1, c->x, c->y) > reach * reach) continue;
    craft_damage(p, ctx, c, damage);
    hit = true;
  }
  return hit;
}

void hf_strike_blast(hf_strike_pool *p, const hf_strike_ctx *ctx, bool from_player, float x, float y, float radius,
                     float damage) {
  if (p->live <= 0) return;
  for (int i = 0; i < HF_STRIKE_MAX; i++) {
    hf_strike *c = &p->items[i];
    if (!c->alive || c->from_player == from_player) continue;
    const float dx = c->x - x, dy = c->y - y;
    const float d2 = dx * dx + dy * dy;
    if (d2 > radius * radius) continue;
    // Falls off with distance, like every other blast in the game.
    const float d = sqrtf(d2) + 1e-3f;
    craft_damage(p, ctx, c, damage * (1.0f - 0.5f * d / radius));
  }
}

// ── point defence ────────────────────────────────────────────────────────────

// The rounds a turret can actually engage.
//
// A bullet crosses the envelope in a third of a second, which is faster than a
// mount can traverse onto it; a missile or a mortar shell takes a second or more
// and is the thing point defence was invented for. The player's ordinary gunfire
// therefore stays effective against a point-defence hull and its missiles stop
// being a free answer to one — which is the trade that makes fitting PD a
// decision rather than a formality.
static bool trackable_round(const hf_proj *r) {
  return r->kind == HF_PROJ_MISSILE || r->kind == HF_PROJ_SHELL;
}

int hf_strike_pd_pick(const hf_strike_pool *p, const hf_proj_pool *shots, bool from_player, float x, float y,
                      float range, float *ox, float *oy, float *ovx, float *ovy) {
  const int craft = nearest_hostile_craft(p, from_player, x, y, range);
  if (craft >= 0) {
    const hf_strike *c = &p->items[craft];
    *ox = c->x;
    *oy = c->y;
    *ovx = c->vx;
    *ovy = c->vy;
    return HF_PD_CRAFT;
  }

  if (shots) {
    int best = -1;
    float best_d2 = range * range;
    for (int i = 0; i < HF_PROJ_MAX; i++) {
      const hf_proj *r = &shots->items[i];
      if (!r->alive || (bool)r->from_player == from_player || !trackable_round(r)) continue;
      const float dx = r->x - x, dy = r->y - y;
      const float d2 = dx * dx + dy * dy;
      if (d2 < best_d2) {
        best_d2 = d2;
        best = i;
      }
    }
    if (best >= 0) {
      const hf_proj *r = &shots->items[best];
      *ox = r->x;
      *oy = r->y;
      *ovx = r->vx;
      *ovy = r->vy;
      return HF_PD_ROUND;
    }
  }
  return HF_PD_NOTHING;
}

int hf_strike_pd_intercept(hf_strike_pool *p, const hf_strike_ctx *ctx, bool from_player, float x, float y,
                           float range, float *ix, float *iy) {
  if (!ctx->shots) return 0;
  int best = -1;
  float best_d2 = range * range;
  for (int i = 0; i < HF_PROJ_MAX; i++) {
    const hf_proj *r = &ctx->shots->items[i];
    if (!r->alive || (bool)r->from_player == from_player || !trackable_round(r)) continue;
    const float dx = r->x - x, dy = r->y - y;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = i;
    }
  }
  if (best < 0) return 0;

  hf_proj *r = &ctx->shots->items[best];
  *ix = r->x;
  *iy = r->y;
  // The round comes apart where it was, so what the player sees is a burst
  // landing on the missile rather than the missile quietly disappearing.
  hf_fx_impact(ctx->fx, ctx->rng, r->x, r->y, hf_rgb(226, 244, 255), 8.0f);
  hf_fx_sparks(ctx->fx, ctx->rng, r->x, r->y, -r->vx, -r->vy, 9, 160.0f, hf_rgba(200, 240, 255, 245));
  r->alive = false;
  p->intercepted++;
  hf_snd_play_at(HF_SND_SHOT_PD, r->x, r->y, ctx->listener_x, ctx->listener_y);
  return 1;
}

// A burst from a hull that has no weapon slots for its turrets to live in. Fires
// a real round at whatever craft is in the envelope — the round is what kills,
// here as everywhere else — and separately takes down an incoming missile or
// shell that a turret could track.
void hf_strike_pd_tick(hf_strike_pool *p, const hf_strike_ctx *ctx, float dt) {
  for (int i = 0; i < HF_ENEMY_MAX; i++) {
    const hf_enemy *e = &ctx->enemies->items[i];
    if (!e->alive || e->ship.destroyed || !hf_strike_hull_has_pd(e->ship.design)) continue;

    p->pd_cd[i] -= dt;
    if (p->pd_cd[i] > 0.0f) continue;

    const float range = hull_pd_range(e->ship.design);

    const int craft = nearest_hostile_craft(p, false, e->ship.x, e->ship.y, range);
    if (craft >= 0) {
      const hf_strike *c = &p->items[craft];
      // From the hull's own gun mount when it has one, so the tracer comes out of
      // the turret the artwork drew.
      float mx = e->ship.x, my = e->ship.y;
      const float cr = cosf(e->ship.rot), sr = sinf(e->ship.rot);
      for (int k = 0; k < e->ship.design->n_mods; k++) {
        if (e->ship.design->mods[k].kind != HF_CELL_WEAPON || !e->ship.alive[k]) continue;
        const float wx = e->ship.design->mods[k].wx, wy = e->ship.design->mods[k].wy;
        mx = e->ship.x + wx * cr - wy * sr;
        my = e->ship.y + wx * sr + wy * cr;
        break;
      }
      float tx = c->x, ty = c->y;
      for (int k = 0; k < 2; k++) {
        const float dx = tx - mx, dy = ty - my;
        const float t = sqrtf(dx * dx + dy * dy) / 900.0f;
        tx = c->x + c->vx * t;
        ty = c->y + c->vy * t;
      }
      // One round per burst, and a burst every half second. A capital's own
      // turrets are a deterrent rather than a wall: the first version fired two
      // rounds every quarter second, which measured at a whole wing of three
      // aircraft destroyed inside two seconds by a single cruiser — numbers
      // could not beat it, and a weapon that numbers cannot beat is a weapon
      // that makes the aircraft pointless rather than making them a decision.
      for (int k = 0; k < 1; k++) {
        const float ang = atan2f(ty - my, tx - mx) + hf_rng_spread(ctx->rng, 0.03f);
        hf_proj proto;
        memset(&proto, 0, sizeof proto);
        proto.x = mx;
        proto.y = my;
        proto.vx = cosf(ang) * 900.0f;
        proto.vy = sinf(ang) * 900.0f;
        proto.life = range / 900.0f;
        proto.damage = 4.2f;
        proto.radius = 2.0f;
        proto.kind = HF_PROJ_BULLET;
        proto.from_player = 0;
        proto.target = -1;
        proto.color = hf_rgb(150, 240, 255);
        hf_proj_spawn(ctx->shots, &proto);
      }
    }

    // And the round it can track — but only one burst in five is a shot at a
    // round rather than at an aircraft, which works out at about one missile
    // every two and a half seconds.
    //
    // That number is the whole balance of the mechanic and it was measured the
    // hard way. At one interception per burst a single line cruiser took 128
    // missiles and shells out of the air in a hundred seconds — the player's
    // entire damage output for the phase — and a run that reached the end of
    // level three in the unmodified game ended at eleven minutes with the boss
    // still alive. Point defence has to make missiles *worse* against a capital,
    // not impossible: a salvo that loses half its rounds to the last three
    // hundred metres is the tension, and a salvo that loses all of them is a
    // weapon the player has been tricked into carrying.
    if (hf_rng_chance(ctx->rng, 0.22f)) {
      float ix = 0.0f, iy = 0.0f;
      hf_strike_pd_intercept(p, ctx, false, e->ship.x, e->ship.y, range, &ix, &iy);
    }

    // The turrets cycle whether or not they found anything: re-arming only on a
    // shot meant a mount with nothing to shoot at retried on every tick, and the
    // 22% chance above then came round sixty times a second. Measured at 128
    // rounds brought down in a hundred seconds — the cooldown has to be a rate,
    // not a retry delay.
    p->pd_cd[i] = 0.55f;
  }
}
