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

// ── upgrade cards ────────────────────────────────────────────────────────────

static bool has_weapon(const hf_weapon *weapons, int n, uint8_t id) {
  for (int i = 0; i < n; i++) {
    if (weapons[i].id == id) return true;
  }
  return false;
}

// A weapon's ceiling, a passive's own maximum, and three for a mod. The card
// screen draws its row of pips from this, and the three screens that show a card
// each used to assume a weapon.
uint8_t hf_card_max_level(const hf_card *c) {
  if (!c) return 1;
  switch (c->kind) {
    case HF_CARD_PASSIVE:
      return c->id < HF_PAS_COUNT ? HF_PASSIVES[c->id].max_level : 1;
    case HF_CARD_WEAPON_MOD:
      return HF_WMOD_MAX_LEVEL;
    default:
      return HF_WEAPON_MAX_LEVEL;
  }
}

// The lowest level of `mod` across the fit, or HF_WMOD_MAX_LEVEL when every gun
// already carries it at the top. This is what a mod card's pip row shows: the
// level the *chosen* gun will reach is a question the player answers on the next
// screen, so the card promises the one that is true whichever gun they pick —
// the level the least-fitted gun would come up to.
static uint8_t lowest_mod_level(const hf_weapon *weapons, int n, uint8_t mod) {
  uint8_t lowest = HF_WMOD_MAX_LEVEL;
  for (int i = 0; i < n; i++) {
    if (weapons[i].id >= HF_WPN_COUNT) continue;
    if (weapons[i].mods[mod] < lowest) lowest = weapons[i].mods[mod];
  }
  return lowest;
}

void hf_cards_build(hf_card out[HF_CARD_CHOICES], hf_rng *rng, const hf_weapon *weapons, int n_weapons,
                    const uint8_t *passive_levels) {
  hf_card pool[HF_WPN_COUNT + HF_WPN_COUNT + HF_PAS_COUNT + HF_WMOD_COUNT];
  int n = 0;

  const bool has_free_slot = n_weapons < HF_WEAPON_SLOTS;

  // A weapon the player does not own yet: the most exciting card, so it is
  // offered whenever there is room for it.
  if (has_free_slot) {
    for (int w = 0; w < HF_WPN_COUNT; w++) {
      if (has_weapon(weapons, n_weapons, (uint8_t)w)) continue;
      pool[n++] = (hf_card){HF_CARD_WEAPON_NEW, (uint8_t)w, 1, (uint8_t)n_weapons};
    }
  }

  // Another level in something already owned.
  for (int i = 0; i < n_weapons; i++) {
    if (weapons[i].level >= HF_WEAPON_MAX_LEVEL) continue;
    pool[n++] = (hf_card){HF_CARD_WEAPON_UP, weapons[i].id, (uint8_t)(weapons[i].level + 1), (uint8_t)i};
  }

  // And a passive, which is what makes a build feel like a build rather than a
  // longer list of guns.
  for (int pd = 0; pd < HF_PAS_COUNT; pd++) {
    if (passive_levels[pd] >= HF_PASSIVES[pd].max_level) continue;
    pool[n++] = (hf_card){HF_CARD_PASSIVE, (uint8_t)pd, (uint8_t)(passive_levels[pd] + 1), 0};
  }

  // Elemental mods: offered only while some gun can still take one, so a fit
  // that has saturated a mod stops being asked about it — and offered about half
  // the time even then, because a mod is an *axis* of a build rather than a level
  // of it. The pool is forty-odd cards deep once the guns are levelled, and five
  // permanent entries crowd out the weapon and module offers a run is actually
  // made of; measured on the bots, all five always in the pool was enough to
  // change what their builds could reach.
  for (int md = 0; md < HF_WMOD_COUNT && n_weapons > 0; md++) {
    const uint8_t lowest = lowest_mod_level(weapons, n_weapons, (uint8_t)md);
    if (lowest >= HF_WMOD_MAX_LEVEL) continue;
    if (hf_rng_f(rng) >= 0.5f) continue;
    pool[n++] = (hf_card){HF_CARD_WEAPON_MOD, (uint8_t)md, (uint8_t)(lowest + 1), 0};
  }

  for (int i = 0; i < HF_CARD_CHOICES; i++) {
    if (n == 0) {
      // Everything is maxed. Offer a passive at its cap rather than nothing,
      // so the card screen never appears empty.
      out[i] = (hf_card){HF_CARD_PASSIVE, 0, 1, 0};
      continue;
    }
    const int pick = hf_rng_int(rng, 0, n - 1);
    out[i] = pool[pick];
    // Remove the pick so the three cards are always distinct offers.
    pool[pick] = pool[n - 1];
    n--;
  }
}

// ── chests ───────────────────────────────────────────────────────────────────

void hf_chest_pool_init(hf_chest_pool *p) { memset(p, 0, sizeof *p); }

void hf_chest_pool_clear(hf_chest_pool *p) {
  memset(p->items, 0, sizeof p->items);
  p->live = 0;
  p->cursor = 0;
}

void hf_chest_drop(hf_chest_pool *p, hf_rng *rng, float x, float y, int rolls) {
  hf_chest *c = &p->items[p->cursor];
  const bool was = c->alive;
  p->cursor = (p->cursor + 1) % HF_CHEST_MAX;

  memset(c, 0, sizeof *c);
  c->alive = true;
  c->x = x;
  c->y = y;
  // Chests drift a little so they do not sit under the wreck that produced
  // them, then stop.
  const float a = hf_rng_range(rng, 0.0f, 6.2831853f);
  c->vx = cosf(a) * 40.0f;
  c->vy = sinf(a) * 40.0f;
  c->life = 0.0f; // chests do not expire: leaving one behind is the player's choice
  c->rolls = (uint8_t)(rolls < 1 ? 1 : (rolls > HF_CHEST_MAX_ITEMS ? HF_CHEST_MAX_ITEMS : rolls));
  c->spin = hf_rng_range(rng, 0.0f, 6.2831853f);
  if (!was) p->live++;
  p->dropped++;
}

int hf_chest_tick(hf_chest_pool *p, float dt, float px, float py, float collect_radius) {
  int touched = -1;
  int live = 0;
  const float cr2 = collect_radius * collect_radius;

  for (int i = 0; i < HF_CHEST_MAX; i++) {
    hf_chest *c = &p->items[i];
    if (!c->alive) continue;

    const float dx = px - c->x, dy = py - c->y;
    if (dx * dx + dy * dy < cr2) {
      touched = i;
      continue; // not yet consumed: the caller decides what happens next
    }

    const float k = 1.0f / (1.0f + 3.0f * dt);
    c->vx *= k;
    c->vy *= k;
    c->x += c->vx * dt;
    c->y += c->vy * dt;
    c->spin += dt * 1.1f;
    live++;
  }
  p->live = live;
  return touched;
}

// ── what a chest contains ────────────────────────────────────────────────────

// Rolls a rarity, bent upward by luck.
//
// The bend is on the weights rather than on a flat bonus to the result: luck
// should make the good rolls likelier, not hand them out. At full luck the top
// tier is roughly two and a half times as likely and the bottom tier is half
// as likely, which is a difference a player can feel over a run without the
// stat becoming mandatory.
static hf_rarity roll_rarity(hf_rng *rng, float luck) {
  float w[HF_RARITY_COUNT];
  float total = 0.0f;
  for (int i = 0; i < HF_RARITY_COUNT; i++) {
    const float tier = (float)i;
    w[i] = hf_rarity_weight((hf_rarity)i) * (1.0f + luck * tier * 0.55f);
    total += w[i];
  }
  float roll = hf_rng_range(rng, 0.0f, total);
  for (int i = 0; i < HF_RARITY_COUNT; i++) {
    roll -= w[i];
    if (roll <= 0.0f) return (hf_rarity)i;
  }
  return HF_RARITY_COMMON;
}

// Picks a weapon of the rolled tier, preferring one the player does not own —
// a chest that offers a fourth copy of the same gun is a wasted chest.
static bool pick_weapon_of_rarity(hf_rng *rng, hf_rarity want, const hf_weapon *weapons, int n_weapons, uint8_t *out) {
  uint8_t fresh[HF_WPN_BASE_COUNT], owned[HF_WPN_BASE_COUNT];
  int nf = 0, no = 0;
  for (int i = 0; i < HF_WPN_BASE_COUNT; i++) {
    if (HF_WEAPONS[i].rarity != (uint8_t)want) continue;
    bool have = false;
    for (int k = 0; k < n_weapons; k++) {
      if (weapons[k].id == (uint8_t)i) have = true;
    }
    if (have) owned[no++] = (uint8_t)i;
    else fresh[nf++] = (uint8_t)i;
  }
  const int n = nf > 0 ? nf : no;
  if (n == 0) return false;
  *out = (nf > 0 ? fresh : owned)[hf_rng_int(rng, 0, n - 1)];
  return true;
}

void hf_chest_roll(hf_chest_loot *out, hf_rng *rng, const hf_weapon *weapons, int n_weapons, int *weapon_levels,
                   const uint8_t *passive_levels, int rolls, float luck) {
  memset(out, 0, sizeof *out);

  // The jackpot is checked first, and it takes the chest's first slot: an
  // evolution is why the player was saving the passive, and burying it under
  // three common weapons would bury the moment.
  for (int i = 0; i < n_weapons; i++) {
    const int lvl = weapon_levels ? weapon_levels[i] : weapons[i].level;
    if (!hf_weapon_evolution_ready(weapons[i].id, lvl, passive_levels)) continue;
    out->evolved = true;
    out->evolved_from = weapons[i].id;
    out->evolved_to = hf_weapon_evolution_of(weapons[i].id);
    out->evolved_slot = (uint8_t)i;
    break;
  }

  if (rolls < 1) rolls = 1;
  if (rolls > HF_CHEST_MAX_ITEMS) rolls = HF_CHEST_MAX_ITEMS;

  for (int r = 0; r < rolls && out->n < HF_CHEST_MAX_ITEMS; r++) {
    // Luck also buys extra rolls now and then, which is the part of the stat a
    // player actually notices: sometimes a chest simply gives more.
    if (r > 0 && hf_rng_f(rng) > 0.55f + luck * 0.55f) continue;

    const hf_rarity tier = roll_rarity(rng, luck);
    uint8_t wid = 0;
    if (pick_weapon_of_rarity(rng, tier, weapons, n_weapons, &wid)) {
      // A weapon the player already carries merges into it rather than arriving
      // as a second copy of the same gun.
      //
      // `pick_weapon_of_rarity` prefers one the player does not own, but when the
      // rolled tier has nothing fresh left it hands over one they do — and that
      // arrived as a NEW weapon, which meant a duplicate on the fit and a mount
      // picker asking where to put a gun the ship was already carrying. The user's
      // words for the chest were "finish the scroll and the merging"; this is the
      // merging: same weapon, one level more, and nothing to place.
      int owned_slot = -1;
      for (int k = 0; k < n_weapons; k++) {
        if (weapons[k].id == wid) {
          owned_slot = k;
          break;
        }
      }
      if (owned_slot >= 0) {
        const int lvl = weapon_levels ? weapon_levels[owned_slot] : weapons[owned_slot].level;
        const int next = lvl + 1 > HF_WEAPON_MAX_LEVEL ? HF_WEAPON_MAX_LEVEL : lvl + 1;
        out->items[out->n++] = (hf_card){HF_CARD_WEAPON_UP, wid, (uint8_t)next, 0};
      } else {
        out->items[out->n++] = (hf_card){HF_CARD_WEAPON_NEW, wid, 1, 0};
      }
      continue;
    }
    // Nothing of that tier left to give: pay in a passive instead. A chest
    // never comes up empty.
    const int p = hf_rng_int(rng, 0, HF_PAS_COUNT - 1);
    out->items[out->n++] = (hf_card){HF_CARD_PASSIVE, (uint8_t)p, (uint8_t)(passive_levels[p] + 1), 0};
  }

  if (out->n == 0) {
    const int p = hf_rng_int(rng, 0, HF_PAS_COUNT - 1);
    out->items[out->n++] = (hf_card){HF_CARD_PASSIVE, (uint8_t)p, (uint8_t)(passive_levels[p] + 1), 0};
  }
}
