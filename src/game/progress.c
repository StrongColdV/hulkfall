// progress.c — see progress.h.
#include "progress.h"

#include <math.h>
#include <string.h>

// ── salvage ──────────────────────────────────────────────────────────────────

void hf_loot_pool_init(hf_loot_pool *p) { memset(p, 0, sizeof *p); }

void hf_loot_pool_clear(hf_loot_pool *p) {
  memset(p->items, 0, sizeof p->items);
  p->live = 0;
  p->cursor = 0;
}

void hf_loot_drop(hf_loot_pool *p, hf_rng *rng, float x, float y, float total_value, hf_loot_kind kind, int pieces) {
  if (pieces < 1) pieces = 1;
  if (pieces > 8) pieces = 8;
  const float each = total_value / (float)pieces;

  for (int i = 0; i < pieces; i++) {
    hf_loot *l = &p->items[p->cursor];
    // live is maintained here as well as in the tick. Leaving it to the tick
    // alone meant a pool that had just been filled still reported itself empty
    // until the next update, which is exactly the window a caller checks in.
    const bool was_alive = l->alive;
    p->cursor = (p->cursor + 1) % HF_LOOT_MAX;

    const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
    const float s = hf_rng_range(rng, 30.0f, 110.0f);
    memset(l, 0, sizeof *l);
    l->alive = true;
    l->x = x;
    l->y = y;
    l->vx = cosf(a) * s;
    l->vy = sinf(a) * s;
    l->value = each;
    // Salvage does not expire. Chasing it down is part of the loop, and a
    // timer would turn collecting it into a chore with a deadline.
    l->life = 0.0f;
    l->spin = hf_rng_range(rng, 0.0f, 6.2831853f);
    l->kind = (uint8_t)kind;
    if (!was_alive) p->live++;
    p->dropped++;
  }
}

float hf_loot_tick(hf_loot_pool *p, float dt, float px, float py, float pickup_radius, float collect_radius,
                   hf_rng *rng) {
  float gained = 0.0f;
  int live = 0;

  const float pr2 = pickup_radius * pickup_radius;
  const float cr2 = collect_radius * collect_radius;

  for (int i = 0; i < HF_LOOT_MAX; i++) {
    hf_loot *l = &p->items[i];
    if (!l->alive) continue;

    const float dx = px - l->x, dy = py - l->y;
    const float d2 = dx * dx + dy * dy;

    if (d2 < cr2) {
      gained += l->value;
      l->alive = false;
      p->collected++;
      continue;
    }

    if (d2 < pr2) {
      // Pull harder the closer it gets, so the last stretch is a snap rather
      // than a slow crawl. The constant term means nothing ever stalls just
      // outside the radius.
      const float d = sqrtf(d2) + 1e-3f;
      const float pull = 420.0f + 2600.0f * (1.0f - d / pickup_radius);
      l->vx += dx / d * pull * dt;
      l->vy += dy / d * pull * dt;
      l->spin += dt * 7.0f;
    }

    const float k = 1.0f / (1.0f + 1.6f * dt);
    l->vx *= k;
    l->vy *= k;
    l->x += l->vx * dt;
    l->y += l->vy * dt;
    l->spin += dt * 1.4f;
    live++;
  }

  p->live = live;
  return gained;
}

// ── passive modules ──────────────────────────────────────────────────────────

const hf_passive_def HF_PASSIVES[HF_PAS_COUNT] = {
    [HF_PAS_BULKHEAD] = {"REINFORCED BULKHEADS", "BULK", "every module takes more punishment", {196, 150, 96}, 5},
    [HF_PAS_THRUSTERS] = {"AUXILIARY THRUSTERS", "THR", "the hull moves faster", {150, 200, 255}, 5},
    [HF_PAS_FLUX] = {"FLUX COIL", "FLUX", "weapons cycle faster", {255, 190, 90}, 5},
    [HF_PAS_TARGETING] = {"TARGETING UPLINK", "TGT", "all weapons hit harder", {255, 130, 110}, 5},
    [HF_PAS_GANTRY] = {"SALVAGE GANTRY", "SAL", "wider pickup, more experience", {150, 235, 180}, 5},
    [HF_PAS_SHIELD] = {"SHIELD EMITTER", "SHD", "stronger shields that come back faster", {120, 220, 255}, 5},
    [HF_PAS_ARMOR] = {"ARMOUR PLATING", "ARM", "more armour between the hull and the void", {210, 180, 120}, 5},
    [HF_PAS_HARDENED] = {"HARDENED SUBSYSTEMS", "HRD", "flat reduction to every hit taken", {200, 200, 210}, 5},
    [HF_PAS_LUCK] = {"FORTUNE MODULE", "LCK", "better chests, and better rolls inside them", {235, 210, 120}, 5},
};

void hf_stats_recompute(hf_stats *st, const uint8_t *lv) {
  memset(st, 0, sizeof *st);
  st->speed_mul = 1.0f + 0.10f * (float)lv[HF_PAS_THRUSTERS];
  st->damage_mul = 1.0f + 0.15f * (float)lv[HF_PAS_TARGETING];
  // Cooldown is divided rather than multiplied so that stacking the stat has
  // diminishing returns instead of reaching zero.
  st->cooldown_mul = 1.0f / (1.0f + 0.12f * (float)lv[HF_PAS_FLUX]);
  // Generous on purpose. At 90 units a player crossing the arena at 260 units
  // a second flew past almost everything, and the measured result was a bot
  // that fought for five minutes and never reached level two.
  // A magnet that reaches about a ship's length was too short to be one: a
  // player crossing a wreck at speed collected the pieces they happened to fly
  // over and left the rest, which is most of an experience curve thrown away
  // and, from the seat, a run where levels never seem to arrive. Salvage is
  // meant to be the reason to cross the field, not a tax on aim.
  st->pickup_radius = 260.0f + 70.0f * (float)lv[HF_PAS_GANTRY];
  st->xp_mul = 1.0f + 0.12f * (float)lv[HF_PAS_GANTRY];
  st->shield_mul = 1.0f + 0.25f * (float)lv[HF_PAS_SHIELD];
  st->shield_regen_mul = 1.0f + 0.30f * (float)lv[HF_PAS_SHIELD];
  st->armor_mul = 1.0f + 0.25f * (float)lv[HF_PAS_ARMOR];
  st->module_mul = 1.0f + 0.18f * (float)lv[HF_PAS_BULKHEAD];
  // Capped well below immunity: a passive that makes the player untouchable
  // ends the run as surely as one that does nothing.
  st->damage_resist = 0.06f * (float)lv[HF_PAS_HARDENED];
  // Luck is the one stat with no direct combat effect, so it has to be worth a
  // slot on its own merits: five ranks nearly double the odds of the top tier.
  st->luck = 0.085f * (float)lv[HF_PAS_LUCK];
}
