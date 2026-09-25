// ship.c — see ship.h.
#include "ship.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hull_paint.h"

// ── tuning tables ────────────────────────────────────────────────────────────

typedef struct {
  float length;     // world units
  int rows;         // grid rows along the hull
  float beam_ratio; // beam as a fraction of length
  float peak_at;    // where along the hull the beam is widest
  float wing_at;    // where the wings sit, or < 0 for none
  float wing_span;  // how much of the length the wings occupy
  float wing_amp;   // how far they stick out, in cells
  int engines;
  int weapons;
  float hp_mul;
} hf_size_spec;

// Long and narrow on purpose. An earlier pass used a beam around 0.6 of the
// length and every hull came out a balloon; real ships of this style run
// closer to 2.5:1, and wings supply the width that matters.
//
// The wing amplitude falls as the hull grows, and that is the single change
// that made capitals read as capitals. It used to rise — 1.2 on a fighter,
// 1.6 on a capital — which meant the largest hulls in the game were two thirds
// wing: a capital looked like a fighter seen from further away, because in
// every way that mattered to the eye it was one. Now a fighter is a dart with
// the wings doing the work, and a capital is a long hull carrying its own beam
// with fins to steer by, which is the shape the whole genre is built on.
static const hf_size_spec SIZES[HF_SIZE_COUNT] = {
    [HF_SIZE_FIGHTER] = {34.0f, 9, 0.52f, 0.60f, 0.55f, 0.30f, 1.05f, 1, 1, 1.0f},
    [HF_SIZE_FRIGATE] = {58.0f, 13, 0.46f, 0.60f, 0.55f, 0.26f, 0.85f, 2, 2, 2.3f},
    [HF_SIZE_DESTROYER] = {88.0f, 17, 0.40f, 0.61f, 0.56f, 0.24f, 0.80f, 2, 3, 4.8f},
    [HF_SIZE_CRUISER] = {126.0f, 21, 0.33f, 0.62f, 0.57f, 0.22f, 0.65f, 3, 4, 9.5f},
    [HF_SIZE_CAPITAL] = {180.0f, 27, 0.27f, 0.63f, 0.58f, 0.20f, 0.50f, 3, 5, 19.0f},
};

typedef struct {
  const char *name;
  float beam_mul;
  float nose_pow;  // rise of the width curve towards the nose: <1 blunt, >1 needle
  float tail_frac; // tail half-width as a fraction of the beam
  float tail_pow;  // how square the tail is: high means a cut-off stern
  float wing_mul;
  int hull[3];
  int accent[3];
  // ── the shape idea ─────────────────────────────────────────────────────────
  //
  // Everything above this line is a proportion, and a proportion is not a
  // design: six factions that differ only in beam ratio and palette are one
  // ship wearing six skins, which is what the roster looked like before. These
  // six numbers are coarse on purpose. They are the terms that survive being
  // 30 pixels long in the middle of a firefight, where nothing else in this
  // file is visible at all.
  float peak_at;     // where the beam peaks, or <= 0 to use the class's own
  float bow_cap;     // half-beam the prow starts at: 0 is a point, 0.44 is a face
  float waist_at;    // where the hull pinches, or < 0 for a hull with no waist
  float waist_amt;   // share of the local beam the pinch takes out
  float shoulder_at; // where the hull bulges forward of the waist, or < 0
  float shoulder_amt;
  int aft_steps; // 0 for a smooth stern taper, 2+ for terraces
} hf_faction_spec;

// Each faction gets one silhouette idea and one palette. The idea is stated the
// way a shipyard would state it, because that is what it has to be worth:
//
//   PIRATE     a welded raft with a blunt rammed prow and a deep scavenged
//              waist — no two of its hulls are quite the same shape
//   HEGEMONY   the wedge: straight sides running from a chisel bow to a
//              squared transom, no waist, no wings, nothing curved at all
//   TRI        the needle: a drawn point, blade wings, a hull that is barely
//              there between them
//   LUDD       the ark: a bulbous prow and shoulders forward, then terraces
//              stepping down to the stern like a ziggurat
//   REMNANT    the wasp: a shoulder forward, a hard waist, an aft that flares
//              back out around the engines
//   SWARM      the tadpole: one broad head holding the whole beam, then a
//              single long taper to a point
//
// ── why the hull colours are warm ───────────────────────────────────────────
//
// Measured against the reference, this fleet was neutral grey lit by a white
// sun: the ratio of mean red to mean blue over the lit pixels of a ship came
// out at 0.80 to 0.86, band by band. The reference comes out at 1.75 to 1.93 —
// it lights rust. That is a property of the paint, not of the lamp, and this
// table is where the paint is: every plate, belt, deck and wing below is mixed
// from `hull rgb`, and the renderers only ever blit what this bakes.
//
// Putting the warmth here rather than in the Godot hull shader is the whole
// point. The standalone renderer draws these sprites with a white tint and no
// lighting at all, so a tint applied in the shader would be a colour the two
// builds disagree about — the exact class of silent divergence this project has
// already paid for. A palette here changes both renderers at once, and changes
// nothing about the simulation: no colour is drawn from the RNG, so balances
// and every seeded frame of the run are untouched.
//
// Six warm hulls still have to be told apart at a glance, so they are spread
// across value and across hue *inside* the warm band — from near-white bone
// down to near-black oxide, by way of rust, sand and olive. The accents are not
// touched: a hull is one warm family now, and the accent is what carries the
// faction.
static const hf_faction_spec FACTIONS[HF_FACTION_COUNT] = {
    // name, beam, nose^, tail_frac, tail^, wing, hull rgb, accent rgb,
    // peak_at, bow_cap, waist_at, waist_amt, shoulder_at, shoulder_amt, steps
    //                                        hull   r/b    hue    what it is
    [HF_FACTION_PIRATE] = {"PIRATE", 1.10f, 1.05f, 0.56f, 1.7f, 1.30f, {150, 96, 58}, {206, 108, 48},
                           0.0f, 0.34f, 0.52f, 0.20f, 0.26f, 0.10f, 0}, // 2.59  20°  rusted scrap
    [HF_FACTION_HEGEMONY] = {"HEGEMONY", 1.02f, 1.00f, 0.90f, 3.6f, 0.75f, {180, 146, 104}, {216, 174, 64},
                             0.0f, 0.26f, -1.0f, 0.0f, -1.0f, 0.0f, 0}, // 1.73  33°  sand-khaki, the lightest built hull
    [HF_FACTION_TRI] = {"TRI-TACHYON", 0.82f, 1.95f, 0.34f, 1.1f, 1.45f, {202, 138, 88}, {96, 200, 234},
                        0.0f, 0.06f, 0.36f, 0.06f, -1.0f, 0.0f, 0}, // 2.30  26°  bone over rust, the brightest
    [HF_FACTION_LUDD] = {"LUDD", 1.12f, 0.52f, 0.62f, 2.6f, 0.60f, {132, 96, 58}, {198, 128, 62},
                         0.46f, 0.44f, -1.0f, 0.0f, 0.32f, 0.10f, 3}, // 2.28  30°  old ochre, dark
    [HF_FACTION_REMNANT] = {"REMNANT", 0.94f, 1.35f, 0.44f, 1.5f, 1.60f, {150, 132, 80}, {126, 240, 188},
                            0.0f, 0.18f, 0.50f, 0.30f, 0.29f, 0.20f, 0}, // 1.88  44°  warm olive, grown not painted
    // The living one. A blunt, rounded head rather than a nose, a tapering
    // tail instead of a cut-off stern, and oversized fins: nothing about the
    // profile should read as something that was assembled.
    [HF_FACTION_SWARM] = {"SWARM", 1.05f, 0.50f, 0.12f, 1.25f, 1.70f, {126, 82, 70}, {208, 84, 92},
                          0.42f, 0.28f, -1.0f, 0.0f, -1.0f, 0.0f, 0}, // 1.80  10°  dried flesh, darkest
};

// Whether a faction's ships are grown rather than built. Everything downstream
// — the palette, the wreckage, the sound of a hit — keys off this.
bool hf_faction_is_living(hf_faction f) { return f == HF_FACTION_SWARM; }

// What the structural grid is built from, separated from how the silhouette
// was arrived at. A rolled hull reads these out of SIZES; a named hull reads
// them out of its own row in HF_NAMED_HULLS. `build_modules` only ever sees
// this, which is what lets a hand-authored ship reuse the grid builder instead
// of growing a second one beside it.
typedef struct {
  int engines;
  int guns;
  float hp_mul;
  int plating; // rings of armour, from the silhouette edge inwards
  // What the hull is built out of beyond plating. These are not decoration
  // multipliers: `belt` is the thick armour layer amidships, `casemate` is the
  // same layer wrapped around the gun mounts, `bow_heavy` is an armoured prow
  // built to be pointed at something, and `magazines` is how many ammunition
  // handling rooms the hull can serve. All four are placed from the silhouette
  // and from what is already on the grid, never from a random draw — a belt
  // that appears on one Iron Vow and not the next is not a belt, it is noise.
  bool belt;
  bool casemate;
  bool bow_heavy;
  int magazines;
  // Flight decks. A deck is not a scattered cell either: it is a long flat run
  // along the hull's edge, and how many a class carries is what separates a
  // picket from a carrier. Large hulls get them, fighters do not, and the
  // player's own ladder climbs the same table — which is how strike craft
  // arrive with the class that can carry them instead of as a card.
  int hangars;
} hf_hull_traits;

static hf_hull_traits traits_for_size(hf_faction f, hf_size_class size) {
  const int s = (size >= 0 && size < HF_SIZE_COUNT) ? (int)size : (int)HF_SIZE_FRIGATE;
  hf_hull_traits t;
  memset(&t, 0, sizeof t);
  t.engines = SIZES[s].engines;
  t.guns = SIZES[s].weapons;
  t.hp_mul = SIZES[s].hp_mul;
  t.plating = 1;

  // Who builds a hull and who welds one together out of other people's hulls.
  // The Hegemony and the Ludd are the two factions whose ships are the product
  // of a yard: they get the belt, the casemates and the deep magazines. The
  // pirates get one locker under the guns and armour welded onto the bow; the
  // Tri-Tachyon build a rifle, not a bunker; the Remnant's hull was built
  // before it was grown over, so the vaults are still down there.
  switch (f) {
    case HF_FACTION_HEGEMONY:
    case HF_FACTION_LUDD:
      t.belt = true;
      t.casemate = true;
      t.magazines = 2 + s / 3;
      break;
    case HF_FACTION_PIRATE:
      t.magazines = 1 + (s + 1) / 2;
      break;
    case HF_FACTION_TRI:
      t.magazines = 1 + s / 3;
      break;
    case HF_FACTION_REMNANT:
      t.magazines = 1 + s / 4;
      break;
    case HF_FACTION_SWARM:
      // Nothing aboard a living hull is stored; the sac that goes up with the
      // ship is grown, and only a large one grows it at all.
      t.magazines = (s >= (int)HF_SIZE_CRUISER) ? 1 : 0;
      break;
    default: break;
  }

  // A fighter carries no magazine, whatever its faction.
  //
  // Every larger hull can afford one: a volatile store is a liability, and a
  // big ship pays for it out of structure it has to spare, so finding one is a
  // reward for aiming well. A fighter has no structure to spare, so a single
  // area-effect hit that touches the locker removes the whole ship. That made
  // the smallest hull in the game -- and the most common thing on the field --
  // deletable by a stray shockwave, which is not a reward for aiming, it is a
  // coin flip.
  if (s == (int)HF_SIZE_FIGHTER) t.magazines = 0;

  // Flight decks, and who carries them.
  //
  // Nothing below a cruiser. A deck is the one structure that needs length, and
  // a fighter with one would be a fighter that has stopped being one; above
  // that it is doctrine rather than size. The two yards build real carriers
  // when they mean to, the pirates weld a pad onto whatever they have, the
  // Tri-Tachyon and the Remnant carry one because reach beats armour in their
  // books, and the Swarm has nothing to launch but itself, so only a grown
  // capital grows a sac for it. The player's hull climbs this same table, so
  // every faction the player can fly has reached a deck by the time the hull
  // does — later than a gun, and that is the point of it.
  if (s >= (int)HF_SIZE_CRUISER) {
    const int top = (s == (int)HF_SIZE_CAPITAL) ? 1 : 0;
    switch (f) {
      case HF_FACTION_HEGEMONY:
      case HF_FACTION_LUDD:
        t.hangars = 2 + top; // a yard builds a carrier when it means to
        break;
      case HF_FACTION_PIRATE:
      case HF_FACTION_TRI:
      case HF_FACTION_REMNANT:
        t.hangars = 1 + top;
        break;
      case HF_FACTION_SWARM:
        t.hangars = top;
        break;
      default: break;
    }
  }

  return t;
}


const char *hf_hull_archetype_name(hf_hull_archetype a) {
  static const char *N[HF_HULL_ARCHETYPE_COUNT] = {"MONO", "TOWER", "SPINE", "OUTRIGGER", "RAM", "DECK"};
  return (a >= 0 && a < HF_HULL_ARCHETYPE_COUNT) ? N[a] : "?";
}

// Which shapes a faction builds.
//
// Weighted rather than fixed: a pirate might be flying anything it could weld
// together, while a Hegemony line ship is a tower or a deck and nothing else.
// A zero entry means the faction never builds it.
static const uint8_t ARCHETYPE_WEIGHTS[HF_FACTION_COUNT][HF_HULL_ARCHETYPE_COUNT] = {
    //  MONO TOWER SPINE OUTRIG RAM DECK SEGMENT SAC
    [HF_FACTION_PIRATE] = {3, 1, 1, 3, 4, 0, 0, 0},
    [HF_FACTION_HEGEMONY] = {2, 5, 0, 0, 1, 5, 0, 0},
    [HF_FACTION_TRI] = {3, 0, 6, 2, 0, 1, 0, 0},
    [HF_FACTION_LUDD] = {2, 5, 0, 1, 2, 4, 0, 0},
    // Grown over a hull that was built, so it keeps some of the building.
    [HF_FACTION_REMNANT] = {2, 2, 3, 5, 0, 1, 3, 2},
    // A grown thing is not built, it grows: the body is divided by joins and
    // swollen where it carries its spores. The swarm used to be MONO only —
    // one wedge, every ship, at every size — which made the least human
    // faction in the game the least varied one as well.
    [HF_FACTION_SWARM] = {1, 0, 0, 0, 0, 0, 4, 3},
};

bool hf_archetype_is_grown(hf_hull_archetype a) {
  return a == HF_HULL_SEGMENTED || a == HF_HULL_SAC;
}

static hf_hull_archetype roll_archetype(hf_faction f, hf_rng *rng) {
  if (f < 0 || f >= HF_FACTION_COUNT) return HF_HULL_MONO;
  int total = 0;
  for (int i = 0; i < HF_HULL_ARCHETYPE_COUNT; i++) total += ARCHETYPE_WEIGHTS[f][i];
  if (total <= 0) return HF_HULL_MONO;
  int roll = hf_rng_int(rng, 0, total - 1);
  for (int i = 0; i < HF_HULL_ARCHETYPE_COUNT; i++) {
    roll -= ARCHETYPE_WEIGHTS[f][i];
    if (roll < 0) return (hf_hull_archetype)i;
  }
  return HF_HULL_MONO;
}

// ── named hulls ──────────────────────────────────────────────────────────────
//
// Nine silhouettes, drafted rather than rolled. Each array is one half-width
// curve in percent of that hull's own half-beam, nose first; the numbers were
// laid out by hand from a handful of control points and then rounded, which is
// why they read as a curve rather than as a list.
//
// The design rules the nine were picked to satisfy, in the order they matter:
// no two share a proportion (a needle, a slab, a barge, a wasp waist, a
// tadpole), every one is a DESTROYER or larger, and every faction owns at
// least one. The silhouette is what a player learns; the mark is what they
// learn second.

// SALT WIDOW: blunt flared prow, deep waist, splayed stern spurs. A brute.
static const uint8_t SALT_WIDOW_HULL[] = {
     20,  39,  58,  77,  93,  98, 100,  97,  92,  85,
     77,  75,  74,  77,  80,
};
static const uint8_t SALT_WIDOW_WING[] = {
     20,  39,  58,  77,  93,  98, 100,  97,  92,  97,
     87,  75,  74,  77,  80,
};

// PILGRIM'S WEIGHT: a fat barge with side pods, almost as wide as it is long.
static const uint8_t PILGRIMS_WEIGHT_HULL[] = {
     30,  44,  59,  73,  83,  92,  92,  92,  91,  90,
     89,  85,  79,  71,  62,
};
static const uint8_t PILGRIMS_WEIGHT_WING[] = {
     30,  44,  59,  73,  83,  92,  94,  98, 100, 100,
     99,  93,  86,  78,  62,
};

// IRON VOW: slab-sided, square cut, full beam for half its length.
static const uint8_t IRON_VOW_HULL[] = {
     10,  20,  32,  47,  62,  76,  87,  95,  99, 100,
    100, 100, 100, 100, 100, 100, 100, 100,  99,  97,
     90,
};
// Iron Vow has no plates standing proud of the hull; the wing array is the
// same curve, which is the honest way to say "a slab".
static const uint8_t IRON_VOW_WING[] = {
     10,  20,  32,  47,  62,  76,  87,  95,  99, 100,
    100, 100, 100, 100, 100, 100, 100, 100,  99,  97,
     90,
};

// PALE HORSE: needle hull with long blade wings amidships.
static const uint8_t PALE_HORSE_HULL[] = {
      4,   8,  12,  15,  19,  23,  27,  32,  36,  40,
     44,  48,  52,  56,  59,  61,  63,  63,  61,  60,
     55,  51,  46,
};
static const uint8_t PALE_HORSE_WING[] = {
      4,   8,  12,  15,  19,  23,  27,  39,  53,  67,
     80,  94,  96,  97,  99,  96,  88,  79,  71,  64,
     58,  51,  46,
};

// ASHEN THRONE: forward shoulder, hard waist, aft flare. A wasp.
static const uint8_t ASHEN_THRONE_HULL[] = {
     12,  22,  34,  48,  63,  76,  86,  94,  80,  65,
     53,  42,  47,  51,  56,  63,  70,  74,  76,  77,
     71,  64,  58,
};
static const uint8_t ASHEN_THRONE_WING[] = {
     12,  22,  34,  48,  90,  95,  99,  94,  82,  72,
     65,  59,  55,  61,  68,  74,  78,  82,  86,  79,
     71,  64,  58,
};

// CARRION WAKE: a scavenged barge, pinched ahead of the cargo deck.
static const uint8_t CARRION_WAKE_HULL[] = {
     14,  25,  36,  47,  58,  66,  74,  78,  71,  64,
     57,  51,  50,  55,  60,  66,  72,  79,  83,  88,
     92,
};
static const uint8_t CARRION_WAKE_WING[] = {
     14,  25,  36,  47,  58,  66,  82,  90,  97,  94,
     83,  72,  68,  73,  78,  83,  88,  90,  92,  88,
     92,
};

// CHORUS OF TEETH: broad head, lateral fins, a tail that comes to a point.
static const uint8_t CHORUS_OF_TEETH_HULL[] = {
     26,  42,  58,  68,  78,  84,  89,  92,  90,  89,
     86,  81,  76,  69,  61,  54,  43,  33,  22,  14,
      5,
};
static const uint8_t CHORUS_OF_TEETH_WING[] = {
     26,  42,  58,  68,  78,  87,  93,  99,  98,  97,
     95,  90,  82,  74,  66,  55,  44,  33,  22,  14,
      5,
};

// THE LONG LITANY: a gothic ark — beak prow, full shoulders, then a long
// taper aft that the flying buttresses flare back out of.
static const uint8_t THE_LONG_LITANY_HULL[] = {
     10,  19,  30,  44,  59,  74,  85,  96,  98, 100,
    100, 100, 100, 100, 100,  98,  96,  93,  90,  87,
     84,  81,  78,
};
static const uint8_t THE_LONG_LITANY_WING[] = {
     10,  19,  30,  44,  59,  74,  85,  96,  98, 100,
    100, 100, 100, 100, 100,  98,  96,  95,  98,  97,
     91,  81,  78,
};
// THE BROODFATHER: a broad head that holds its width, then a long tail.
static const uint8_t THE_BROODFATHER_HULL[] = {
     34,  45,  57,  64,  72,  77,  82,  87,  90,  92,
     94,  93,  93,  92,  87,  82,  77,  68,  60,  51,
     41,  30,  21,  12,   4,
};
static const uint8_t THE_BROODFATHER_WING[] = {
     34,  45,  57,  64,  72,  90,  96, 100, 100, 100,
    100,  97,  93,  92,  87,  82,  77,  68,  60,  51,
     41,  30,  21,  12,   4,
};
// The table. `length`, `cols` and `rows` stay within a fifth of what the
// rolled generator produces for the same class, because a named hull that
// outgrew its class would be a balance change wearing a costume; the character
// comes from the shape, the mark and the module mix instead.
//
// The four boss hulls, in HF_BOSSES order: SALT WIDOW (0), IRON VOW (1),
// THE LONG LITANY (2), THE BROODFATHER (3). Their `hp_mul` is 1.00 on purpose
// — the battle's own multipliers were measured against a hull of the class,
// and stacking a second multiplier on the boss hulls would quietly move the
// difficulty curve the README's bot table was measured on.
#include "hull_art_data.inc"

const hf_named_hull HF_NAMED_HULLS[] = {
    // name, class line, faction, size, archetype, mark, cols, rows, length,
    // hull, wing, guns, engines, plating, hp_total, elite
    //
    // `hp_total` is the faction's own class average, measured over 24 rolled
    // hulls a class (see `make measure` in the notes), times the ship's
    // character: the ram and the line cruiser a little over, the needle and
    // the carriers a little under. Writing the average down rather than the
    // multiplier keeps the number checkable — the self-test re-measures the
    // average and fails if a named hull has drifted away from its class.
    {"SALT WIDOW", "PIRATE WAR-RAFT", HF_FACTION_PIRATE, HF_SIZE_DESTROYER, HF_HULL_RAM, HF_MARK_PATCHWORK, 9, 15,
     92.0f, SALT_WIDOW_HULL, SALT_WIDOW_WING, 4, 3, 2, 4000.0f, false},
    {"PILGRIM'S WEIGHT", "LUDD PENITENT DESTROYER", HF_FACTION_LUDD, HF_SIZE_DESTROYER, HF_HULL_DECK, HF_MARK_FORGE, 11,
     15, 90.0f, PILGRIMS_WEIGHT_HULL, PILGRIMS_WEIGHT_WING, 5, 3, 2, 6600.0f, true},
    {"IRON VOW", "HEGEMONY LINE CRUISER", HF_FACTION_HEGEMONY, HF_SIZE_CRUISER, HF_HULL_TOWER, HF_MARK_BATTERY, 11, 21,
     126.0f, IRON_VOW_HULL, IRON_VOW_WING, 7, 3, 2, 13300.0f, false},
    {"PALE HORSE", "TRI-TACHYON NEEDLE CRUISER", HF_FACTION_TRI, HF_SIZE_CRUISER, HF_HULL_MONO, HF_MARK_SPINAL, 9, 23,
     134.0f, PALE_HORSE_HULL, PALE_HORSE_WING, 4, 4, 1, 6100.0f, true},
    {"ASHEN THRONE", "REMNANT GRAFTED CRUISER", HF_FACTION_REMNANT, HF_SIZE_CRUISER, HF_HULL_MONO, HF_MARK_RIBS, 11, 23,
     132.0f, ASHEN_THRONE_HULL, ASHEN_THRONE_WING, 5, 3, 1, 6900.0f, true},
    {"CARRION WAKE", "PIRATE CARRIER BARGE", HF_FACTION_PIRATE, HF_SIZE_CRUISER, HF_HULL_OUTRIGGER, HF_MARK_HANGAR, 11,
     21, 124.0f, CARRION_WAKE_HULL, CARRION_WAKE_WING, 6, 3, 1, 9800.0f, true},
    {"CHORUS OF TEETH", "SWARM BROOD CRUISER", HF_FACTION_SWARM, HF_SIZE_CRUISER, HF_HULL_MONO, HF_MARK_HIVE, 11, 21,
     118.0f, CHORUS_OF_TEETH_HULL, CHORUS_OF_TEETH_WING, 5, 2, 1, 8600.0f, true},
    {"THE LONG LITANY", "LUDD CATHEDRAL SHIP", HF_FACTION_LUDD, HF_SIZE_CAPITAL, HF_HULL_TOWER, HF_MARK_GOTHIC, 11, 23,
     180.0f, THE_LONG_LITANY_HULL, THE_LONG_LITANY_WING, 6, 3, 2, 48000.0f, false},
    {"THE BROODFATHER", "SWARM BROOD MOTHER", HF_FACTION_SWARM, HF_SIZE_CAPITAL, HF_HULL_MONO, HF_MARK_HIVE, 13, 25,
     176.0f, THE_BROODFATHER_HULL, THE_BROODFATHER_WING, 5, 2, 1, 23800.0f, false},

// Hulls traced from drawings rather than typed out here. Generated by
// tools/trace-hull.py from the images in assets/hulls/; `make hulls` rewrites
// them and `make check-hulls` fails when they are stale. They are includes
// rather than a table of their own so that adding a ship is never an edit to
// this file — a generated file that has to be spliced into a hand-written one
// is a generated file that will one day be spliced wrong.
//
// Two of them, and not by choice: their arrays have to be declared at file
// scope before this table, and their rows have to be inside it, and C has no
// way to put a declaration in an initialiser.
#include "hull_art_rows.inc"
};
const int HF_NAMED_HULLS_N = (int)(sizeof HF_NAMED_HULLS / sizeof HF_NAMED_HULLS[0]);

// What a cell is, for anything that has to print a hull's anatomy.
//
// The generator places armour, spars, magazines and bunkerage from the
// silhouette, and a drawn hull is given the same anatomy from its own grid, so
// "what is this hull made of" is a question worth being able to ask. A hull of
// featureless cells is not a hull with less detail; it is one the damage model
// cannot reason about at all.
const char *hf_cell_kind_name(hf_cell_kind k) {
  static const char *N[HF_CELL_KIND_COUNT] = {
      "EMPTY", "ARMOR", "ARMOR_HEAVY", "STRUCTURE", "SPAR",   "WEAPON",   "ENGINE", "REACTOR",
      "BRIDGE", "FUEL", "HANGAR",      "MAGAZINE",  "SENSOR",   "RCS",
  };
  return (k >= 0 && k < HF_CELL_KIND_COUNT) ? N[k] : "?";
}

const char *hf_size_name(hf_size_class s) {
  static const char *N[HF_SIZE_COUNT] = {"FIGHTER", "FRIGATE", "DESTROYER", "CRUISER", "CAPITAL"};
  return (s >= 0 && s < HF_SIZE_COUNT) ? N[s] : "?";
}

bool hf_size_from_name(const char *name, hf_size_class *out) {
  if (!name || !out) return false;
  for (int i = 0; i < HF_SIZE_COUNT; i++) {
    if (SDL_strcasecmp(name, hf_size_name((hf_size_class)i)) == 0) {
      *out = (hf_size_class)i;
      return true;
    }
  }
  return false;
}

const char *hf_hull_mark_name(hf_hull_mark m) {
  static const char *N[HF_MARK_COUNT] = {"PLAIN",   "BATTERY", "SPINAL", "HANGAR", "GOTHIC",
                                         "FORGE",   "PATCHWORK", "RIBS", "HIVE"};
  return (m >= 0 && m < HF_MARK_COUNT) ? N[m] : "?";
}

const char *hf_faction_name(hf_faction f) {
  return (f >= 0 && f < HF_FACTION_COUNT) ? FACTIONS[f].name : "?";
}

// The inverse, so a command line can name a hull without a second copy of the
// list living in the argument parser. A parser that knows the names is a parser
// that goes stale the next time a faction is added, silently and in the one
// place nobody looks.
bool hf_faction_from_name(const char *name, hf_faction *out) {
  if (!name || !out) return false;
  for (int i = 0; i < HF_FACTION_COUNT; i++) {
    if (SDL_strcasecmp(name, FACTIONS[i].name) == 0) {
      *out = (hf_faction)i;
      return true;
    }
  }
  return false;
}

SDL_FColor hf_faction_color(hf_faction f) {
  const hf_faction_spec *s = &FACTIONS[(f >= 0 && f < HF_FACTION_COUNT) ? f : 0];
  return hf_rgb(s->hull[0], s->hull[1], s->hull[2]);
}

SDL_FColor hf_faction_accent(hf_faction f) {
  const hf_faction_spec *s = &FACTIONS[(f >= 0 && f < HF_FACTION_COUNT) ? f : 0];
  return hf_rgb(s->accent[0], s->accent[1], s->accent[2]);
}

// ── the silhouette ───────────────────────────────────────────────────────────

// The raw width curve before normalisation. Deliberately asymmetric: a hull
// is not a lens. The nose rises to the beam, the stern is cut off — and the
// exponent of the rise, the stern's width and the squareness of its cut are
// what give each faction its recognisable profile.
//
// `with_wings` selects between the full silhouette and the bare hull, which
// is what lets the wings be drawn as their own surfaces on top.
int hf_ship_rows_for_size(hf_size_class size) {
  if ((int)size < 0 || (int)size >= HF_SIZE_COUNT) return SIZES[HF_SIZE_FIGHTER].rows;
  return SIZES[size].rows;
}

static float raw_profile(const hf_size_spec *sz, const hf_faction_spec *fa, float f, bool with_wings) {
  const float peak = (fa->peak_at > 0.01f) ? fa->peak_at : sz->peak_at;
  float w;

  if (f <= peak) {
    const float u = (peak > 1e-4f) ? f / peak : 0.0f; // 0 at the nose, 1 at the beam
    w = powf(u, fa->nose_pow);
    // A chisel bow: the hull does not come to a point, it comes to a face.
    // Held as a floor over the first third of the bow and then released, so
    // the face merges into whatever curve the faction's exponent produced.
    // Adding the floor to the whole nose instead squared off the Hegemony line
    // cruiser into a rectangle with the corners knocked off.
    if (fa->bow_cap > 0.0f) {
      const float face = fa->bow_cap * (1.0f - u * u);
      if (w < face) w = face;
    }
  } else {
    const float u = (peak < 0.999f) ? (f - peak) / (1.0f - peak) : 0.0f;
    w = 1.0f - (1.0f - fa->tail_frac) * powf(u, fa->tail_pow);

    // Terraces: a cathedral hull steps down to its stern instead of tapering.
    // Three treads of equal depth read as architecture at any zoom, where the
    // same overall taper as one smooth curve reads as a fish.
    if (fa->aft_steps > 0) {
      const float drop = 1.0f - fa->tail_frac;
      const float quantum = drop / (float)fa->aft_steps;
      if (quantum > 1e-4f) {
        const float cut = 1.0f - w;
        w = 1.0f - floorf(cut / quantum) * quantum;
      }
    }
  }

  // A waist pinches the hull, a shoulder bulges it forward of the pinch. Both
  // are bells rather than ramps: a ramp leaves a crease where it starts and
  // the hull reads as two ships glued together. The widths are in units of the
  // local beam, so they follow the class ladder without a second table.
  if (fa->waist_at > 0.0f) {
    const float t = f - fa->waist_at;
    w -= fa->waist_amt * expf(-20.0f * t * t);
  }
  if (fa->shoulder_at > 0.0f) {
    const float t = f - fa->shoulder_at;
    w += fa->shoulder_amt * expf(-16.0f * t * t);
  }
  // A waist deep enough to reach zero would break the hull in two on the way
  // into the grid; the floor keeps a spine-thin row that the flood fill can
  // still walk through, which is what makes a wasp waist a place to cut.
  if (w < 0.05f) w = 0.05f;

  // Wings as a swept plate: straight leading and trailing edges meeting at a
  // point, which reads as a wing where a smooth bump reads as a swelling.
  if (with_wings && sz->wing_at > 0.0f && sz->wing_span > 1e-4f) {
    const float lo = sz->wing_at - sz->wing_span * 0.5f;
    const float hi = sz->wing_at + sz->wing_span * 0.5f;
    if (f > lo && f < hi && sz->wing_at > lo && hi > sz->wing_at) {
      const float rising = (f - lo) / (sz->wing_at - lo);
      const float falling = (hi - f) / (hi - sz->wing_at);
      const float tri = fminf(rising, falling);
      w += sz->wing_amp * fa->wing_mul * tri;
    }
  }
  return w;
}

// Fills in d->gw, d->gh and d->halfw. The profile is normalised so its widest
// point exactly touches the edge of the grid, which keeps the module grid and
// the drawn outline in agreement no matter how the curve came out.
static void build_silhouette(hf_ship_design *d, hf_rng *rng) {
  const hf_size_spec *sz = &SIZES[d->size];
  const hf_faction_spec *fa = &FACTIONS[d->faction];

  d->material = hf_faction_is_living(d->faction) ? HF_MAT_FLESH : HF_MAT_METAL;
  d->archetype = (uint8_t)roll_archetype(d->faction, rng);

  d->gh = sz->rows;
  d->length = sz->length;
  d->cell = d->length / (float)d->gh;

  const float beam = d->length * sz->beam_ratio * fa->beam_mul;
  int cols = (int)lroundf(beam / d->cell);
  if (cols < 3) cols = 3;
  if (cols > HF_GRID_MAX) cols = HF_GRID_MAX;
  // An odd column count gives the hull a true centre line to mount the
  // reactor, bridge and single engines on.
  if (cols % 2 == 0) cols++;
  d->gw = cols;

  // A ram bow is a different front end, not a decoration: the whole first
  // fifth of the hull is widened and squared off, which is what makes the ship
  // look like it was built to hit something.
  const bool ram = d->archetype == HF_HULL_RAM;

  float raw[HF_GRID_MAX];
  float raw_base[HF_GRID_MAX];
  float peak = 0.0f;
  for (int j = 0; j < d->gh; j++) {
    const float f = (d->gh > 1) ? (float)j / (float)(d->gh - 1) : 0.0f;
    float full = raw_profile(sz, fa, f, true);
    float bare = raw_profile(sz, fa, f, false);
    if (ram && f < 0.22f) {
      // Lift the nose off zero and hold it wide, then blend back into the
      // ship's own curve so the ram does not look bolted on.
      const float t = f / 0.22f;
      const float blunt = 0.74f + 0.26f * t;
      const float lift = 0.62f * (1.0f - t * t);
      full = fmaxf(full, blunt) + lift;
      bare = fmaxf(bare, blunt) + lift;
    }
    raw[j] = full;
    raw_base[j] = bare;
    if (raw[j] > peak) peak = raw[j];
  }
  if (peak < 1e-4f) peak = 1e-4f;

  const float half_cols = (float)d->gw * 0.5f;
  d->has_wings = false;
  for (int j = 0; j < d->gh; j++) {
    d->halfw[j] = raw[j] / peak * half_cols;
    d->halfw_base[j] = raw_base[j] / peak * half_cols;
    // A wing exists wherever the plate meaningfully exceeds the bare hull.
    if (d->halfw[j] - d->halfw_base[j] > 0.35f) d->has_wings = true;
  }
  // A hull that pinches to nothing at the very tip leaves the fan with a
  // degenerate first triangle; half a cell keeps the point crisp but real.
  if (d->halfw[0] < 0.5f) d->halfw[0] = 0.5f;
  if (d->halfw[d->gh - 1] < 0.5f) d->halfw[d->gh - 1] = 0.5f;
}

static inline float cell_center_col(const hf_ship_design *d) { return ((float)d->gw - 1.0f) * 0.5f; }

// The hand-authored counterpart, producing exactly the four things the rest of
// the file needs from a silhouette — gw, gh, halfw and halfw_base — from the
// named hull's typed rows instead of from the faction curve.
//
// Normalised the same way and clamped the same way, so nothing downstream can
// tell a drafted hull from a rolled one. That is deliberate: the moment the
// grid builder can tell them apart, there are two code paths to keep in step
// and the destruction model has two kinds of ship to be correct about.
static void build_named_silhouette(hf_ship_design *d, const hf_named_hull *n) {
  d->material = hf_faction_is_living((hf_faction)n->faction) ? HF_MAT_FLESH : HF_MAT_METAL;
  d->archetype = n->archetype;
  d->mark = n->mark;

  d->gh = n->rows;
  d->length = n->length;
  d->cell = d->length / (float)d->gh;
  d->gw = n->cols;
  if (d->gw % 2 == 0) d->gw++;
  if (d->gw < 3) d->gw = 3;
  if (d->gw > HF_GRID_MAX) d->gw = HF_GRID_MAX;

  // The table's percentages are relative: whatever the widest row says becomes
  // the full half-beam, so a hull cannot be authored smaller than its grid by
  // a typo in the numbers.
  float peak = 1e-4f;
  for (int j = 0; j < d->gh; j++) {
    const float w = (float)n->wing[j];
    if (w > peak) peak = w;
  }

  const float half_cols = (float)d->gw * 0.5f;
  d->has_wings = false;
  for (int j = 0; j < d->gh; j++) {
    d->halfw[j] = (float)n->wing[j] / peak * half_cols;
    d->halfw_base[j] = (float)n->hull[j] / peak * half_cols;
    if (d->halfw_base[j] > d->halfw[j]) d->halfw_base[j] = d->halfw[j];
    if (d->halfw[j] - d->halfw_base[j] > 0.35f) d->has_wings = true;
  }
  if (d->halfw[0] < 0.5f) d->halfw[0] = 0.5f;
  if (d->halfw[d->gh - 1] < 0.5f) d->halfw[d->gh - 1] = 0.5f;
}

// Which cells are hull. One function because both silhouette builders hand
// their curve to the same test: a cell belongs to the ship when its centre is
// inside the half-width for its row.
static int build_solid(const hf_ship_design *d, uint8_t *solid) {
  memset(solid, 0, HF_GRID_MAX * HF_GRID_MAX);
  const float center = cell_center_col(d);
  int n_solid = 0;
  for (int j = 0; j < d->gh; j++) {
    for (int i = 0; i < d->gw; i++) {
      const float dx = (float)i - center;
      if (fabsf(dx) <= d->halfw[j]) {
        solid[j * d->gw + i] = 1;
        n_solid++;
      }
    }
  }
  return n_solid;
}

// ── the structural grid ──────────────────────────────────────────────────────


static inline bool cell_solid(const hf_ship_design *d, const uint8_t *solid, int i, int j) {
  if (i < 0 || i >= d->gw || j < 0 || j >= d->gh) return false;
  return solid[j * d->gw + i] != 0;
}

// Base hit points per module kind, before the size multiplier. Armour is
// cheap to hit and hard to break; the reactor is the opposite, which is what
// makes aiming at a capital ship's core a real decision.
//
// The three new kinds sit where their names say and no higher. A belt cell is
// a plate and a third, a spar is a frame and a third, and a magazine is the
// softest thing aboard short of a fuel bunker — which is the trade the module
// exists to offer. The first numbers tried here were 26 and 20, and they were
// wrong for a reason worth writing down: hit points multiply by the class
// multiplier, which is 19 on a capital, so every cell of spine cost more than
// a whole frigate's worth of the class curve. A hull is allowed to get tougher
// when it grows structure; it is not allowed to move the difficulty table the
// bot measurements in the README were taken on by forty per cent. At these
// values the whole roster came out about ten per cent heavier than before,
// which is the size of change the design can carry without re-measuring it.
static int kind_base_hp(uint8_t kind) {
  switch (kind) {
    case HF_CELL_ARMOR: return 14;
    case HF_CELL_ARMOR_HEAVY: return 18;
    case HF_CELL_STRUCTURE: return 9;
    case HF_CELL_SPAR: return 12;
    case HF_CELL_WEAPON: return 7;
    case HF_CELL_ENGINE: return 8;
    case HF_CELL_REACTOR: return 26;
    case HF_CELL_BRIDGE: return 13;
    case HF_CELL_FUEL: return 5;
    case HF_CELL_MAGAZINE: return 6;
    // A hangar is a hole in the hull with a deck in it, so it is plating that
    // has stopped being plating: six where the armour it replaces is fourteen.
    // That is the whole cost of carrying aircraft, and it is why the deck is
    // worth shooting at rather than merely worth knowing about.
    case HF_CELL_HANGAR: return 6;
    case HF_CELL_SENSOR: return 4;
    default: return 6;
  }
}

// Spreads an authored durability total across the modules the silhouette
// produced. Called after the grid exists, so the number in the table means the
// same thing for a wide hull and a narrow one.
static void scale_modules_to_total(hf_ship_design *d, float total) {
  long base = 0;
  for (int i = 0; i < d->n_mods; i++) base += kind_base_hp(d->mods[i].kind);
  if (base <= 0 || total <= 0.0f) return;
  const float k = total / (float)base;
  for (int i = 0; i < d->n_mods; i++) {
    int hp = (int)((float)kind_base_hp(d->mods[i].kind) * k + 0.5f);
    if (hp < 1) hp = 1;
    d->mods[i].hp_max = (int16_t)hp;
    d->mods[i].hp = d->mods[i].hp_max;
  }
}

// Converting a cell's kind after the fact has to redo its hit points, or a
// belt cell keeps the frame's nine and the number stops matching the name.
static void set_kind(hf_module *m, uint8_t kind, float hp_mul) {
  m->kind = kind;
  int hp = (int)((float)kind_base_hp(kind) * hp_mul + 0.5f);
  if (hp < 1) hp = 1;
  m->hp_max = (int16_t)hp;
  m->hp = m->hp_max;
}

static int add_module(hf_ship_design *d, uint8_t *solid, int i, int j, uint8_t kind, float hp_mul, int8_t *grid_out) {
  if (d->n_mods >= HF_MOD_MAX) return -1;
  if (!cell_solid(d, solid, i, j)) return -1;
  if (d->grid[j * d->gw + i] != HF_MOD_NONE) return (int)d->grid[j * d->gw + i];

  const float center = cell_center_col(d);
  hf_module *m = &d->mods[d->n_mods];
  memset(m, 0, sizeof *m);
  m->kind = kind;
  m->gx = (int8_t)i;
  m->gy = (int8_t)j;
  m->hp_max = (int16_t)((float)kind_base_hp(kind) * hp_mul);
  m->hp = m->hp_max;
  if (kind == HF_CELL_REACTOR || kind == HF_CELL_BRIDGE) m->flags |= HF_MODF_CORE;

  // Local space with the nose at -Y, so the renderer never flips anything.
  m->wx = ((float)i - center) * d->cell;
  m->wy = ((float)j - ((float)d->gh - 1.0f) * 0.5f) * d->cell;

  m->px = (int16_t)(HF_SPRITE_MARGIN + i * HF_PX_PER_CELL);
  m->py = (int16_t)(HF_SPRITE_MARGIN + j * HF_PX_PER_CELL);
  m->pw = m->ph = HF_PX_PER_CELL;

  for (int k = 0; k < 8; k++) m->nbr[k] = HF_MOD_NONE;

  const int idx = d->n_mods++;
  d->grid[j * d->gw + i] = (uint8_t)idx;
  if (grid_out) grid_out[j * d->gw + i] = 1;
  return idx;
}

// Places the nozzles across the stern.
//
// The old version walked one column forward from the tail and took whatever it
// hit first. On a hull whose stern comes to a point — the Swarm's tail, the
// Tri-Tachyon needle — every nozzle was aimed at the same cell, all three
// landed on it, and the ship flew with one bell drawn and three counted. Now
// each engine takes the aft-most free cell nearest the column it was aimed at,
// so a wide transom gets a row of bells and a pointed tail gets a cluster:
// two flanking one, which is what a tail looks like when it has thrusters.
static void place_engines(hf_ship_design *d, uint8_t *solid, int engines, float hp_mul) {
  const float center = cell_center_col(d);
  d->n_engines = 0;
  d->engine_row = d->gh - 1;

  for (int e = 0; e < engines; e++) {
    const float spread = (engines == 1) ? 0.0f : ((float)e / (float)(engines - 1) * 2.0f - 1.0f);
    const int want = (int)lroundf(center + spread * d->halfw[d->gh - 1] * 0.62f);

    int best = -1, bj = -1;
    for (int j = d->gh - 1; j >= 0 && best < 0; j--) {
      int bidx = -1, bestd = 1 << 20;
      for (int i = 0; i < d->gw; i++) {
        if (!cell_solid(d, solid, i, j)) continue;
        if (d->grid[j * d->gw + i] != HF_MOD_NONE) continue; // a bell already here
        const int dd = abs(i - want);
        if (dd < bestd) {
          bestd = dd;
          bidx = i;
        }
      }
      if (bidx >= 0) {
        best = bidx;
        bj = j;
      }
    }
    if (best < 0) break;
    if (add_module(d, solid, best, bj, HF_CELL_ENGINE, hp_mul, NULL) < 0) break;
    if (d->n_engines < 4) d->engine_col[d->n_engines] = (int8_t)best;
    d->n_engines++;
    if (bj < d->engine_row) d->engine_row = bj;
  }
}

// Finds the solid cell closest to a target point, so a core module lands near
// where the design intends even when the hull is asymmetric.
static bool nearest_solid(const hf_ship_design *d, const uint8_t *solid, float ti, float tj, int *oi, int *oj) {
  float best = 1e9f;
  bool found = false;
  for (int j = 0; j < d->gh; j++) {
    for (int i = 0; i < d->gw; i++) {
      if (!cell_solid(d, solid, i, j)) continue;
      const float dx = (float)i - ti, dy = (float)j - tj;
      const float dist = dx * dx + dy * dy;
      if (dist < best) {
        best = dist;
        *oi = i;
        *oj = j;
        found = true;
      }
    }
  }
  return found;
}

// True when a cell is close enough to a gun mount to be part of its casemate.
// The mounts are placed on the skin of the hull, so their armour is the two
// cells abreast of them and the one inboard; anything further away is hull,
// not gun house.
static bool near_weapon(const hf_ship_design *d, int i, int j) {
  for (int dy = -1; dy <= 1; dy++) {
    for (int dx = -2; dx <= 2; dx++) {
      const int ni = i + dx, nj = j + dy;
      if (ni < 0 || ni >= d->gw || nj < 0 || nj >= d->gh) continue;
      const uint8_t idx = d->grid[nj * d->gw + ni];
      if (idx == HF_MOD_NONE) continue;
      if (d->mods[idx].kind == HF_CELL_WEAPON) return true;
    }
  }
  return false;
}

// The spine.
//
// A connected run down the centre line from the bow to the engines, in the
// cells nothing else has claimed. Two things make it worth aiming at. It is
// the toughest thing aboard after the reactor, so a gun that can open a hull
// anywhere has to work twice as hard to open it *here*; and where the hull
// pinches, which is the entire reason the Remnant and the Swarm have a waist,
// it is the only thing crossing — so a player who learns to put a beam through
// the waist takes the front half off in one go.
//
// Where the reactor, the bridge or the bunkerage sit on the centre line the
// run is interrupted, and that is honest: those cells are already spoken for
// and a spar drawn over them would lie about what the player is shooting at.
// The artwork joins them up instead, because that is what a keel looks like on
// a ship whose vitals are on its centre line.
static void place_spar(hf_ship_design *d, float hp_mul) {
  const int c0 = (int)cell_center_col(d); // gw is odd, so this is the true centre
  for (int j = 1; j + 1 < d->gh; j++) {
    // A capital's keel is a girder, not a wire.
    const int half = (d->halfw[j] >= 4.0f) ? 1 : 0;
    for (int off = -half; off <= half; off++) {
      const int i = c0 + off;
      if (i < 0 || i >= d->gw) continue;
      const uint8_t idx = d->grid[j * d->gw + i];
      if (idx == HF_MOD_NONE) continue;
      hf_module *m = &d->mods[idx];
      if (m->kind != HF_CELL_STRUCTURE && m->kind != HF_CELL_ARMOR) continue;
      set_kind(m, HF_CELL_SPAR, hp_mul);
    }
  }
}

// Magazines.
//
// Under the guns, because that is where the ammunition is and because that is
// where a player will look for it: a magazine nobody can find is a magazine
// that does nothing but make the ship tougher. Each mount gets a handling room
// in the frame inboard of it, so a hull has roughly as many of them as it has
// batteries, and the cell that goes up when it is hit sits between the player
// and the ship's vitals.
//
// A hull with no guns left to serve gets a deep magazine beside the reactor
// instead — the same target, one deck down, which is where a capital keeps the
// rest of its shells.
static void place_magazines(hf_ship_design *d, int want, float hp_mul) {
  if (want <= 0) return;
  const int c0 = (int)cell_center_col(d);
  int placed = 0;

  for (int n = 0; n < d->n_mods && placed < want; n++) {
    const int wi = d->mods[n].gx, wj = d->mods[n].gy;
    if (d->mods[n].kind != HF_CELL_WEAPON) continue;
    const int dir = (wi < c0) ? 1 : -1;
    for (int step = 1; step <= 3; step++) {
      const int i = wi + dir * step;
      if (i < 0 || i >= d->gw) break;
      const uint8_t idx = d->grid[wj * d->gw + i];
      if (idx == HF_MOD_NONE) break;
      hf_module *m = &d->mods[idx];
      if (m->kind != HF_CELL_STRUCTURE) continue;
      set_kind(m, HF_CELL_MAGAZINE, hp_mul);
      placed++;
      break;
    }
  }

  if (placed < want && d->core_mod > 0) {
    const int ri = d->mods[d->core_mod].gx, rj = d->mods[d->core_mod].gy;
    for (int dy = -2; dy <= 2 && placed < want; dy++) {
      for (int dx = -2; dx <= 2 && placed < want; dx++) {
        const int i = ri + dx, j = rj + dy;
        if (i < 0 || i >= d->gw || j < 0 || j >= d->gh) continue;
        const uint8_t idx = d->grid[j * d->gw + i];
        if (idx == HF_MOD_NONE) continue;
        hf_module *m = &d->mods[idx];
        if (m->kind != HF_CELL_STRUCTURE) continue;
        set_kind(m, HF_CELL_MAGAZINE, hp_mul);
        placed++;
      }
    }
  }
}

// The silhouette helpers are defined with the baking passes further down; the
// grid passes need only this one, which answers "which columns of this row are
// inside the hull".
static bool row_span(const hf_ship_design *d, int j, int *first, int *last);

// Flight decks.
//
// A hangar is a long flat run, not a scattered cell, and it has to be findable:
// the deck is the module whose destruction stops the aircraft, so a player who
// wants the launches to stop needs to know where to shoot. So it goes along the
// hull's outer edge amidships — the one place where the silhouette runs parallel
// to the centre line for several rows — on alternating flanks, one cell wide and
// as many rows long as the hull will give it. Which is also the shape of the
// belt, and deliberately so: on a yard hull the deck takes the place of the
// heavy plate, because that is what a carrier gives up for its aircraft.
//
// The cells it takes are the outer ring, which is plating: fourteen hit points
// of armour become six hit points of deck. That is the cost of carrying strike
// craft, and it lands in the one place a hull can least afford it, which is why
// the answer to a carrier is to attack it rather than to out-shoot it.
static void place_hangars(hf_ship_design *d, int want, float hp_mul) {
  if (want <= 0) return;
  bool used[HF_GRID_MAX];
  memset(used, 0, sizeof used);

  for (int deck = 0; deck < want; deck++) {
    const bool port = (deck & 1) == 0;
    int best_start = -1, best_len = 0, best_cand = 0;

    // Four places a deck can go, not two: the two edges of the hull and the row
    // inboard of each. Only the edges were considered, which is why a capital
    // whose edge is stepped one column per row — a drawn hull, or a generated
    // one with a heavy belt — was refused a deck it plainly has room for. The
    // straightness rule still applies to whichever column is chosen.
    for (int cand = 0; cand < 4; cand++) {
      const bool s_port = (cand < 2) ? port : !port;
      const int inset = (cand & 1);
      int run_start = -1, run_len = 0, prev_i = -1000;
      for (int j = 0; j < d->gh; j++) {
        const float f = (d->gh > 1) ? (float)j / (float)(d->gh - 1) : 0.0f;
        // Amidships only: forward of this the hull is still widening and aft of
        // it the stern is coming in, and a deck that follows either is a deck
        // drawn as a staircase.
        if (f < 0.26f || f > 0.80f || d->halfw[j] < 1.6f) {
          run_len = 0;
          prev_i = -1000;
          continue;
        }
        int first = 0, last = 0;
        if (!row_span(d, j, &first, &last) || used[j]) {
          run_len = 0;
          prev_i = -1000;
          continue;
        }
        const int i = s_port ? (first + inset) : (last - inset);
        if (i < first || i > last) {
          run_len = 0;
          prev_i = -1000;
          continue;
        }
        const uint8_t idx = d->grid[j * d->gw + i];
        const uint8_t kind = (idx == HF_MOD_NONE) ? HF_CELL_EMPTY : d->mods[idx].kind;
        const bool convertible = (kind == HF_CELL_ARMOR || kind == HF_CELL_ARMOR_HEAVY || kind == HF_CELL_STRUCTURE);
        // The run has to keep running straight: a deck that jumps a column
        // every row is a deck on a hull that has none to spare.
        if (convertible && run_len > 0 && abs(i - prev_i) > 1) run_len = 0;
        if (convertible) {
          if (run_len == 0) run_start = j;
          run_len++;
          if (run_len > best_len) {
            best_len = run_len;
            best_start = run_start;
            best_cand = cand;
          }
        } else {
          run_len = 0;
        }
        prev_i = i;
      }
    }

    // Three rows is a pad; four is a deck. A hull that cannot find three has no
    // business carrying aircraft, so it simply does not get this one.
    //
    // Which hulls those are is worth being able to ask: nothing on the screen
    // says whether a carrier failed to get a deck or never wanted one, and a
    // boss that is supposed to fly fighters and does not looks exactly like
    // aircraft being broken. HF_DBG_DECKS=1 prints the refusal and the run it
    // was refused for.
    if (best_start < 0 || best_len < 3) {
      static int dbg = -1;
      if (dbg < 0) {
        const char *e = SDL_getenv("HF_DBG_DECKS");
        dbg = (e && e[0] == '1') ? 1 : 0;
      }
      if (dbg) {
        fprintf(stderr, "hulkfall: decks: %s (%s) wanted %d, best straight run %d rows\n",
                d->name ? d->name : "?", hf_size_name((hf_size_class)d->size), want, best_len);
      }
      continue;
    }
    if (best_len > 4) best_len = 4;

    const bool s_port = (best_cand < 2) ? port : !port;
    const int inset = (best_cand & 1);
    for (int j = best_start; j < best_start + best_len; j++) {
      int first = 0, last = 0;
      if (!row_span(d, j, &first, &last)) continue;
      const int i = s_port ? (first + inset) : (last - inset);
      if (i < first || i > last) continue;
      const uint8_t idx = d->grid[j * d->gw + i];
      if (idx == HF_MOD_NONE) continue;
      hf_module *m = &d->mods[idx];
      if (m->kind != HF_CELL_ARMOR && m->kind != HF_CELL_ARMOR_HEAVY && m->kind != HF_CELL_STRUCTURE) continue;
      set_kind(m, HF_CELL_HANGAR, hp_mul);
      used[j] = true;
    }
  }
}

// Decks for a hull whose modules were built somewhere else.
//
// The drawn hulls come in through hull_art.c, which cuts a drawing into cells and
// has no traits table: it never placed a deck, so neither of the two capitals in
// level one — both of them carriers by class, and the hulls the player actually
// meets first — could fly a wing, and a player flying a drawn capital could not
// either. The rule is the same one the generated hulls use, so it lives in one
// place and this is the door into it.
void hf_ship_place_decks_for_class(hf_ship_design *d) {
  if (!d) return;
  const hf_hull_traits tr = traits_for_size(d->faction, d->size);
  place_hangars(d, tr.hangars, 1.0f);
}

static void build_modules(hf_ship_design *d, uint8_t *solid, const hf_hull_traits *tr) {
  const float center = cell_center_col(d);
  d->n_mods = 0;
  memset(d->grid, HF_MOD_NONE, sizeof d->grid);

  place_engines(d, solid, tr->engines, tr->hp_mul);

  // Reactor aft of amidships, bridge forward of it: the two modules worth
  // aiming at, placed where a hull naturally keeps its vitals.
  int ci = 0, cj = 0;
  d->core_mod = 0;
  if (nearest_solid(d, solid, center, (float)d->gh * 0.62f, &ci, &cj)) {
    d->core_mod = add_module(d, solid, ci, cj, HF_CELL_REACTOR, tr->hp_mul, NULL);
  }
  if (nearest_solid(d, solid, center, (float)d->gh * 0.27f, &ci, &cj)) {
    add_module(d, solid, ci, cj, HF_CELL_BRIDGE, tr->hp_mul, NULL);
  }
  if (nearest_solid(d, solid, center, 0.6f, &ci, &cj)) {
    add_module(d, solid, ci, cj, HF_CELL_SENSOR, tr->hp_mul, NULL);
  }

  // Fuel sits between the reactor and the engines, so a hit there is the
  // fireworks it should be.
  const int fuel_row = (d->gh + d->engine_row) / 2;
  for (int j = fuel_row; j <= d->engine_row; j++) {
    for (int i = 0; i < d->gw; i++) {
      if (!cell_solid(d, solid, i, j)) continue;
      if (fabsf((float)i - center) > d->halfw[j] * 0.55f) continue;
      add_module(d, solid, i, j, HF_CELL_FUEL, tr->hp_mul, NULL);
    }
  }

  // Weapon hardpoints: read the skin of the hull, then spread the mounts along
  // it, alternating sides so a ship is never armed on one flank only.
  int skin_i[HF_GRID_MAX * 2], skin_j[HF_GRID_MAX * 2], n_skin = 0;
  for (int j = 1; j < d->gh - 1; j++) {
    int leftmost = -1, rightmost = -1;
    for (int i = 0; i < d->gw; i++) {
      if (cell_solid(d, solid, i, j)) {
        if (leftmost < 0) leftmost = i;
        rightmost = i;
      }
    }
    if (leftmost < 0) continue;
    if (n_skin < HF_GRID_MAX * 2) {
      skin_i[n_skin] = leftmost;
      skin_j[n_skin] = j;
      n_skin++;
    }
    if (rightmost != leftmost && n_skin < HF_GRID_MAX * 2) {
      skin_i[n_skin] = rightmost;
      skin_j[n_skin] = j;
      n_skin++;
    }
  }
  for (int w = 0; w < tr->guns && n_skin > 0; w++) {
    const float place = 0.22f + 0.52f * ((float)w / (float)(tr->guns > 1 ? tr->guns - 1 : 1));
    const int want = (int)(place * (float)(d->gh - 1));
    // Alternate flanks, and break ties towards the empty side. The old search
    // took the first row that matched, and the port entries always came first
    // in the skin list, so a seven-gun cruiser came out with its whole battery
    // on one side and a bare starboard flank — the comment above promised the
    // opposite and nothing checked it.
    const int side = w & 1;
    int best = -1, bestd = 1 << 20;
    int fallback = -1;
    for (int s = 0; s < n_skin; s++) {
      if (skin_j[s] < 0) continue;
      // A cell that already holds something cannot hold a gun.
      //
      // add_module() returns the module that is already there rather than
      // placing a new one, so choosing an occupied cell did not fail loudly —
      // it did nothing at all, and the mount vanished. On a narrow hull, where
      // nearly every cell is on the skin and the engines and cores have already
      // taken their pick, that was most of them: every fighter in the game was
      // generated with zero hardpoints while the size table asked for one.
      //
      // A hardpoint is not decoration. It is the module an enemy shoots off to
      // disarm you, and it is where your own muzzle flashes are drawn.
      if (d->grid[skin_j[s] * d->gw + skin_i[s]] != HF_MOD_NONE) continue;
      if (fallback < 0) fallback = s;
      const bool port = (skin_i[s] * 2 < d->gw);
      const int dd = abs(skin_j[s] - want) + ((port == (side == 0)) ? 0 : 2);
      if (dd < bestd) {
        bestd = dd;
        best = s;
      }
    }
    // Preferred row first, any free skin cell second. A hull narrow enough that
    // its whole beam is one cell wide has no row to prefer.
    if (best < 0) best = fallback;
    if (best >= 0) {
      add_module(d, solid, skin_i[best], skin_j[best], HF_CELL_WEAPON, tr->hp_mul, NULL);
      // Retire this slot so the next mount does not land on the same cell.
      skin_j[best] = -1000;
    }
  }

  // Everything still empty becomes frame; the outer ring of frame becomes
  // armour. Doing armour last means every weapon, engine and core module is
  // already spoken for and cannot be overwritten by plating.
  for (int j = 0; j < d->gh; j++) {
    for (int i = 0; i < d->gw; i++) {
      if (cell_solid(d, solid, i, j)) add_module(d, solid, i, j, HF_CELL_STRUCTURE, tr->hp_mul, NULL);
    }
  }

  // Plating, ring by ring.
  //
  // One ring is what a rolled hull gets; a hull built to be shot at — a ram, a
  // line cruiser — carries two, and the second ring is the difference between
  // "armoured" as an adjective and as a number of hit points.
  //
  // The rings come from distance to open space rather than from a scan that
  // converts cells as it walks. Two wrong versions came first: converting in
  // place made the result depend on scan order (a cell whose port neighbour
  // had just been plated looked interior and stayed frame), and deciding
  // against the previous ring's *armour modules* treated every weapon, engine
  // and fuel module as open space, which plated the whole aft end of the ship
  // — 92% of an Iron Vow came out as armour, and the interior frame that makes
  // a hull worth shooting in a particular order had disappeared.
  {
    uint8_t dist[HF_GRID_MAX * HF_GRID_MAX];
    for (int j = 0; j < d->gh; j++) {
      for (int i = 0; i < d->gw; i++) dist[j * d->gw + i] = cell_solid(d, solid, i, j) ? 0xFF : 0;
    }
    const int rings = tr->plating < 1 ? 1 : (tr->plating > 3 ? 3 : tr->plating);
    static const int DX[4] = {-1, 1, 0, 0}, DY[4] = {0, 0, -1, 1};
    for (int step = 0; step < rings; step++) {
      for (int j = 0; j < d->gh; j++) {
        for (int i = 0; i < d->gw; i++) {
          if (!cell_solid(d, solid, i, j)) continue;
          uint8_t best = dist[j * d->gw + i];
          for (int k = 0; k < 4; k++) {
            const int ni = i + DX[k], nj = j + DY[k];
            if (ni < 0 || ni >= d->gw || nj < 0 || nj >= d->gh) {
              best = 0;
              break;
            }
            const uint8_t nd = dist[nj * d->gw + ni];
            if (nd < best) best = nd;
          }
          dist[j * d->gw + i] = (uint8_t)(best + 1);
        }
      }
    }
    for (int j = 0; j < d->gh; j++) {
      for (int i = 0; i < d->gw; i++) {
        const uint8_t idx = d->grid[j * d->gw + i];
        if (idx == HF_MOD_NONE) continue;
        hf_module *m = &d->mods[idx];
        if (m->kind != HF_CELL_STRUCTURE) continue;
        if (dist[j * d->gw + i] > rings) continue;
        set_kind(m, HF_CELL_ARMOR, tr->hp_mul);
      }
    }

    // ── the heavy layer ──────────────────────────────────────────────────────
    //
    // A second ring of plating is a number; a belt is a shape. This is the
    // difference between a hull that is armoured and a hull that *looks*
    // armoured, and it is the reason the two heavy factions read as heavy from
    // across the screen. The layer goes where the silhouette says a belt goes:
    // the cells of the outer ring amidships, where the hull holds its beam and
    // the edge runs parallel to the centre line. It stops where the hull turns
    // in towards the bow, which is why the belt on a dagger is short and the
    // belt on an ark runs most of the length — measured off the curve, not
    // typed in as a row range that would be wrong for every other class.
    //
    // The bow face is the same plate at the other end of the ship, and a
    // casemate is the same plate bent around a gun mount. A hull with a
    // rammed prow gets the bow face whether or not its builders could afford a
    // belt, which is what a ram *is*.
    const bool bow_face = tr->bow_heavy || d->archetype == HF_HULL_RAM;
    if (tr->belt || tr->casemate || bow_face) {
      for (int j = 0; j < d->gh; j++) {
        const float f = (d->gh > 1) ? (float)j / (float)(d->gh - 1) : 0.0f;
        const bool prow = (j <= d->gh / 12);
        const bool amidships = (f > 0.30f && f < 0.78f);
        for (int i = 0; i < d->gw; i++) {
          const uint8_t idx = d->grid[j * d->gw + i];
          if (idx == HF_MOD_NONE) continue;
          hf_module *m = &d->mods[idx];
          if (m->kind != HF_CELL_ARMOR && m->kind != HF_CELL_STRUCTURE) continue;
          const bool outer = dist[j * d->gw + i] <= 1;
          bool heavy = false;
          if (prow && bow_face) heavy = true;
          else if (outer && tr->belt && amidships && d->halfw[j] >= 1.6f) heavy = true;
          else if (outer && tr->casemate && near_weapon(d, i, j)) heavy = true;
          if (heavy) set_kind(m, HF_CELL_ARMOR_HEAVY, tr->hp_mul);
        }
      }
    }
  }

  place_spar(d, tr->hp_mul);
  place_magazines(d, tr->magazines, tr->hp_mul);
  place_hangars(d, tr->hangars, tr->hp_mul);

  // Adjacency: the graph milestone 2 floods from the core to find what a hit
  // has just cut loose.
  for (int n = 0; n < d->n_mods; n++) {
    hf_module *m = &d->mods[n];
    int k = 0;
    for (int dy = -1; dy <= 1; dy++) {
      for (int dx = -1; dx <= 1; dx++) {
        if (dx == 0 && dy == 0) continue;
        const int ni = m->gx + dx, nj = m->gy + dy;
        if (ni < 0 || ni >= d->gw || nj < 0 || nj >= d->gh) {
          k++;
          continue;
        }
        m->nbr[k++] = d->grid[nj * d->gw + ni];
      }
    }
  }
}

// ── baking ───────────────────────────────────────────────────────────────────

// ── surface helpers ──────────────────────────────────────────────────────────
//
// What the hull's geometry is, in the coordinates the rest of the game uses:
// which cell is solid, which columns a row occupies, where a row starts. The art
// is painted from these by hull_paint.c, and the damage model erases pixels by
// the same grid, so the two cannot drift apart.

static inline bool hull_cell(const hf_ship_design *d, int i, int j) {
  if (i < 0 || i >= d->gw || j < 0 || j >= d->gh) return false;
  return d->grid[j * d->gw + i] != HF_MOD_NONE;
}

// The occupied columns of one row, or false if the row is empty.
static bool row_span(const hf_ship_design *d, int j, int *first, int *last) {
  if (j < 0 || j >= d->gh) return false;
  int a = -1, b = -1;
  for (int i = 0; i < d->gw; i++) {
    if (d->grid[j * d->gw + i] == HF_MOD_NONE) continue;
    if (a < 0) a = i;
    b = i;
  }
  if (a < 0) return false;
  if (first) *first = a;
  if (last) *last = b;
  return true;
}

static inline float row_y(const hf_ship_design *d, int j) {
  return (float)HF_SPRITE_MARGIN + (float)j * (float)HF_PX_PER_CELL;
}

static inline float cell_x(const hf_ship_design *d, int i) {
  return (float)HF_SPRITE_MARGIN + (float)i * (float)HF_PX_PER_CELL;
}

static inline float mid_x(const hf_ship_design *d) { return (float)d->sprite_w * 0.5f; }

// Half-width of a row in sprite pixels, which is the curve every detail pass
// hangs off. Clamped away from zero so a needle's first row still has an inside.
static inline float row_half_px(const hf_ship_design *d, int j) {
  const int r = (j < 0) ? 0 : (j >= d->gh ? d->gh - 1 : j);
  const float hw = d->halfw[r] * (float)HF_PX_PER_CELL - 1.0f;
  return hw < 1.0f ? 1.0f : hw;
}

static bool bake_ship(hf_ship_design *d, SDL_Renderer *ren, hf_rng *rng) {
  const int body_w = d->gw * HF_PX_PER_CELL;
  const int body_h = d->gh * HF_PX_PER_CELL;
  d->sprite_w = body_w + 2 * HF_SPRITE_MARGIN;
  d->sprite_h = body_h + 2 * HF_SPRITE_MARGIN;
  d->world_per_px = d->cell / (float)HF_PX_PER_CELL;

  // The artwork lives in hull_paint.c. What is left here is the part that is
  // not art: the sprite's size, its scale in the world, and the lighting
  // surface, all of which the damage model and the renderer read.
  //
  // The painter takes no hf_rng: its randomness is drawn from a stream seeded
  // from d->seed inside the canvas. `rng` is kept in the signature because the
  // call site has one and because passing it here is the mistake this comment
  // exists to prevent — a cosmetic change must never be able to shift the
  // structural layout, and vice versa.
  (void)rng;
  if (!hf_hull_paint(d, ren)) return false;
  // The painter bakes the lighting surface from the same height field it painted
  // from. This is the fallback for a hull that arrived with artwork but no map,
  // which is the drawn-hull path.
  if (!d->normal) hf_ship_bake_normal(d, ren);
  return true;
}

// ── public ───────────────────────────────────────────────────────────────────

// A named hull has no seed of its own, so its per-plate shades and weld beads
// are derived from its name. That is the whole trick: with no RNG in the
// signature there is nothing to forget to pass, and the ship cannot drift
// between runs even if the call site changes.
static uint64_t named_seed(const hf_named_hull *n) {
  uint64_t h = 1469598103934665603ULL;
  for (const char *p = n->name; *p; p++) {
    h ^= (uint64_t)(unsigned char)*p;
    h *= 1099511628211ULL;
  }
  return h;
}

static bool finish_ship(hf_ship_design *d, SDL_Renderer *ren, uint8_t *solid, const hf_hull_traits *tr) {
  build_modules(d, solid, tr);
  if (d->n_mods < 1 || d->core_mod <= 0) {
    fprintf(stderr, "hulkfall: hull %s produced no core module\n", d->name ? d->name : "(rolled)");
    return false;
  }
  // The module table has to be able to hold every cell of the grid. A hull
  // that overflows it is worse than a hull that fails to generate: the cells
  // past the cap stay drawn but belong to no module, so they can never be shot
  // off and the ship keeps a piece of itself that is not really there.
  if (d->n_mods >= HF_MOD_MAX) {
    fprintf(stderr, "hulkfall: hull %s needs more than %d modules\n", d->name ? d->name : "(rolled)", HF_MOD_MAX);
    return false;
  }
  // Art randomness comes from its own stream so that changing a cosmetic
  // detail never shifts the structural layout, or vice versa. A named hull
  // seeds that stream from its own name, which is why it needs no RNG at all.
  hf_rng art_rng;
  hf_rng_seed(&art_rng, d->seed, 0xa27);
  if (!bake_ship(d, ren, &art_rng)) {
    hf_ship_design_free(d);
    return false;
  }
  return true;
}

bool hf_ship_generate(hf_ship_design *d, SDL_Renderer *ren, hf_rng *rng, hf_faction faction, hf_size_class size) {
  memset(d, 0, sizeof *d);
  d->faction = (faction >= 0 && faction < HF_FACTION_COUNT) ? faction : HF_FACTION_PIRATE;
  d->size = (size >= 0 && size < HF_SIZE_COUNT) ? size : HF_SIZE_FRIGATE;
  d->named = -1;
  d->mark = HF_MARK_NONE;
  d->seed = ((uint64_t)hf_rng_u32(rng) << 32) ^ (uint64_t)hf_rng_u32(rng);

  build_silhouette(d, rng);

  uint8_t solid[HF_GRID_MAX * HF_GRID_MAX];
  const int n_solid = build_solid(d, solid);
  if (n_solid < 3) {
    fprintf(stderr, "hulkfall: ship generator produced an empty hull\n");
    return false;
  }

  const hf_hull_traits tr = traits_for_size(d->faction, d->size);
  return finish_ship(d, ren, solid, &tr);
}

bool hf_named_hull_generate(hf_ship_design *d, SDL_Renderer *ren, int index) {
  if (index < 0 || index >= HF_NAMED_HULLS_N) return false;
  const hf_named_hull *n = &HF_NAMED_HULLS[index];

  memset(d, 0, sizeof *d);
  d->faction = (hf_faction)n->faction;
  d->size = (hf_size_class)n->size;
  d->named = index;
  d->name = n->name;
  d->class_line = n->class_line;
  d->seed = named_seed(n);

  build_named_silhouette(d, n);

  uint8_t solid[HF_GRID_MAX * HF_GRID_MAX];
  const int n_solid = build_solid(d, solid);
  if (n_solid < 3) {
    fprintf(stderr, "hulkfall: named hull %s produced an empty hull\n", n->name);
    return false;
  }

  // Built at nominal hit points and then spread across the authored total,
  // which is where a named hull's durability comes from rather than from the
  // class table.
  hf_hull_traits tr = traits_for_size((hf_faction)n->faction, (hf_size_class)n->size);
  tr.engines = n->engines;
  tr.guns = n->guns;
  tr.hp_mul = 1.0f;
  tr.plating = n->plating;
  // A named hull is a ship somebody designed, so every one of them gets a bow
  // worth looking at, and the ones drafted with two rings of plating get the
  // belt as well. That is what makes the Iron Vow and the Long Litany read as
  // heavy even among their own kind, where a rolled sister ship may not be.
  tr.bow_heavy = true;
  if (n->plating >= 2) tr.belt = true;
  if (n->mark == HF_MARK_BATTERY) tr.casemate = true;
  if (!finish_ship(d, ren, solid, &tr)) return false;
  scale_modules_to_total(d, n->hp_total);
  return true;
}

void hf_ship_design_free(hf_ship_design *d) {
  // The mounts' art belongs to the design: the surfaces were cut for it and the
  // sprites wrap those surfaces. Freeing one without the other is either a leak
  // or a dangling wrapper.
  for (int i = 0; i < HF_HARDPOINT_MAX; i++) {
    if (d->mount_art[i]) hf_sprite_free(d->mount_art[i]);
    if (d->mount_surf[i]) SDL_DestroySurface(d->mount_surf[i]);
    d->mount_art[i] = NULL;
    d->mount_surf[i] = NULL;
  }
  if (!d) return;
  if (d->sprite) hf_sprite_free(d->sprite);
  d->sprite = NULL;
  if (d->normal) hf_sprite_free(d->normal);
  d->normal = NULL;
}

// ── the relief the construction implies ──────────────────────────────────────
//
// A hull is a grid of plates. Some stand proud — armour, a casemate, a weapon
// mount — and some are recessed, and between any two of them is a groove the
// width of a pixel or two. None of that is in the artwork as a shape; it is in
// the artwork as a drawing of a shape, which is a different thing, and telling
// the two apart is exactly what the renderer cannot do on its own.
//
// So the height comes from here instead. Each module gets a height from its
// kind, and falls away over the last few pixels before its own edge, which
// turns every module into a bevelled plate and every join into a groove. The
// sunlight then rakes across the ship's construction rather than across its
// paint.
//
// Deliberately not read from the artwork: a hull's colour is not its shape, and
// the whole reason this exists is the measurement that said so — the brightness
// gradient inside a module is 105% of the gradient at its edges.
static float normal_height_for_kind(uint8_t kind) {
  // Three levels, not thirteen.
  //
  // Every kind used to have a height of its own, and since the kinds alternate
  // from module to module — armour at the rim, structure inside, a spar down
  // the middle, a bunker here and there — the relief came out as a lattice of
  // little plates. That is the grid texture the user reported, and it is why
  // the ships read as tiles rather than as hulls: with `--flat-hull`, which
  // draws the sprite and no lighting at all, the same hull is clean.
  //
  // A hull seen from above is a deck with things standing on it and things sunk
  // into it. So: the deck is one height, and the step threshold below is wider
  // than the spread within it, which is what makes a run of armour, structure
  // and spar into one flat surface instead of a grid.
  switch (kind) {
    // Standing proud: what the hull is armoured around, and what the player is
    // meant to be able to pick out from above.
    case HF_CELL_WEAPON: return 1.00f;
    case HF_CELL_BRIDGE: return 0.94f;
    case HF_CELL_REACTOR: return 0.92f;
    case HF_CELL_SENSOR: return 0.90f;
    // Sunk into it: a hangar is a well, an engine is a recess at the stern, and
    // a manoeuvring thruster is a notch in the flank.
    case HF_CELL_HANGAR: return 0.52f;
    case HF_CELL_ENGINE: return 0.60f;
    case HF_CELL_RCS: return 0.64f;
    // The deck, within four hundredths of itself: armour, the frame under it,
    // the bunkers and the plating all read as one surface.
    case HF_CELL_ARMOR_HEAVY: return 0.82f;
    case HF_CELL_ARMOR: return 0.80f;
    case HF_CELL_SPAR: return 0.79f;
    case HF_CELL_STRUCTURE: return 0.78f;
    case HF_CELL_MAGAZINE:
    case HF_CELL_FUEL:
    default: return 0.77f;
  }
}

// How far in from a module's edge the plate bevels, in sprite pixels. Two is
// about a cell's worth of drawing at every class the game builds, and a bevel
// wider than a cell would swallow the module whole.
#define HF_NORMAL_BEVEL_PX 2.0f

bool hf_ship_bake_normal(hf_ship_design *d, SDL_Renderer *ren) {
  if (!d || !ren || d->sprite_w <= 0 || d->sprite_h <= 0 || d->n_mods <= 0) return false;
  const int w = d->sprite_w, h = d->sprite_h;

  float *height = calloc((size_t)w * (size_t)h, sizeof(float));
  if (!height) return false;

  // Every module is a plate at its own height, and the relief is the *steps*
  // between them.
  //
  // The first version bevelled every module's own rectangle, and that is a grid:
  // a 148-module capital came out covered in a regular lattice of grooves, one
  // around every cell, including the hundreds of seams between two plates of
  // exactly the same kind and height. The user's words were that after the
  // modules break there is a grid texture left on the hull and it looks strange.
  // What a hull actually has is edges where something changes — armour meeting
  // structure, a turret standing off the deck, the silhouette itself.
  //
  // The plate a pixel stands on comes from `hf_ship_module_at_pixel`, not from
  // the module rectangles. That is the difference between a hull and a lattice:
  // the rectangles overlap and leave seams, so "no module owns this pixel" is
  // true all over the inside of a hull, and every such seam became a groove the
  // moment it was treated as sky. The pixel-to-module map is the same one the
  // wreckage cutter uses, so it is a tiling by construction.
  {
    const float step_eps = 0.06f;
    float *plate = malloc((size_t)w * (size_t)h * sizeof(float));
    if (!plate) {
      free(height);
      return false;
    }
    for (int y = 0; y < h; y++) {
      for (int x = 0; x < w; x++) {
        const int m = hf_ship_module_at_pixel(d, x, y);
        plate[(size_t)y * (size_t)w + x] = m >= 0 ? normal_height_for_kind(d->mods[m].kind) : -1.0f;
      }
    }

    for (int y = 0; y < h; y++) {
      for (int x = 0; x < w; x++) {
        const size_t i = (size_t)y * (size_t)w + x;
        const float own = plate[i];
        if (own < 0.0f) continue;
        // How far this pixel is from a step, out to HF_NORMAL_BEVEL_PX. Flat
        // plate in the middle of a run of the same plate, ramped at its edges.
        int found = -1;
        for (int r = 0; r <= HF_NORMAL_BEVEL_PX && found < 0; r++) {
          for (int oy = -r; oy <= r && found < 0; oy++) {
            for (int ox = -r; ox <= r && found < 0; ox++) {
              if (ox > -r && ox < r && oy > -r && oy < r) continue; // ring only
              const int nx = x + ox, ny = y + oy;
              if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
              const float nb = plate[(size_t)ny * (size_t)w + nx];
              if (nb < 0.0f || fabsf(nb - own) > step_eps) found = r;
            }
          }
        }
        // A bevel, not a cliff: a hard edge between two plates one pixel apart
        // produces a normal that flips through ninety degrees and lights as a
        // black line. The groove is real, the cliff is not.
        const float t = found < 0 ? 1.0f : (float)found / HF_NORMAL_BEVEL_PX;
        height[i] = own * (0.55f + 0.45f * t);
      }
    }
    free(plate);
  }

  // Sobel, then encode. The scale is what turns a one-pixel groove into a slope
  // the sun can catch; it is the same kind of number as the shader's own
  // u_normal_strength and lives here because here it is applied once.
  uint8_t *px = malloc((size_t)w * (size_t)h * 4);
  if (!px) {
    free(height);
    return false;
  }
  const float slope = 1.2f;
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      const int xm = x > 0 ? x - 1 : x, xp = x + 1 < w ? x + 1 : x;
      const int ym = y > 0 ? y - 1 : y, yp = y + 1 < h ? y + 1 : y;
      const float hl = height[(size_t)y * w + xm], hr = height[(size_t)y * w + xp];
      const float hu = height[(size_t)ym * w + x], hd = height[(size_t)yp * w + x];
      float nx = (hl - hr) * slope;
      float ny = (hu - hd) * slope;
      const float len = sqrtf(nx * nx + ny * ny + 1.0f);
      nx /= len;
      ny /= len;
      const float nz = 1.0f / len;
      uint8_t *o = &px[((size_t)y * w + x) * 4];
      o[0] = (uint8_t)((nx * 0.5f + 0.5f) * 255.0f + 0.5f);
      o[1] = (uint8_t)((ny * 0.5f + 0.5f) * 255.0f + 0.5f);
      o[2] = (uint8_t)((nz * 0.5f + 0.5f) * 255.0f + 0.5f);
      // Coverage is the union of the modules, which is a superset of the
      // artwork: the corners of a cell are hull as far as the grid is concerned
      // and sky as far as the drawing is. The renderer multiplies by the
      // sprite's own alpha, so the difference is never seen — what matters is
      // that no hull pixel is left with no normal at all.
      o[3] = 255;
    }
  }
  free(height);

  // Uploaded straight into the texture rather than through a surface, and that
  // is not a shortcut. `hf_sprite_from_surface` keeps a *borrowed* pointer to
  // the surface it was given, because every other caller's surface outlives the
  // sprite — the artwork registry holds them for the life of the run. Here the
  // surface would be freed on the next line, and the sprite would be left
  // pointing at freed memory that the bridge reads back whenever the renderer
  // asks for this hull's relief. It did, for one build, and the numbers it
  // reported were of whatever had been allocated there since.
  if (d->normal) hf_sprite_free(d->normal);
  d->normal = hf_sprite_new(ren, w, h);
  if (!d->normal) {
    free(px);
    return false;
  }
  // ARGB8888 in memory on a little-endian machine is B,G,R,A, and the encoder
  // above writes R,G,B,A.
  {
    SDL_Surface *tmp = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4);
    if (!tmp) {
      hf_sprite_free(d->normal);
      d->normal = NULL;
      free(px);
      return false;
    }
    SDL_Surface *argb = SDL_ConvertSurface(tmp, SDL_PIXELFORMAT_ARGB8888);
    SDL_DestroySurface(tmp);
    if (!argb) {
      hf_sprite_free(d->normal);
      d->normal = NULL;
      free(px);
      return false;
    }
    const bool ok = SDL_UpdateTexture(d->normal->tex, NULL, argb->pixels, argb->pitch);
    SDL_DestroySurface(argb);
    if (!ok) {
      hf_sprite_free(d->normal);
      d->normal = NULL;
      free(px);
      return false;
    }
  }
  free(px);
  return true;
}

void hf_ship_connected(const hf_ship_design *d, const uint8_t *alive, uint8_t *reachable) {
  memset(reachable, 0, (size_t)d->n_mods);

  // Iterative flood from every living core module. With at most a few hundred
  // modules a simple explicit stack beats any cleverness.
  uint8_t stack[HF_MOD_MAX];
  int top = 0;

  for (int n = 0; n < d->n_mods; n++) {
    if (!alive[n]) continue;
    if (!(d->mods[n].flags & HF_MODF_CORE)) continue;
    reachable[n] = 1;
    if (top < HF_MOD_MAX) stack[top++] = (uint8_t)n;
  }

  while (top > 0) {
    const int n = stack[--top];
    for (int k = 0; k < 8; k++) {
      const uint8_t nb = d->mods[n].nbr[k];
      if (nb == HF_MOD_NONE || reachable[nb] || !alive[nb]) continue;
      reachable[nb] = 1;
      if (top < HF_MOD_MAX) stack[top++] = nb;
    }
  }
}

int hf_ship_module_at_pixel(const hf_ship_design *d, int sx, int sy) {
  const int gx = (sx - HF_SPRITE_MARGIN) / HF_PX_PER_CELL;
  const int gy = (sy - HF_SPRITE_MARGIN) / HF_PX_PER_CELL;
  if (gx < 0 || gx >= d->gw || gy < 0 || gy >= d->gh) return -1;
  const uint8_t m = d->grid[gy * d->gw + gx];
  return m == HF_MOD_NONE ? -1 : (int)m;
}
