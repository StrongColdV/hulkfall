// ship.c — see ship.h.
#include "ship.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

// How wide the flat face at one end of the hull is drawn, in pixels.
//
// Both ends used to run to a single point on the centre line whatever the
// profile said, so a hull designed with a flat prow — every Hegemony ship,
// every Ludd ark — was drawn with a spike bolted onto the bow and the armoured
// face the design was for was nowhere on screen. The cap is read off the
// hull's own first and last rows, which is the only way the drawing and the
// curve cannot disagree: a needle gets a two-pixel tip, a chisel bow gets a
// face as wide as the row behind it.
static float end_cap_px(const hf_ship_design *d, int j) {
  float hw = d->halfw[j] * (float)HF_PX_PER_CELL * 0.58f;
  const float limit = d->halfw[j] * (float)HF_PX_PER_CELL;
  if (hw > limit) hw = limit;
  if (hw < 1.0f) hw = 1.0f;
  return hw;
}

// The drawn outline, sampled at each row's edges. Star-shaped about the
// centre line by construction, so a single fan fills it correctly.
static int hull_outline(const hf_ship_design *d, SDL_FPoint *pts) {
  const float cx = (float)d->sprite_w * 0.5f;
  const float nose = (float)HF_SPRITE_MARGIN - 3.0f;
  const float tail = (float)(HF_SPRITE_MARGIN + d->gh * HF_PX_PER_CELL + 3);
  int n = 0;

  const float nc = end_cap_px(d, 0);
  pts[n++] = (SDL_FPoint){cx - nc, nose};
  pts[n++] = (SDL_FPoint){cx + nc, nose};
  for (int j = 0; j < d->gh; j++) {
    const float y = (float)HF_SPRITE_MARGIN + ((float)j + 0.5f) * HF_PX_PER_CELL;
    pts[n++] = (SDL_FPoint){cx + d->halfw[j] * HF_PX_PER_CELL, y};
  }
  const float tc = end_cap_px(d, d->gh - 1);
  pts[n++] = (SDL_FPoint){cx + tc, tail};
  pts[n++] = (SDL_FPoint){cx - tc, tail};
  for (int j = d->gh - 1; j >= 0; j--) {
    const float y = (float)HF_SPRITE_MARGIN + ((float)j + 0.5f) * HF_PX_PER_CELL;
    pts[n++] = (SDL_FPoint){cx - d->halfw[j] * HF_PX_PER_CELL, y};
  }
  return n;
}

// ── surface helpers ──────────────────────────────────────────────────────────
//
// Every pass below draws inside the silhouette and nowhere else. That is not
// tidiness: the contour is a dilation of the finished alpha mask, so a line
// that strays into the margin grows its own little outline in space, and the
// hull ends up wearing a halo of disconnected brackets.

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

// Walks outboard from the centre of a row and reports the last column that is
// really part of the hull, so a detail drawn at a fraction of the local beam
// cannot step off the edge on the rows where the curve pinches.
static bool hull_x_solid(const hf_ship_design *d, int j, float x) {
  const int i = (int)floorf((x - (float)HF_SPRITE_MARGIN) / (float)HF_PX_PER_CELL);
  return hull_cell(d, i, j);
}

// True when a cell lies wholly inside the drawn silhouette, not merely
// overlapping it. Details that touch the edge have to be gated on this: the
// outline is smooth and the grid is not, so a highlight drawn on the outer
// half of an edge cell hangs in space, and the contour dilation then traces a
// little bracket around it. The base fill and the plating do not use it —
// they are drawn as row bands that follow the curve instead.
static bool cell_fits(const hf_ship_design *d, int i, int j) {
  if (!hull_cell(d, i, j)) return false;
  if (j < 0 || j >= d->gh) return false;
  const float dx = fabsf((float)i - ((float)d->gw - 1.0f) * 0.5f);
  return dx + 0.5f <= d->halfw[j] + 0.01f;
}

// One band of one row, between two lateral fractions of the local half-width.
// The band's corners are taken at the row centres, which is where halfw is
// defined, so a stack of these tiles the silhouette exactly — this is what
// makes a fill bend with the hull instead of stepping along the grid.
static void row_band(SDL_Renderer *ren, const hf_ship_design *d, int j, float fa, float fb, SDL_FColor c) {
  const float cx = mid_x(d);
  const float cpx = (float)HF_PX_PER_CELL;
  const int j2 = (j + 1 < d->gh) ? j + 1 : j;
  const float y0 = row_y(d, j) + cpx * 0.5f;
  const float y1 = (j + 1 < d->gh) ? row_y(d, j + 1) + cpx * 0.5f : y0 + cpx;
  const float a0 = d->halfw[j] * cpx, a1 = d->halfw[j2] * cpx;
  const SDL_FPoint quad[4] = {
      {cx + fa * a0, y0}, {cx + fb * a0, y0}, {cx + fb * a1, y1}, {cx + fa * a1, y1},
  };
  hf_poly_flat(ren, quad, 4, c);
}

// A line that follows the silhouette between two lateral fractions, one row
// per segment. Used for strakes, seams and the lit rim: anything that has to
// look like it was built around the hull rather than drawn on a rectangle.
static void hull_curve(SDL_Renderer *ren, const hf_ship_design *d, float fa, float fb, int j0, int j1, SDL_FColor c) {
  const float cx = mid_x(d);
  const float cpx = (float)HF_PX_PER_CELL;
  for (int j = j0; j + 1 <= j1 && j + 1 < d->gh; j++) {
    const float y0 = row_y(d, j) + cpx * 0.5f;
    const float y1 = row_y(d, j + 1) + cpx * 0.5f;
    hf_line(ren, cx + fa * d->halfw[j] * cpx, y0, cx + fa * d->halfw[j + 1] * cpx, y1, c);
  }
}

// Draws a run of small bright dots along a line: the weld bead, the rivet row
// and the deck-edge light are all the same mark at different scales.
static void bead_line(SDL_Renderer *ren, float x0, float y0, float x1, float y1, float step, float size,
                      SDL_FColor c) {
  const float dx = x1 - x0, dy = y1 - y0;
  const float len = sqrtf(dx * dx + dy * dy);
  if (len < 0.5f) return;
  const int n = (int)(len / step);
  for (int k = 0; k <= n; k++) {
    const float t = (float)k * step / len;
    hf_fill_rect(ren, (SDL_FRect){x0 + dx * t, y0 + dy * t, size, size}, c);
  }
}

// A raised block with a hard shadow on the side away from the light and a lit
// lip on the side towards it. This one function is most of what makes a
// top-down hull read as a solid: in a view from directly above there is no
// perspective to say "this stands proud", only the offset shadow.
static void raise_block(SDL_Renderer *ren, SDL_FRect r, SDL_FColor face, float lift) {
  hf_fill_rect(ren, (SDL_FRect){r.x + lift, r.y + lift, r.w, r.h}, hf_rgba(14, 16, 22, 150));
  hf_fill_rect(ren, r, face);
  hf_fill_rect(ren, (SDL_FRect){r.x, r.y, r.w, 1.0f}, hf_shade(face, 1.34f));
  hf_fill_rect(ren, (SDL_FRect){r.x, r.y, 1.0f, r.h}, hf_shade(face, 1.18f));
}

// ── plating ──────────────────────────────────────────────────────────────────

// Hull plating.
//
// The layer between the silhouette and the module details, and the one that
// does most of the work: a hull painted a single flat colour with greebles on
// top reads as a shape with things on it, while the same hull broken into
// uneven plates reads as a structure.
//
// Two passes. Sheets first, laid in a running bond so the seams stagger the
// way real plating does instead of forming graph paper. Then strakes: lines at
// fixed fractions of the *local* beam, so they run the length of the hull and
// bend with it. The strakes are what a player actually reads as "hull" from
// across the screen — a straight seam says the ship was drawn in a rectangle,
// a seam that follows the curve says it was built around a frame.
static void bake_plating(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);

  // A grown hull has no plates. It gets mottling instead, which is the same
  // job done by different means, laid down as row bands for the same reason
  // the plating is: the edge of the hull is a curve, not a staircase.
  if (d->material == HF_MAT_FLESH) {
    const SDL_FColor base = hf_faction_color(d->faction);
    for (int j = 0; j < d->gh; j++) {
      const float k = 0.86f + 0.28f * hf_rng_f(rng);
      row_band(ren, d, j, -1.0f, 1.0f, hf_shade(base, k));
      for (int lobe = 0; lobe < 3; lobe++) {
        const float f = hf_rng_range(rng, -0.85f, 0.85f);
        const float r = hf_rng_range(rng, 2.0f, 5.0f);
        const float y = row_y(d, j) + c * 0.5f;
        hf_blob(ren, cx + f * row_half_px(d, j), y, r, hf_rgba(226, 150, 150, 30), hf_rgba(226, 150, 150, 0), 8);
      }
    }
    return;
  }

  const SDL_FColor base = hf_faction_color(d->faction);

  // Plate size in cells: bigger hulls are plated in bigger sheets, which keeps
  // the number of visible plates roughly constant across the size ladder.
  const int pw = 2 + d->gw / 9;
  const int ph = 2 + d->gh / 6;
  const int shift = (pw / 2 > 0) ? pw / 2 : 1; // the running bond

  // Sheets. One quad per plate column per row, clipped to the row's own edges,
  // so the plate pattern is a property of the hull and the outline is a
  // property of the curve. The previous version filled one rectangle per grid
  // cell; every edge cell therefore painted its outer half outside the drawn
  // silhouette, the contour traced the staircase, and a hand-authored hull
  // with a pointed prow came out looking like a lozenge.
  for (int j = 0; j + 1 < d->gh; j++) {
    const int band = j / ph;
    const float y0 = row_y(d, j) + c * 0.5f;
    const float y1 = row_y(d, j + 1) + c * 0.5f;
    const float h0 = d->halfw[j] * c, h1 = d->halfw[j + 1] * c;
    int i = 0;
    while (i < d->gw) {
      if (!hull_cell(d, i, j) && !hull_cell(d, i, j + 1)) {
        i++;
        continue;
      }
      const int px = (i + band * shift) / pw;
      int k = i;
      while (k + 1 < d->gw && ((k + 1 + band * shift) / pw) == px) k++;

      const float xa = (float)HF_SPRITE_MARGIN + (float)i * c;
      const float xb = (float)HF_SPRITE_MARGIN + (float)(k + 1) * c;
      const uint32_t h = (uint32_t)(px * 73856093u) ^ (uint32_t)(band * 19349663u) ^ (uint32_t)d->seed;
      const float shade = 0.86f + 0.26f * (float)((h >> 8) & 0xFFu) / 255.0f;
      const SDL_FColor face = hf_shade(base, shade);

      const float l0 = fmaxf(xa, cx - h0), l1 = fmaxf(xa, cx - h1);
      const float r0 = fminf(xb, cx + h0), r1 = fminf(xb, cx + h1);
      if (r0 <= l0 && r1 <= l1) {
        i = k + 1;
        continue;
      }
      const SDL_FPoint quad[4] = {{l0, y0}, {r0, y0}, {r1, y1}, {l1, y1}};
      hf_poly_flat(ren, quad, 4, face);

      // The seam where the plate ends, and the lit lip on the leading side of
      // the next one. Both are drawn on the row boundary rather than inside a
      // cell, which is what stops the plate pattern from reading as a grid.
      const bool edge_y = ((j % ph) == ph - 1);
      if (edge_y) {
        hf_line(ren, l0, y1, r0, y1, hf_rgba(14, 16, 24, 130));
        hf_line(ren, l0, y1 + 1.0f, r0, y1 + 1.0f, hf_rgba(226, 234, 250, 26));
      }
      // Rivets, two to a plate on the rows between the transverse seams.
      if (((j + px) % 3) == 0 && !edge_y) {
        bead_line(ren, l0 + 1.5f, y0 + c * 0.5f, r0 - 1.5f, y0 + c * 0.5f, 6.0f, 1.0f, hf_rgba(232, 238, 250, 40));
      }
      i = k + 1;
    }
  }

  // Nose and tail caps: the flat faces the row bands stop short of. Drawn as
  // quads to the same cap width the outline uses, so the deck and the drawn
  // edge agree; as triangles to a point they left the base fill showing in the
  // corners of every flat-prowed hull, as a pale wedge on the bow.
  {
    const float y0 = row_y(d, 0) + c * 0.5f;
    const float nose = (float)HF_SPRITE_MARGIN - 3.0f;
    const float nc = end_cap_px(d, 0);
    const SDL_FPoint tip[4] = {
        {cx - nc, nose}, {cx + nc, nose}, {cx + d->halfw[0] * c, y0}, {cx - d->halfw[0] * c, y0}};
    hf_poly_flat(ren, tip, 4, hf_shade(base, 1.06f));
    const float yt = row_y(d, d->gh - 1) + c * 0.5f;
    const float tail = (float)(HF_SPRITE_MARGIN + d->gh * HF_PX_PER_CELL + 3);
    const float tc = end_cap_px(d, d->gh - 1);
    const SDL_FPoint aft[4] = {
        {cx - tc, tail}, {cx + tc, tail}, {cx + d->halfw[d->gh - 1] * c, yt}, {cx - d->halfw[d->gh - 1] * c, yt}};
    hf_poly_flat(ren, aft, 4, hf_shade(base, 0.86f));
  }

  // Strakes: two runs a side, at fixed fractions of the local half-width. The
  // lines a player actually reads as "hull" from across the screen.
  const float frac[2] = {0.42f, 0.78f};
  const SDL_FColor seam = hf_rgba(10, 13, 22, 175);
  const SDL_FColor lip = hf_rgba(226, 234, 250, 56);
  for (int side = 0; side < 2; side++) {
    const float sgn = side ? -1.0f : 1.0f;
    for (int f = 0; f < 2; f++) {
      const float fx = sgn * frac[f];
      hull_curve(ren, d, fx, fx, 0, d->gh - 1, seam);
      hull_curve(ren, d, fx, fx, 1, d->gh - 1, lip);
    }
  }

  // Grime: a few streaks running aft from the transverse seams, so the hull has
  // a direction even where the silhouette is symmetric.
  for (int j = ph; j + 2 < d->gh; j += ph * 2) {
    const int n = 1 + (int)(hf_rng_f(rng) * 2.0f);
    const float half = d->halfw[j] * c;
    for (int k = 0; k < n; k++) {
      const float f = hf_rng_range(rng, -0.8f, 0.8f);
      const float x = cx + f * half;
      const float len = hf_rng_range(rng, 3.0f, 9.0f);
      const float a = hf_rng_range(rng, 18.0f, 38.0f);
      hf_fill_rect(ren, (SDL_FRect){x, row_y(d, j) + c, 1.0f, len}, hf_rgba(20, 16, 12, (int)a));
    }
  }
}

// ── structure ────────────────────────────────────────────────────────────────
//
// The layer between the plating and the machinery: frames, bays and the belt.
//
// Two things had to change here, and both of them were about scale. A hull
// painted in one flat colour with greebles on top reads as a shape with things
// on it no matter how good the greebles are; what makes a capital read as
// enormous is *repetition* — the same bay drawn twelve times down a flank, the
// same frame every third row — because the eye counts the repeats and gets a
// length out of them. And the heavy armour had to stop being an adjective: it
// is a belt you can see, drawn where the belt modules actually are, so what
// the player aims at and what the picture shows are the same thing.

// Which module kind owns a cell, or HF_MOD_NONE.
static uint8_t cell_kind(const hf_ship_design *d, int i, int j) {
  if (i < 0 || i >= d->gw || j < 0 || j >= d->gh) return HF_MOD_NONE;
  const uint8_t idx = d->grid[j * d->gw + i];
  return idx == HF_MOD_NONE ? HF_MOD_NONE : d->mods[idx].kind;
}

// A patch of deck between two lateral fractions of the local half-width,
// stacked a row at a time so it bends with the hull. `row_band` is the
// full-width case of the same idea.
static void hull_patch(SDL_Renderer *ren, const hf_ship_design *d, int j0, int j1, float fa, float fb, SDL_FColor c) {
  for (int j = j0; j <= j1 && j < d->gh; j++) {
    if (j < 0) continue;
    row_band(ren, d, j, fa, fb, c);
  }
}

// Transverse frames: the ship's ribs, one every few rows.
//
// A hull needs something at right angles to its length or every line on it
// runs the same way and the deck reads as a sheet of paper. These are drawn as
// shadows with a lit leading edge rather than as lines, so they look like
// structure standing proud of the plating — which is also how the profile of a
// capital gets its terraces read as architecture rather than as a taper.
static void bake_frames(SDL_Renderer *ren, const hf_ship_design *d) {
  if (d->material == HF_MAT_FLESH) return; // a grown hull gets ridges instead
  const float cx = mid_x(d);
  const bool heavy = (d->faction == HF_FACTION_HEGEMONY || d->faction == HF_FACTION_LUDD);
  const int step = heavy ? 3 : 4;
  const float th = heavy ? 2.2f : 1.5f;

  for (int j = 2; j + 2 < d->gh; j += step) {
    const float hw = row_half_px(d, j) - 1.0f;
    if (hw < 3.0f) continue;
    const float y = row_y(d, j);
    hf_fill_rect(ren, (SDL_FRect){cx - hw, y, hw * 2.0f, th}, hf_rgba(10, 12, 18, 165));
    hf_fill_rect(ren, (SDL_FRect){cx - hw, y + th, hw * 2.0f, 1.0f}, hf_rgba(228, 238, 252, 34));
    // The buttress: a short angled strut inboard of each end, which is the
    // difference between a frame and a stripe.
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      hf_line(ren, cx + sgn * hw, y, cx + sgn * hw * 0.86f, y + th + 2.2f, hf_rgba(10, 12, 18, 100));
    }
  }
}

// The deck: a lit band either side of the keel.
//
// Value structure, not decoration. With the bays dark, the belt darker and the
// hull a single mid grey, the eye had nothing to separate the three layers, so
// the ship read as one flat surface with marks on it. Lifting the deck between
// the keel and the bays gives the hull the three tones a top-down ship needs —
// light centre, mid flank, dark edge — and everything else in this file is
// read against them.
static void bake_deck(SDL_Renderer *ren, const hf_ship_design *d) {
  if (d->material == HF_MAT_FLESH) return;
  const SDL_FColor lift = hf_rgba(232, 240, 255, 20);
  for (int j = 0; j < d->gh; j++) {
    if (row_half_px(d, j) < 3.0f) continue;
    row_band(ren, d, j, -0.34f, 0.34f, lift);
  }
}

// Module bays: the same recessed panel repeated down both flanks.
//
// This is the pass that gives a capital its length. One bay is nothing; eight
// of them in a row, stepping with the hull's own curve, is a ship you can
// measure with your eye. They are laid between the frames and stopped short of
// the belt, so the flank reads in three layers — rail, bay, belt — instead of
// as one flat plate with marks on it.
static void bake_bays(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  if (d->material == HF_MAT_FLESH) return;
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor base = hf_faction_color(d->faction);
  const int step = 6;
  const int depth = (d->gh >= 21) ? 3 : 2;

  for (int j = 3; j + depth + 1 < d->gh; j += step) {
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      // Outboard of the keel, inboard of the belt.
      const float fa = sgn * 0.34f, fb = sgn * 0.78f;
      if (row_half_px(d, j) < 4.0f) break;
      hull_patch(ren, d, j, j + depth - 1, fa, fb, hf_shade(base, 0.60f));
      // The frame around the recess: a lit lip on the leading edge, a shadow
      // on the trailing one, and a bolt at each corner.
      const float hw0 = row_half_px(d, j), hw1 = row_half_px(d, j + depth - 1);
      const float y0 = row_y(d, j), y1 = row_y(d, j + depth);
      hf_line(ren, cx + sgn * 0.34f * hw0, y0 + 0.5f, cx + sgn * 0.78f * hw0, y0 + 0.5f, hf_rgba(226, 236, 252, 44));
      hf_line(ren, cx + sgn * 0.34f * hw1, y1, cx + sgn * 0.78f * hw1, y1, hf_rgba(10, 12, 18, 130));
      // Something inside it, different in each bay: a container, a vent stack,
      // a pair of pipes. Deterministic from the art stream, which is seeded
      // per hull, so the ship is the same ship every time it is baked.
      const int inside = hf_rng_int(rng, 0, 2);
      const float bx = cx + sgn * 0.50f * hw0, by = y0 + 1.5f;
      const float bw = (fb - fa) * hw0 * 0.5f;
      if (inside == 0) {
        hf_fill_rect(ren, (SDL_FRect){bx - bw * 0.5f, by, bw, (float)depth * c - 4.0f}, hf_shade(base, 0.92f));
        hf_fill_rect(ren, (SDL_FRect){bx - bw * 0.5f, by, bw, 1.0f}, hf_rgba(230, 238, 252, 40));
      } else if (inside == 1) {
        for (int k = 0; k < 3; k++) {
          hf_fill_rect(ren, (SDL_FRect){bx - bw * 0.5f, by + (float)k * 2.4f, bw, 1.2f}, hf_rgba(14, 16, 24, 150));
        }
      } else {
        hf_fill_rect(ren, (SDL_FRect){bx - bw * 0.5f, by, 1.4f, (float)depth * c - 4.0f}, hf_shade(base, 1.14f));
        hf_fill_rect(ren, (SDL_FRect){bx + bw * 0.5f - 1.4f, by, 1.4f, (float)depth * c - 4.0f},
                     hf_shade(base, 0.84f));
      }
    }
  }
}

// The heavy armour belt, drawn from the belt modules.
//
// Read off the grid rather than off a row range, for the usual reason: the
// picture has to be of the ship the player is shooting at. A run of belt cells
// is painted as *one* band — the face colour is chosen per row, not per cell,
// and the outline is drawn only where the belt stops — because a per-cell
// treatment turns a belt back into a row of plates, which is exactly what it
// is supposed to be instead of.
static void bake_belt(SDL_Renderer *ren, const hf_ship_design *d) {
  const float c = (float)HF_PX_PER_CELL;
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor edge = hf_rgba(6, 8, 14, 190);
  const SDL_FColor lip = hf_rgba(232, 240, 252, 58);

  for (int j = 0; j < d->gh; j++) {
    // One shade per row of belt, so a run of them reads as a single strake.
    const float k = 0.50f + 0.05f * (float)((j / 2) & 1);
    for (int i = 0; i < d->gw; i++) {
      if (cell_kind(d, i, j) != HF_CELL_ARMOR_HEAVY) continue;
      if (!cell_fits(d, i, j)) continue; // the rim is the form pass's job
      const float x = cell_x(d, i), y = row_y(d, j);
      hf_fill_rect(ren, (SDL_FRect){x, y, c, c}, hf_shade(base, k));
      const bool up = cell_kind(d, i, j - 1) != HF_CELL_ARMOR_HEAVY;
      const bool dn = cell_kind(d, i, j + 1) != HF_CELL_ARMOR_HEAVY;
      const bool lf = cell_kind(d, i - 1, j) != HF_CELL_ARMOR_HEAVY;
      const bool rt = cell_kind(d, i + 1, j) != HF_CELL_ARMOR_HEAVY;
      if (up) {
        hf_fill_rect(ren, (SDL_FRect){x, y, c, 1.0f}, lip);
        hf_fill_rect(ren, (SDL_FRect){x, y + 1.0f, c, 1.0f}, edge);
      }
      if (lf) hf_fill_rect(ren, (SDL_FRect){x, y, 1.0f, c}, lip);
      if (dn) hf_fill_rect(ren, (SDL_FRect){x, y + c - 1.0f, c, 1.0f}, edge);
      if (rt) hf_fill_rect(ren, (SDL_FRect){x + c - 1.0f, y, 1.0f, c}, edge);
      // Bolts down the inboard face, which is where a belt is bolted on.
      if (rt || lf) {
        hf_fill_rect(ren, (SDL_FRect){x + c * 0.5f - 1.0f, y + c * 0.5f - 1.0f, 2.0f, 2.0f},
                     hf_rgba(20, 22, 30, 190));
        hf_fill_rect(ren, (SDL_FRect){x + c * 0.5f - 1.0f, y + c * 0.5f - 1.0f, 1.0f, 1.0f},
                     hf_rgba(224, 232, 246, 70));
      }
    }
  }
}

// ── the keel ─────────────────────────────────────────────────────────────────

// The spine, drawn from the spar modules.
//
// The point of the module was that a player can learn to aim at it, and a
// player cannot aim at what they cannot see. This draws the run as one raised
// keel: a lit ridge with a hard shadow to starboard and a joint where each
// cell ends, so it reads as a single girder running the length of the ship
// rather than as a column of identical squares.
//
// Where the reactor, the bridge or the bunkerage interrupt the run the keel is
// drawn over them anyway. They are on the centre line because that is where a
// ship keeps its vitals, and the ridge that carries them is the same ridge —
// so the ship gets the second thing the spine is for: an aiming mark. Follow
// the keel forward and you are looking at the bridge; follow it aft and you
// are looking at the reactor.
static void bake_keel(SDL_Renderer *ren, const hf_ship_design *d) {
  if (d->material == HF_MAT_FLESH) return; // a grown hull gets vertebrae instead
  const float c = (float)HF_PX_PER_CELL;
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor face = hf_shade(base, 1.02f);
  const SDL_FColor dark = hf_rgba(10, 12, 20, 165);
  const int mid = d->gw / 2;

  for (int j = 1; j + 1 < d->gh; j++) {
    const uint8_t k = cell_kind(d, mid, j);
    const bool carries = (k == HF_CELL_SPAR) || (k == HF_CELL_REACTOR) || k == HF_CELL_BRIDGE ||
                         k == HF_CELL_FUEL || k == HF_CELL_SENSOR;
    if (!carries) continue;
    // How wide the girder is on this row: the run of spar cells around the
    // centre line, or one cell where a core module has taken the middle.
    int i0 = mid, i1 = mid;
    while (cell_kind(d, i0 - 1, j) == HF_CELL_SPAR) i0--;
    while (cell_kind(d, i1 + 1, j) == HF_CELL_SPAR) i1++;
    const float x0 = cell_x(d, i0) + (i0 == mid ? c * 0.22f : 1.0f);
    const float x1 = cell_x(d, i1) + c - (i1 == mid ? c * 0.22f : 1.0f);
    const float y = row_y(d, j);
    const float hw = row_half_px(d, j);
    if (x1 - x0 < 1.5f || hw < 2.0f) continue;
    // Shadow to starboard first: in a top-down view that is the only thing
    // that says the ridge stands proud of the deck.
    hf_fill_rect(ren, (SDL_FRect){x0 + 1.0f, y + 1.0f, x1 - x0, c}, dark);
    hf_fill_rect(ren, (SDL_FRect){x0, y, x1 - x0, c}, face);
    hf_fill_rect(ren, (SDL_FRect){x0, y, x1 - x0, 1.0f}, hf_shade(face, 1.30f));
    hf_fill_rect(ren, (SDL_FRect){x0, y + c - 1.0f, x1 - x0, 1.0f}, hf_rgba(8, 10, 16, 150));
    // The joint between segments, and a coupling every third one. The joint
    // is every other cell rather than every cell: a girder with a seam at
    // every metre reads as a cable tie, and the first version of this looked
    // like a caterpillar track running down the ship.
    if (j & 1) hf_fill_rect(ren, (SDL_FRect){x0, y + c - 1.6f, x1 - x0, 1.2f}, hf_rgba(10, 12, 18, 120));
    if ((j % 3) == 0) {
      hf_fill_rect(ren, (SDL_FRect){x0 - 1.0f, y + c * 0.5f - 1.0f, x1 - x0 + 2.0f, 2.0f},
                   hf_shade(base, 0.72f));
    }
  }
}

// The same idea in flesh: a run of vertebrae down the spine of a living hull,
// with the sacs that sit between them. Whatever it is, it is holding the thing
// together along the same line, and it comes apart along it too.
static void bake_vertebrae(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor bone = hf_rgb(206, 200, 188);
  const SDL_FColor dark = hf_rgba(24, 12, 20, 170);
  const SDL_FColor glow = hf_faction_accent(d->faction);
  const int mid = d->gw / 2;

  for (int j = 1; j + 1 < d->gh; j++) {
    const uint8_t k = cell_kind(d, mid, j);
    if (k != HF_CELL_SPAR && k != HF_CELL_REACTOR && k != HF_CELL_BRIDGE && k != HF_CELL_FUEL) continue;
    const float y = row_y(d, j) + c * 0.5f;
    const float r = c * 0.42f;
    hf_blob(ren, cx, y + 1.0f, r * 1.2f, dark, hf_rgba(0, 0, 0, 0), 10);
    hf_blob(ren, cx, y, r, bone, hf_shade(bone, 0.7f), 10);
    hf_blob(ren, cx - 0.5f, y - 0.5f, r * 0.45f, hf_rgba(244, 240, 230, 190), hf_rgba(0, 0, 0, 0), 8);
    // The sac between two vertebrae, which is what a player will shoot to open
    // the spine up: the same cells, lit from inside.
    if ((j % 2) == 0) {
      hf_blob(ren, cx + hf_rng_range(rng, -1.0f, 1.0f), y + c * 0.5f, c * 0.26f, hf_with_alpha(glow, 0.55f),
              hf_rgba(0, 0, 0, 0), 8);
    }
  }
}

// ── the bow ──────────────────────────────────────────────────────────────────

// The prow, per faction.
//
// Almost all of the bow's job is done before anything is drawn on it: the
// profile decides whether the ship arrives as a point, a face or a beak, and
// the flat cap that goes with a face is what makes the difference visible at
// all. What is left is the layer of architecture on top — the strakes across
// the face, the thing the ship points at people — and it is the single most
// identifying part of a hull, because it is the part the player is looking at
// while it closes on them.
static void bake_prow(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor accent = hf_faction_accent(d->faction);
  const SDL_FColor dark = hf_rgba(8, 10, 16, 175);
  const SDL_FColor lit = hf_rgba(232, 240, 252, 60);
  const bool flesh = d->material == HF_MAT_FLESH;
  const int jmax = 2 + d->gh / 5;

  if (flesh) {
    // Mandibles and a maw: the end that eats. Drawn as plates rather than as
    // machinery, because nothing on this hull was welded.
    const float hw0 = row_half_px(d, 0);
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      const float y0 = row_y(d, 0) + c * 0.4f;
      const SDL_FPoint jaw[4] = {{cx + sgn * hw0 * 0.25f, y0},
                                 {cx + sgn * hw0 * 0.95f, y0 + c * 0.9f},
                                 {cx + sgn * hw0 * 0.75f, y0 + c * 2.6f},
                                 {cx + sgn * hw0 * 0.20f, y0 + c * 2.0f}};
      hf_poly_flat(ren, jaw, 4, side ? hf_rgb(150, 96, 104) : hf_rgb(196, 138, 142));
      hf_line(ren, jaw[0].x, jaw[0].y, jaw[1].x, jaw[1].y, hf_rgba(240, 220, 220, 90));
    }
    hf_blob(ren, cx, row_y(d, 1) + c * 0.6f, c * 0.75f, hf_rgba(60, 16, 26, 200), hf_rgba(60, 16, 26, 0), 12);
    hf_blob(ren, cx, row_y(d, 1) + c * 0.6f, c * 0.34f, hf_with_alpha(accent, 0.85f), hf_rgba(0, 0, 0, 0), 10);
    return;
  }

  // Strakes across the prow, on every built hull, at fractions of the local
  // beam so they follow the curve in towards the point rather than marching
  // across it. This is the armoured prow: the first thing a gun sees.
  for (int j = 0; j < jmax && j + 1 < d->gh; j++) {
    const float hw = row_half_px(d, j);
    if (hw < 1.5f) continue;
    const float y = row_y(d, j) + c * 0.5f;
    hf_line(ren, cx - hw * 0.92f, y, cx + hw * 0.92f, y, dark);
    hf_line(ren, cx - hw * 0.92f, y + 1.0f, cx + hw * 0.92f, y + 1.0f, lit);
  }

  switch ((hf_faction)d->faction) {
    case HF_FACTION_HEGEMONY: {
      // A layered beak: three chevrons nested in towards the point, with a
      // trench down the middle of them. The wedge is the whole idea of the
      // faction, so the bow is where it is stated hardest.
      for (int k = 0; k < 3; k++) {
        const int j = 1 + k * 2;
        if (j + 1 >= d->gh) break;
        const float hw = row_half_px(d, j) * (0.94f - 0.16f * (float)k);
        const float y = row_y(d, j) + c * 0.5f;
        // Two pixels of shadow with a lit edge above it: a course of armour,
        // not a drawn line. A one-pixel line on a hull this size disappears
        // into the plating at any zoom the game is actually played at.
        hf_line(ren, cx - hw, y, cx, y - c * 0.9f, dark);
        hf_line(ren, cx - hw, y + 1.0f, cx, y - c * 0.9f + 1.0f, dark);
        hf_line(ren, cx + hw, y, cx, y - c * 0.9f, dark);
        hf_line(ren, cx - hw, y + 2.0f, cx, y - c * 0.9f + 2.0f, lit);
      }
      // The trench, and the catapult rails either side of it.
      const int j0 = 1, j1 = jmax;
      for (int j = j0; j <= j1; j++) {
        if (j >= d->gh) break;
        const float y = row_y(d, j);
        hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, y, 2.0f, c}, hf_rgba(12, 14, 20, 140));
      }
      for (int side = 0; side < 2; side++) {
        const float sgn = side ? -1.0f : 1.0f;
        for (int j = j0; j <= j1 && j < d->gh; j++) {
          const float x = cx + sgn * row_half_px(d, j) * 0.45f;
          hf_fill_rect(ren, (SDL_FRect){x - 0.5f, row_y(d, j), 1.0f, c}, hf_rgba(20, 24, 34, 150));
          hf_fill_rect(ren, (SDL_FRect){x - 0.5f, row_y(d, j), 1.0f, 1.0f}, hf_rgba(226, 236, 252, 70));
        }
      }
      // The face itself: one plate across the flat of the bow, because the
      // whole reason for building a bow this shape is to have somewhere to put
      // armour.
      const float nc = end_cap_px(d, 0);
      const float y = (float)HF_SPRITE_MARGIN - 3.0f;
      hf_fill_rect(ren, (SDL_FRect){cx - nc, y + 1.0f, nc * 2.0f, 2.0f}, hf_shade(base, 1.38f));
      hf_fill_rect(ren, (SDL_FRect){cx - nc, y + 3.0f, nc * 2.0f, 1.0f}, dark);
      break;
    }
    case HF_FACTION_LUDD: {
      // A beak with a figurehead: the block under it is the ram, the thing on
      // top of it is the reason the ship exists.
      const float hw = row_half_px(d, 1);
      const float y = row_y(d, 1);
      hf_fill_rect(ren, (SDL_FRect){cx - hw * 0.55f, y - c * 0.6f, hw * 1.1f, c * 1.5f}, hf_shade(base, 1.30f));
      hf_fill_rect(ren, (SDL_FRect){cx - hw * 0.55f, y - c * 0.6f, hw * 1.1f, 1.2f}, lit);
      hf_fill_rect(ren, (SDL_FRect){cx - hw * 0.30f, y - c * 1.1f, hw * 0.6f, c * 0.6f}, hf_shade(base, 1.55f));
      hf_fill_rect(ren, (SDL_FRect){cx - hw * 0.14f, y - c * 1.35f, hw * 0.28f, c * 0.3f}, hf_with_alpha(accent, 0.9f));
      break;
    }
    case HF_FACTION_PIRATE: {
      // A welded ram: a blade of scavenged plate over the front, held on by
      // welds that do not line up, with a spike where a proper ship would have
      // a sensor mast.
      const float hw = row_half_px(d, 0);
      const float y = row_y(d, 0) + c * 0.4f;
      const SDL_FPoint blade[3] = {{cx - hw * 0.85f, y}, {cx + hw * 0.85f, y}, {cx, y + c * 1.9f}};
      hf_poly_flat(ren, blade, 3, hf_shade(base, 1.10f));
      hf_line(ren, blade[0].x, blade[0].y, blade[2].x, blade[2].y, hf_rgba(240, 240, 230, 90));
      bead_line(ren, blade[1].x, blade[1].y, blade[2].x, blade[2].y, 3.0f, 1.0f, hf_rgba(236, 226, 200, 110));
      hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, y - c * 0.9f, 2.0f, c * 1.2f}, hf_rgb(150, 146, 138));
      break;
    }
    case HF_FACTION_TRI: {
      // A lance: the muzzle of the axial mount, and the rails it runs on. The
      // ship is a rifle, so the bow is the part that matters.
      const float y = row_y(d, 1) + c * 0.5f;
      const float hw = row_half_px(d, 1);
      hf_blob(ren, cx, y, hw * 0.85f, hf_rgb(30, 34, 46), hf_rgba(0, 0, 0, 0), 14);
      hf_blob(ren, cx, y, hw * 0.42f, hf_with_alpha(accent, 0.9f), hf_rgba(0, 0, 0, 0), 12);
      for (int side = 0; side < 2; side++) {
        const float sgn = side ? -1.0f : 1.0f;
        for (int j = 1; j < jmax + 2 && j < d->gh; j++) {
          const float x = cx + sgn * row_half_px(d, j) * 0.62f;
          hf_fill_rect(ren, (SDL_FRect){x - 0.5f, row_y(d, j), 1.0f, c}, hf_rgba(40, 46, 60, 170));
        }
      }
      break;
    }
    case HF_FACTION_REMNANT: {
      // Grafted plates: bone over metal, converging on the point with the
      // seams showing where the two met.
      for (int side = 0; side < 2; side++) {
        const float sgn = side ? -1.0f : 1.0f;
        for (int j = 0; j < jmax && j + 1 < d->gh; j++) {
          const float hw = row_half_px(d, j);
          const float y = row_y(d, j);
          const SDL_FPoint plate[4] = {{cx + sgn * hw * 0.10f, y},
                                       {cx + sgn * hw * 0.94f, y},
                                       {cx + sgn * hw * 0.80f, y + c},
                                       {cx + sgn * hw * 0.16f, y + c}};
          hf_poly_flat(ren, plate, 4, side ? hf_rgb(96, 112, 106) : hf_rgb(150, 164, 156));
        }
      }
      hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, row_y(d, 0), 2.0f, (float)jmax * c}, hf_rgba(20, 26, 26, 150));
      break;
    }
    default: break;
  }
  (void)rng;
}

// ── wings ────────────────────────────────────────────────────────────────────

// Draws each wing as its own plate over the hull. The width curve already
// contains the wings, so without this they are only a bulge with a hard seam
// where the profile bends; as separate surfaces they read as wings.
static void bake_wings(SDL_Renderer *ren, const hf_ship_design *d) {
  if (!d->has_wings) return;

  const float cx = mid_x(d);
  const float c = (float)HF_PX_PER_CELL;
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor plate = hf_shade(base, 0.78f);
  const SDL_FColor deep = hf_shade(base, 0.52f);
  const SDL_FColor edge = hf_rgba(232, 240, 252, 92);
  const SDL_FColor spar = hf_rgba(16, 18, 26, 170);
  const bool outrigger = d->archetype == HF_HULL_OUTRIGGER;
  const bool nacelle = outrigger || d->faction == HF_FACTION_TRI;
  // The widest row of the plates, which is where a pod or a nacelle goes: at
  // the end of the structure, where an engine can push on it.
  int j_wide = 0;
  float w_wide = 0.0f;
  for (int j = 0; j < d->gh; j++) {
    const float w = d->halfw[j] - d->halfw_base[j];
    if (w > w_wide) {
      w_wide = w;
      j_wide = j;
    }
  }

  for (int side = 0; side < 2; side++) {
    const float sgn = side ? -1.0f : 1.0f;
    bool running = false;

    for (int j = 0; j + 1 < d->gh; j++) {
      // Only where the plate genuinely stands proud of the bare hull.
      const bool proud = d->halfw[j] - d->halfw_base[j] > 0.20f && d->halfw[j + 1] - d->halfw_base[j + 1] > 0.20f;
      if (!proud) {
        running = false;
        continue;
      }

      const float y0 = row_y(d, j) + c * 0.5f;
      const float y1 = row_y(d, j + 1) + c * 0.5f;
      const float o0 = cx + sgn * d->halfw[j] * c;
      const float o1 = cx + sgn * d->halfw[j + 1] * c;
      const float i0 = cx + sgn * d->halfw_base[j] * c;
      const float i1 = cx + sgn * d->halfw_base[j + 1] * c;

      // One convex quad per row pair: always fills correctly, and shades row
      // by row the way a real wing catches light along its length. An
      // outrigger's pod does not start where the hull ends: the inboard third
      // of the band is the strut that holds it off, drawn dark so the pod and
      // the hull read as two bodies rather than as one wide wing.
      const float ia = outrigger ? 0.34f : 0.0f;
      const SDL_FPoint quad[4] = {{i0 + (o0 - i0) * ia, y0}, {o0, y0}, {o1, y1}, {i1 + (o1 - i1) * ia, y1}};
      hf_lit_poly(ren, quad, 4, plate, -0.55f, -0.83f);
      if (outrigger && running) hf_line(ren, i0, y0, i0 + (o0 - i0) * ia, y0, spar);
      hf_line(ren, o0, y0, o1, y1, edge);

      // The spar: a dark line where the plate meets the hull, drawn on the
      // row the wing starts, plus a rib every other row so the plate is not a
      // featureless triangle. A pod gets its rib further out, which is what
      // makes it read as a machined housing rather than as a slab.
      if (!running) hf_line(ren, i0, y0, o0, y0, spar);
      if ((j & 1) == 0) {
        const float fx = outrigger ? 0.66f : 0.30f;
        hf_line(ren, i0 + (o0 - i0) * fx, y0, i1 + (o1 - i1) * fx, y1, deep);
      }
      // A tip light at the outboard edge, which is what makes a wing read as
      // a wing at the zoom the game runs at.
      if ((j % 3) == 1) {
        hf_fill_rect(ren, (SDL_FRect){o0 - 1.5f, y0 - 1.0f, 2.0f, 2.0f},
                     side ? hf_rgb(255, 96, 88) : hf_rgb(120, 255, 150));
      }
      running = true;
    }

    // The nacelle: a flared thruster housing at the end of the structure, with
    // a dark intake forward and a bell aft. Star Wars is the source for this
    // shape and it is the most useful single thing taken from it — a hull with
    // engines built onto it looks like a ship, where a hull with a glow at the
    // back looks like a diagram of one.
    if (nacelle && w_wide > 0.8f) {
      const float pod_h = c * (outrigger ? 2.6f : 2.0f);
      const float pod_w = fminf(c * 1.30f, w_wide * c * 0.60f);
      if (pod_w > 2.5f) {
        const float o = cx + sgn * d->halfw[j_wide] * c;
        const float px = o - sgn * (pod_w + 0.5f);
        const float py = row_y(d, j_wide) + c * 0.5f - pod_h * 0.5f;
        raise_block(ren, (SDL_FRect){px, py, pod_w, pod_h}, hf_shade(base, 1.16f), 1.2f);
        for (int k = 1; k < 3; k++) {
          hf_fill_rect(ren, (SDL_FRect){px, py + pod_h * (float)k / 3.0f, pod_w, 1.0f}, deep);
        }
        hf_fill_rect(ren, (SDL_FRect){px + pod_w * 0.15f, py - 1.4f, pod_w * 0.70f, 1.6f}, hf_rgb(26, 30, 40));
        hf_fill_rect(ren, (SDL_FRect){px + pod_w * 0.08f, py + pod_h, pod_w * 0.84f, 2.4f}, hf_rgb(46, 50, 62));
        hf_fill_rect(ren, (SDL_FRect){px + pod_w * 0.22f, py + pod_h + 0.8f, pod_w * 0.56f, 1.4f},
                     hf_with_alpha(hf_faction_accent(d->faction), 0.9f));
      }
    }
  }
}

// ── architecture ─────────────────────────────────────────────────────────────

// Architecture, drawn over the hull.
//
// Everything here is a raised shape: a body drawn lighter than the deck, with
// a hard dark edge on the side away from the light. In a top-down view that
// offset shadow is the only cue that something stands proud of the hull, and
// it is enough — the eye reads a tower as a tower.
static void bake_archetype(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  if (d->archetype == HF_HULL_MONO) return;

  const float cx = mid_x(d);
  const float cell = (float)HF_PX_PER_CELL;
  const float y0 = (float)HF_SPRITE_MARGIN;
  const float body_h = (float)d->gh * cell;
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor lit = hf_shade(base, 1.22f);
  const SDL_FColor accent = hf_faction_accent(d->faction);

  switch (d->archetype) {
    case HF_HULL_TOWER: {
      // The command superstructure: a citadel rather than a box.
      //
      // This is the Star Wars half of the language — the ship needs a place
      // where the people are, and it has to be visible from above as a thing
      // standing on the hull. The first version was a two-cell block with a
      // smaller one on top, and on a capital it disappeared into the deck: a
      // tower is only a tower if it is wide enough to cast its own shadow and
      // stepped enough that the eye reads three storeys rather than a stripe.
      const float w = cell * (d->gw >= 11 ? 3.0f : 2.2f);
      const float ty = y0 + body_h * 0.28f;
      const float th = body_h * 0.48f;
      // The deck it stands on: a wider plinth, so the structure is bedded into
      // the hull rather than resting on it.
      raise_block(ren, (SDL_FRect){cx - w * 0.72f, ty - 1.5f, w * 1.44f, th + 3.0f}, hf_shade(base, 0.88f), 1.0f);
      raise_block(ren, (SDL_FRect){cx - w * 0.5f, ty, w, th}, lit, 2.0f);
      // A second storey, stepped aft and narrower, and a third on top of that.
      const float w2 = w * 0.62f;
      raise_block(ren, (SDL_FRect){cx - w2 * 0.5f, ty + th * 0.08f, w2, th * 0.50f}, hf_shade(base, 1.34f), 1.5f);
      const float w3 = w * 0.30f;
      raise_block(ren, (SDL_FRect){cx - w3 * 0.5f, ty + th * 0.30f, w3, th * 0.26f}, hf_shade(base, 1.50f), 1.0f);
      // Windows on the long faces, because a tower with no lights is a box.
      for (int k = 0; k < 5; k++) {
        const float wy = ty + 3.0f + (float)k * (th - 6.0f) / 4.0f;
        hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f + 2.0f, wy, w - 4.0f, 1.0f},
                     hf_with_alpha(accent, 0.62f));
      }
      // A mast on top with a lamp, which is the thing the eye picks up first,
      // and a pair of sensor wings either side of the second storey.
      hf_fill_rect(ren, (SDL_FRect){cx - 0.5f, ty - 5.0f, 1.0f, 5.0f}, hf_rgb(58, 62, 74));
      hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, ty - 6.5f, 2.0f, 2.0f}, hf_rgb(255, 214, 150));
      for (int side = 0; side < 2; side++) {
        const float sgn = side ? -1.0f : 1.0f;
        hf_fill_rect(ren, (SDL_FRect){cx + sgn * w * 0.5f - (sgn > 0 ? 0.0f : 3.0f), ty + th * 0.22f, 3.0f, 4.0f},
                     hf_shade(base, 1.06f));
      }
      break;
    }
    case HF_HULL_SPINE: {
      // A ridge the length of the hull, tapering at both ends.
      const float w = cell * 0.9f;
      for (int j = 0; j < d->gh; j++) {
        const float f = (float)j / (float)(d->gh - 1);
        const float taper = sinf(3.14159265f * (0.15f + 0.85f * f));
        const float hw = w * (0.35f + 0.65f * taper);
        const float y = y0 + (float)j * cell;
        hf_fill_rect(ren, (SDL_FRect){cx - hw + 1.0f, y + 1.0f, hw * 2.0f, cell}, hf_rgba(18, 20, 28, 170));
        hf_fill_rect(ren, (SDL_FRect){cx - hw, y, hw * 2.0f, cell}, lit);
        if ((j & 1) == 0) hf_fill_rect(ren, (SDL_FRect){cx - hw, y, hw * 2.0f, 1.0f}, hf_shade(lit, 1.25f));
      }
      hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, y0 + body_h * 0.1f, 2.0f, body_h * 0.8f}, hf_shade(accent, 0.85f));
      break;
    }
    case HF_HULL_OUTRIGGER: {
      // Pods on struts. They overlap the hull rather than floating free, so
      // the whole thing stays inside the sprite and reads as one machine.
      for (int side = 0; side < 2; side++) {
        const float sgn = side ? -1.0f : 1.0f;
        const float py = y0 + body_h * 0.42f;
        const float ph = body_h * 0.34f;
        // The strut, with its own shadow so the pod is visibly held off.
        hf_fill_rect(ren, (SDL_FRect){cx + sgn * cell * 1.2f - (sgn > 0 ? 0.0f : cell * 2.6f), py + ph * 0.34f,
                                      cell * 2.6f, cell * 0.5f},
                     hf_shade(base, 0.72f));
        hf_fill_rect(ren, (SDL_FRect){cx + sgn * cell * 1.2f - (sgn > 0 ? 0.0f : cell * 2.6f), py + ph * 0.34f,
                                      cell * 2.6f, 1.0f},
                     hf_shade(base, 1.05f));
        // The pod, with the same lit/shadow treatment as the hull.
        const float pw = cell * 1.7f;
        const float px = cx + sgn * (cell * 3.4f) - pw * 0.5f;
        raise_block(ren, (SDL_FRect){px, py, pw, ph}, hf_shade(base, 1.10f), 1.5f);
        // Ribs across the pod and a nozzle at the back, so the pod does
        // something rather than only being somewhere.
        for (int k = 1; k < 4; k++) {
          hf_fill_rect(ren, (SDL_FRect){px, py + ph * (float)k / 4.0f, pw, 1.0f}, hf_rgba(16, 18, 26, 110));
        }
        hf_fill_rect(ren, (SDL_FRect){px + 1.0f, py + ph - 3.0f, pw - 2.0f, 3.0f}, hf_rgb(42, 46, 58));
        hf_fill_rect(ren, (SDL_FRect){px + 2.0f, py + ph - 2.0f, pw - 4.0f, 1.5f}, hf_shade(accent, 0.9f));
      }
      break;
    }
    case HF_HULL_RAM: {
      // Armour bands across the reinforced prow.
      const float ny = y0;
      const float nh = body_h * 0.26f;
      for (int k = 0; k < 4; k++) {
        const float by = ny + 2.0f + (float)k * (nh - 4.0f) / 3.0f;
        const float half = d->halfw[(int)((float)k * 0.6f)] * cell;
        hf_fill_rect(ren, (SDL_FRect){cx - half, by, half * 2.0f, 2.0f}, hf_rgba(22, 24, 32, 150));
        hf_fill_rect(ren, (SDL_FRect){cx - half, by + 2.0f, half * 2.0f, 1.0f}, hf_rgba(226, 232, 244, 45));
      }
      // A hard nose cap: the thing it hits with.
      hf_fill_rect(ren, (SDL_FRect){cx - cell * 0.9f, ny, cell * 1.8f, 3.0f}, hf_shade(base, 1.45f));
      hf_fill_rect(ren, (SDL_FRect){cx - cell * 0.9f, ny + 3.0f, cell * 1.8f, 2.0f}, hf_shade(base, 0.7f));
      break;
    }
    case HF_HULL_SEGMENTED: {
      // The grown counterpart to the tower: nothing stands on the hull, the
      // hull itself is in pieces that overlap, the way an abdomen is.
      const float w = cell * (float)d->gw;
      const int segs = d->gh >= 10 ? 4 : 3;
      for (int s = 1; s < segs; s++) {
        const float y = y0 + body_h * (float)s / (float)segs;
        // A dark seam with a lit lip behind it, so a join reads as one plate
        // ending and the next beginning rather than as a stripe.
        hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f, y - 1.0f, w, 2.0f}, hf_shade(base, 0.5f));
        hf_fill_rect(ren, (SDL_FRect){cx - w * 0.40f, y + 1.0f, w * 0.80f, 1.5f}, hf_shade(lit, 1.15f));
      }
      // A ganglion on each segment, down the spine, because that is where the
      // eye goes on a divided body.
      for (int s = 0; s < segs; s++) {
        const float y = y0 + body_h * ((float)s + 0.5f) / (float)segs;
        raise_block(ren, (SDL_FRect){cx - cell * 0.7f, y - cell * 0.35f, cell * 1.4f, cell * 0.7f},
                    hf_shade(base, 1.28f), 1.5f);
      }
      break;
    }
    case HF_HULL_SAC: {
      // Swollen where it carries its spores, taut over the swelling, and lit
      // from inside. The light is the point: it is the one thing a hull can do
      // that says there is nobody aboard.
      const float w = cell * (float)d->gw * 0.54f;
      const float h = body_h * 0.52f;
      const float cys = y0 + body_h * 0.46f;
      raise_block(ren, (SDL_FRect){cx - w, cys - h * 0.5f, w * 2.0f, h}, hf_shade(lit, 1.06f), 2.5f);
      for (int k = 0; k < 2; k++) {
        const float rx = w * (0.32f + 0.36f * (float)k);
        hf_fill_rect(ren, (SDL_FRect){cx - rx, cys - h * 0.44f, 1.0f, h * 0.88f}, hf_shade(base, 0.62f));
        hf_fill_rect(ren, (SDL_FRect){cx + rx, cys - h * 0.44f, 1.0f, h * 0.88f}, hf_shade(base, 0.62f));
      }
      hf_fill_rect(ren, (SDL_FRect){cx - w * 0.28f, cys - h * 0.20f, w * 0.56f, h * 0.40f},
                   hf_with_alpha(accent, 0.5f));
      break;
    }
    case HF_HULL_DECK: {
      // A flight deck: a darker flat panel down the middle with a marked
      // runway, which is the one archetype that is a hole rather than a bump.
      const float w = cell * 2.4f;
      const float dy = y0 + body_h * 0.34f;
      const float dh = body_h * 0.40f;
      hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f, dy, w, dh}, hf_shade(base, 0.66f));
      hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f, dy, w, 1.0f}, hf_rgba(12, 14, 20, 190));
      hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f, dy - 1.0f, 1.0f, dh + 1.0f}, hf_rgba(12, 14, 20, 150));
      hf_fill_rect(ren, (SDL_FRect){cx + w * 0.5f, dy - 1.0f, 1.0f, dh + 1.0f}, hf_rgba(12, 14, 20, 150));
      // Runway markings: dashes down the centre and a threshold at each end.
      for (float my = dy + 4.0f; my < dy + dh - 4.0f; my += 7.0f) {
        hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, my, 2.0f, 4.0f}, hf_rgba(226, 232, 244, 120));
      }
      hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f + 2.0f, dy + 1.5f, w - 4.0f, 1.5f}, hf_with_alpha(accent, 0.75f));
      hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f + 2.0f, dy + dh - 3.0f, w - 4.0f, 1.5f},
                   hf_with_alpha(accent, 0.75f));
      break;
    }
    default:
      break;
  }
  (void)rng;
}

// ── the named hulls' marks ───────────────────────────────────────────────────
//
// One pass per mark, and each is the ship's signature rather than its
// decoration: the thing a player who has met the ship once will recognise from
// the far side of the screen. The silhouette says "a cruiser", the mark says
// "the Iron Vow".

static void mark_battery(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor steel = hf_shade(base, 1.30f);
  const SDL_FColor dark = hf_shade(base, 0.55f);
  const SDL_FColor accent = hf_faction_accent(d->faction);

  // A sponson strip first: a darker run along each flank for the gun houses to
  // sit on. Without it the turrets float on the plating and read as specks.
  for (int side = 0; side < 2; side++) {
    const float sgn = side ? -1.0f : 1.0f;
    for (int j = 1; j + 3 < d->gh; j++) {
      const float x = mid_x(d) + sgn * (row_half_px(d, j) - c * 1.1f);
      hf_fill_rect(ren, (SDL_FRect){x - c * 0.5f, row_y(d, j), c * 0.5f, c}, hf_shade(base, 0.74f));
    }
  }
  // Gun houses down both flanks, one every other row, alternating sides so the
  // ship looks armed rather than merely studded. The mounts that actually fire
  // are the weapon modules and are drawn by the module pass; these are the
  // secondary battery, and they are the reason a line cruiser reads as a line.
  for (int j = 2; j + 2 < d->gh; j += 2) {
    for (int side = 0; side < 2; side++) {
      if (((j / 2 + side) & 1) == 0) continue;
      int first = 0, last = 0;
      if (!row_span(d, j, &first, &last)) continue;
      const int i = side ? first : last;
      const float x = cell_x(d, i) + c * 0.5f;
      const float y = row_y(d, j) + c * 0.5f;
      const float sgn = side ? -1.0f : 1.0f;

      // Barbette ring, then the house, then the barrel pointing outboard.
      hf_blob(ren, x, y, c * 0.60f, dark, hf_rgba(0, 0, 0, 0), 10);
      raise_block(ren, (SDL_FRect){x - c * 0.36f, y - c * 0.32f, c * 0.72f, c * 0.64f}, steel, 1.0f);
      hf_blob(ren, x - 0.6f, y - 0.6f, c * 0.20f, hf_shade(steel, 1.35f), hf_shade(steel, 1.1f), 8);
      const float bx = x + sgn * c * 0.34f;
      hf_fill_rect(ren, (SDL_FRect){sgn > 0 ? bx : bx - c * 0.46f, y - 1.0f, c * 0.46f, 2.0f}, hf_rgb(126, 132, 148));
      hf_fill_rect(ren, (SDL_FRect){sgn > 0 ? bx : bx - c * 0.48f, y - 2.0f, c * 0.48f, 1.0f}, hf_rgb(212, 218,
                  232));
      // A rank light on the house, in the fleet's own colour: nine of these
      // down a flank is what makes the battery read as a battery at range.
      hf_fill_rect(ren, (SDL_FRect){x - 0.5f, y + c * 0.26f, 1.5f, 1.5f}, hf_with_alpha(accent, 0.85f));
    }
  }
  (void)rng;

  // A rangefinder tower near the bow, where the tower archetype is not: the
  // two are both raised blocks and stacking them was a mess.
  const int rj = 1 + d->gh / 10;
  const float ty = row_y(d, rj);
  raise_block(ren, (SDL_FRect){mid_x(d) - c * 0.5f, ty, c, c * 1.2f}, hf_shade(base, 1.45f), 1.5f);
  hf_fill_rect(ren, (SDL_FRect){mid_x(d) - c * 0.3f, ty + 2.0f, c * 0.6f, 1.5f}, hf_with_alpha(accent, 0.8f));
}

static void mark_spinal(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor dark = hf_rgba(14, 16, 24, 175);
  const SDL_FColor accent = hf_faction_accent(d->faction);

  // The channel: a raised two-cell band down the centre, running from the bow
  // to just short of the engines. Wider hulls get a wider channel, because a
  // spinal mount is the ship.
  const float w = c * (d->gw >= 11 ? 1.4f : 1.0f);
  for (int j = 1; j < d->gh - 2; j++) {
    const float y = row_y(d, j);
    const float hw = w * (0.55f + 0.45f * sinf(3.14159265f * (float)j / (float)(d->gh - 1)));
    hf_fill_rect(ren, (SDL_FRect){cx - hw - 1.0f, y, hw * 2.0f + 2.0f, c}, dark);
    hf_fill_rect(ren, (SDL_FRect){cx - hw, y, hw * 2.0f, c}, hf_shade(base, 1.18f));
    if ((j & 3) == 0) {
      // A coil ring: a dark band with a bright leading edge, so the barrel
      // reads as charged rather than as a pipe.
      hf_fill_rect(ren, (SDL_FRect){cx - hw - 1.0f, y + c * 0.35f, hw * 2.0f + 2.0f, 2.0f}, hf_rgba(10, 12, 18, 200));
      hf_fill_rect(ren, (SDL_FRect){cx - hw - 1.0f, y + c * 0.35f + 2.0f, hw * 2.0f + 2.0f, 1.0f},
                   hf_with_alpha(accent, 0.65f));
    }
  }
  // The muzzle: the first row wide enough to hold it.
  for (int j = 0; j < d->gh / 3; j++) {
    if (d->halfw[j] * c < w + 3.0f) continue;
    const float y = row_y(d, j) + c * 0.5f;
    hf_blob(ren, cx, y, w * 1.15f, hf_rgb(30, 34, 44), hf_rgba(0, 0, 0, 0), 12);
    hf_blob(ren, cx, y, w * 0.62f, hf_with_alpha(accent, 0.95f), hf_rgba(0, 0, 0, 0), 10);
    break;
  }
  // Two conduits from the reactor forward, which is how the eye is told where
  // the power comes from.
  for (int side = 0; side < 2; side++) {
    const float sgn = side ? -1.0f : 1.0f;
    for (int j = 2; j < d->gh - 3; j++) {
      const float x = cx + sgn * (w + 1.5f);
      if (!hull_x_solid(d, j, x)) continue;
      hf_fill_rect(ren, (SDL_FRect){x, row_y(d, j), 1.0f, c}, hf_rgba(12, 14, 20, 120));
    }
  }
  (void)rng;
}

static void mark_hangar(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor accent = hf_faction_accent(d->faction);
  const SDL_FColor deck = hf_shade(base, 0.52f);

  const int j0 = 2 + d->gh / 12;
  const int j1 = d->gh - 3 - d->gh / 12;
  float w = c * 2.6f;
  if (w > row_half_px(d, d->gh / 2) * 1.4f) w = row_half_px(d, d->gh / 2) * 1.4f;
  if (w < c * 1.4f) w = c * 1.4f;

  const float dy = row_y(d, j0);
  const float dh = row_y(d, j1) - dy + c;
  hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f, dy, w, dh}, deck);
  hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f - 1.0f, dy - 1.0f, w + 2.0f, 1.0f}, hf_rgba(10, 12, 18, 190));
  hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f - 1.0f, dy, 1.0f, dh}, hf_rgba(10, 12, 18, 150));
  hf_fill_rect(ren, (SDL_FRect){cx + w * 0.5f, dy, 1.0f, dh}, hf_rgba(10, 12, 18, 150));

  // Centreline dashes, the threshold chevrons at both ends, and a solid line
  // down each deck edge. Three markings, because one reads as a stripe.
  for (float my = dy + 6.0f; my < dy + dh - 6.0f; my += 8.0f) {
    hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, my, 2.0f, 4.0f}, hf_rgba(226, 232, 244, 135));
  }
  for (int k = 0; k < 3; k++) {
    const float y = dy + 2.0f + (float)k * 3.0f;
    const float half = (w * 0.5f - 2.0f) * (1.0f - (float)k * 0.30f);
    hf_fill_rect(ren, (SDL_FRect){cx - half, y, half * 2.0f, 1.0f}, hf_with_alpha(accent, 0.8f));
    const float y2 = dy + dh - 3.0f - (float)k * 3.0f;
    hf_fill_rect(ren, (SDL_FRect){cx - half, y2, half * 2.0f, 1.0f}, hf_with_alpha(accent, 0.8f));
  }
  // Deck-edge lights, every other row, red to port and green to starboard.
  for (int j = j0; j <= j1; j += 2) {
    const float y = row_y(d, j) + c * 0.5f;
    hf_fill_rect(ren, (SDL_FRect){cx - w * 0.5f + 0.5f, y, 2.0f, 1.0f}, hf_rgb(255, 108, 96));
    hf_fill_rect(ren, (SDL_FRect){cx + w * 0.5f - 2.5f, y, 2.0f, 1.0f}, hf_rgb(126, 255, 156));
  }
  // Lift doors on the flanks: two dark squares with a lit rim, which is where
  // the eye reads "this thing carries aircraft".
  for (int side = 0; side < 2; side++) {
    for (int k = 0; k < 2; k++) {
      const int j = j0 + 2 + (j1 - j0 - 4) * (k + 1) / 3;
      int first = 0, last = 0;
      if (!row_span(d, j, &first, &last)) continue;
      const float x = side ? cell_x(d, first) + 1.0f : cell_x(d, last) + c - 5.0f;
      if (fabsf(x - cx) < w * 0.5f + 2.0f) continue;
      hf_fill_rect(ren, (SDL_FRect){x, row_y(d, j), 4.0f, 4.0f}, hf_rgb(24, 26, 34));
      hf_rect_outline(ren, (SDL_FRect){x, row_y(d, j), 4.0f, 4.0f}, 1.0f, hf_with_alpha(accent, 0.7f));
    }
  }
  (void)rng;
}

static void mark_gothic(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor rib = hf_shade(base, 1.16f);
  const SDL_FColor dark = hf_rgba(12, 14, 20, 190);
  const SDL_FColor accent = hf_faction_accent(d->faction);

  // Transverse buttresses, every third row, spanning the local beam. The hull
  // is already wide here, so they read as the ribs of a building rather than
  // as panel lines.
  for (int j = 3; j + 1 < d->gh; j += 3) {
    const float half = row_half_px(d, j);
    const float y = row_y(d, j);
    hf_fill_rect(ren, (SDL_FRect){cx - half, y, half * 2.0f, 3.0f}, dark);
    hf_fill_rect(ren, (SDL_FRect){cx - half, y + 3.0f, half * 2.0f, 1.5f}, hf_rgba(232, 238, 250, 62));
    // Flying buttresses: a short angled strut inboard of each end.
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      hf_line(ren, cx + sgn * half * 0.72f, y + 1.0f, cx + sgn * half * 0.92f, y + 4.0f, hf_shade(rib, 0.8f));
    }
  }
  // Spires along the spine, between the ribs: two rows of pinnacles, which is
  // the silhouette every cathedral in this genre is remembered for.
  for (int j = 4; j + 3 < d->gh; j += 6) {
    const float y = row_y(d, j);
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      const float w = c * 0.45f;
      const float sx = cx + sgn * c * 1.15f;
      const SDL_FPoint tri[3] = {{sx - w, y + 5.0f}, {sx + w, y + 5.0f}, {sx, y - 6.0f}};
      hf_poly_flat(ren, tri, 3, hf_shade(rib, 1.34f));
      hf_line(ren, sx + w, y + 5.0f, sx, y - 6.0f, dark);
      hf_line(ren, sx - w, y + 5.0f, sx, y - 6.0f, hf_rgba(240, 244, 252, 60));
    }
  }
  // A rose window aft of amidships: the one bit of colour on the whole ship,
  // and the thing that makes it a cathedral rather than a warehouse.
  {
    const int j = (int)((float)d->gh * 0.62f);
    const float y = row_y(d, j) + c * 0.5f;
    const float r = c * 1.75f;
    hf_blob(ren, cx, y, r * 1.15f, hf_shade(base, 0.6f), hf_rgba(0, 0, 0, 0), 16);
    hf_fill_rect(ren, (SDL_FRect){cx - 1.5f, y - r, 3.0f, r * 2.0f}, dark);
    hf_fill_rect(ren, (SDL_FRect){cx - r, y - 1.5f, r * 2.0f, 3.0f}, dark);
    hf_blob(ren, cx, y, r * 0.70f, hf_with_alpha(accent, 0.9f), hf_rgba(0, 0, 0, 0), 14);
    hf_blob(ren, cx, y, r * 0.30f, hf_rgb(255, 232, 186), hf_rgba(0, 0, 0, 0), 10);
    // A ring of tracery around the glass, so it reads as a window rather than
    // as a lamp.
    for (int k = 0; k < 8; k++) {
      const float a = 6.2831853f * (float)k / 8.0f;
      hf_fill_rect(ren, (SDL_FRect){cx + cosf(a) * r * 0.92f - 1.0f, y + sinf(a) * r * 0.92f - 1.0f, 2.0f, 2.0f},
                   hf_rgba(238, 226, 196, 180));
    }
  }
  (void)rng;
}

static void mark_forge(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor steel = hf_shade(base, 1.34f);
  const SDL_FColor dark = hf_rgba(12, 14, 20, 180);
  const SDL_FColor ore = hf_rgba(74, 52, 34, 220);

  // Gantries: an open frame over the hull every fourth row, with the shadow of
  // the gap in the middle where the crane track runs.
  for (int j = 3; j + 1 < d->gh; j += 4) {
    const float half = row_half_px(d, j) - 1.0f;
    const float y = row_y(d, j);
    hf_fill_rect(ren, (SDL_FRect){cx - half, y, half * 2.0f, 2.5f}, dark);
    hf_fill_rect(ren, (SDL_FRect){cx - half, y + 2.5f, half * 2.0f, 1.5f}, steel);
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      hf_fill_rect(ren, (SDL_FRect){cx + sgn * half - 1.5f, y - 2.0f, 3.0f, c * 1.6f}, hf_shade(base, 1.16f));
      hf_fill_rect(ren, (SDL_FRect){cx + sgn * half - 1.5f, y - 2.0f, 3.0f, 1.0f}, hf_shade(base, 1.5f));
    }
  }
  // A crane arm reaching inboard over the ore, and its hook.
  {
    const int j = d->gh / 2;
    const float y = row_y(d, j) + c * 0.5f;
    const float half = row_half_px(d, j);
    hf_fill_rect(ren, (SDL_FRect){cx - half * 0.2f, y - 1.0f, half * 0.95f, 2.0f}, steel);
    hf_fill_rect(ren, (SDL_FRect){cx - half * 0.2f, y - 1.0f, half * 0.95f, 1.0f}, hf_shade(steel, 1.3f));
    hf_fill_rect(ren, (SDL_FRect){cx + half * 0.72f, y + 1.0f, 1.0f, 5.0f}, hf_rgb(60, 64, 76));
  }
  // Hoppers along the flanks, with ore stains running aft from them.
  for (int k = 0; k < 4; k++) {
    const int j = 4 + k * (d->gh - 8) / 4;
    const int side = k & 1;
    int first = 0, last = 0;
    if (!row_span(d, j, &first, &last)) continue;
    const float x = cell_x(d, side ? first : last) + c * 0.5f;
    const float y = row_y(d, j) + c * 0.5f;
    hf_blob(ren, x, y, c * 0.55f, ore, hf_rgba(0, 0, 0, 0), 10);
    hf_blob(ren, x - 0.5f, y - 0.5f, c * 0.30f, hf_rgb(112, 82, 52), hf_rgba(0, 0, 0, 0), 8);
    hf_fill_rect(ren, (SDL_FRect){x - 1.0f, y + c * 0.4f, 2.0f, hf_rng_range(rng, 3.0f, 8.0f)},
                 hf_rgba(56, 38, 26, 150));
  }
}

static void mark_patchwork(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor base = hf_faction_color(d->faction);

  // Welded plates: a few big quads, each a different shade, each slightly off
  // the hull's own line. The welds are the tell — a bright bead along the
  // plate edge and rust running aft from its corners.
  for (int p = 0; p < 7; p++) {
    // Never on the prow: a ram hull has armour bands there already, and welded
    // plate over the top of them erased the one feature that says "this end
    // hits things".
    const int j0 = hf_rng_int(rng, 2 + d->gh / 6, d->gh - 5);
    const int j1 = j0 + hf_rng_int(rng, 2, 4);
    if (j1 >= d->gh - 1) continue;
    const int side = hf_rng_int(rng, 0, 1);
    const float sgn = side ? -1.0f : 1.0f;
    const float inner = hf_rng_range(rng, 0.05f, 0.45f);
    const float outer = hf_rng_range(rng, 0.72f, 0.98f);
    const float y0 = row_y(d, j0);
    const float y1 = row_y(d, j1) + c;
    const SDL_FPoint quad[4] = {
        {cx + sgn * inner * row_half_px(d, j0), y0},
        {cx + sgn * outer * row_half_px(d, j0), y0},
        {cx + sgn * outer * row_half_px(d, j1), y1},
        {cx + sgn * inner * row_half_px(d, j1), y1},
    };
    const float k = hf_rng_range(rng, 0.66f, 1.20f);
    hf_poly_flat(ren, quad, 4, hf_shade(base, k));
    hf_line(ren, quad[1].x, quad[1].y, quad[2].x, quad[2].y, hf_rgba(12, 14, 20, 170));
    bead_line(ren, quad[1].x, quad[1].y, quad[2].x, quad[2].y, 3.0f, 1.0f, hf_rgba(236, 242, 252, 90));
    hf_line(ren, quad[0].x, quad[0].y, quad[1].x, quad[1].y, hf_rgba(12, 14, 20, 140));
    // Rust running aft from the weld.
    const float rx = quad[2].x, ry = quad[2].y;
    if (hull_x_solid(d, j1, rx)) {
      hf_fill_rect(ren, (SDL_FRect){rx - 1.0f, ry, 1.5f, hf_rng_range(rng, 4.0f, 11.0f)}, hf_rgba(96, 46, 24, 110));
    }
  }
  // Scavenged armour scabbed over the flanks: the patches are what makes this
  // hull look welded together out of other hulls.
  for (int k = 0; k < 3; k++) {
    const int j = 2 + k * (d->gh - 6) / 3;
    const float half = row_half_px(d, j);
    hf_fill_rect(ren, (SDL_FRect){cx - half * 0.9f, row_y(d, j), half * 1.8f, 2.0f}, hf_rgba(30, 26, 24, 150));
    hf_fill_rect(ren, (SDL_FRect){cx - half * 0.9f, row_y(d, j) + 2.0f, half * 1.8f, 1.0f},
                 hf_rgba(214, 206, 190, 50));
  }
}

static void mark_ribs(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor bone = hf_rgb(214, 214, 202);
  const SDL_FColor bone_lo = hf_rgb(126, 128, 118);
  const SDL_FColor dark = hf_rgba(18, 24, 26, 210);
  const SDL_FColor glow = hf_faction_accent(d->faction);

  // A raised spine the ribs spring from.
  for (int j = 1; j + 1 < d->gh; j++) {
    const float y = row_y(d, j);
    hf_fill_rect(ren, (SDL_FRect){cx - c * 0.40f, y, c * 0.80f, c}, hf_rgb(76, 86, 86));
    hf_fill_rect(ren, (SDL_FRect){cx - c * 0.40f, y, c * 0.80f, 1.5f}, hf_rgba(198, 208, 204, 120));
    hf_fill_rect(ren, (SDL_FRect){cx + c * 0.28f, y, c * 0.12f, c}, hf_rgba(20, 26, 28, 150));
  }

  // The ribs themselves: filled tapering plates rather than hairlines.
  //
  // The first version drew each rib as four 1px segments and it disappeared
  // completely — the armour bevels the module pass draws every cell are also
  // horizontal hairlines, and a rib drawn the same weight as the plating it
  // lies on is not a rib, it is another seam.
  for (int j = 2; j + 3 < d->gh; j += 2) {
    const float y = row_y(d, j) + c * 0.5f;
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      const float reach = row_half_px(d, j) - 2.0f;
      if (reach < 4.0f) continue;
      const float x0 = cx + sgn * c * 0.35f;
      const float x1 = cx + sgn * reach;
      const float drop = 3.0f;
      // Shadow under the rib, then the bone, then a wet highlight on top.
      const SDL_FPoint sh[4] = {{x0, y + 1.0f}, {x1, y + drop + 1.0f}, {x1, y + drop + 2.0f}, {x0, y + 4.0f}};
      hf_poly_flat(ren, sh, 4, dark);
      const SDL_FPoint rib[4] = {{x0, y - 2.0f}, {x1, y + drop - 1.0f}, {x1, y + drop + 1.5f}, {x0, y + 2.0f}};
      hf_poly_flat(ren, rib, 4, side ? bone_lo : bone);
      const SDL_FPoint hi[4] = {{x0, y - 2.0f}, {x1, y + drop - 1.0f}, {x1, y + drop - 0.2f}, {x0, y - 1.2f}};
      hf_poly_flat(ren, hi, 4, hf_rgba(240, 244, 240, 150));
      // A joint where the rib meets the spine, so the pair reads as one arch.
      hf_fill_rect(ren, (SDL_FRect){x0 - 1.0f, y - 2.5f, 2.5f, 5.0f}, hf_rgb(150, 152, 142));
    }
  }

  // Nodes: three places where the thing under the ribs shows through.
  for (int k = 0; k < 3; k++) {
    const int j = 4 + k * (d->gh - 8) / 3;
    hf_blob(ren, cx, row_y(d, j) + c * 0.5f, c * 0.55f, hf_with_alpha(glow, 0.7f), hf_rgba(0, 0, 0, 0), 12);
    hf_blob(ren, cx, row_y(d, j) + c * 0.5f, c * 0.24f, hf_rgba(240, 255, 250, 200), hf_rgba(0, 0, 0, 0), 8);
  }
  (void)rng;
}

static void mark_hive(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor sac = hf_rgb(96, 44, 58);
  const SDL_FColor sac_hi = hf_rgba(226, 150, 150, 120);
  const SDL_FColor glow = hf_faction_accent(d->faction);

  // Sacs clustered on the flanks: the hull carries something, and whatever it
  // is, it is alive.
  const int n_sacs = 5 + d->gh / 6;
  for (int k = 0; k < n_sacs; k++) {
    const int j = 2 + hf_rng_int(rng, 0, d->gh - 5);
    const int side = hf_rng_int(rng, 0, 1);
    const float sgn = side ? -1.0f : 1.0f;
    const float reach = row_half_px(d, j) - 2.0f;
    if (reach < 2.5f) continue;
    const float r = hf_rng_range(rng, 2.0f, 4.2f);
    const float x = cx + sgn * hf_rng_range(rng, reach * 0.35f, reach * 0.85f);
    const float y = row_y(d, j) + c * 0.5f;
    hf_blob(ren, x, y + 1.0f, r, hf_rgba(30, 12, 20, 190), hf_rgba(0, 0, 0, 0), 10);
    hf_blob(ren, x, y, r, sac, sac_hi, 12);
  }
  // The dorsal channel: a wet line down the spine with nodes along it.
  for (int j = 1; j + 1 < d->gh; j++) {
    const float y = row_y(d, j);
    const float w = c * 0.30f;
    hf_fill_rect(ren, (SDL_FRect){cx - w, y, w * 2.0f, c}, hf_rgba(70, 26, 38, 200));
    hf_fill_rect(ren, (SDL_FRect){cx - w * 0.4f, y, w * 0.8f, c}, hf_rgba(150, 70, 84, 150));
  }
  for (int k = 0; k < 4; k++) {
    const int j = 2 + k * (d->gh - 6) / 4;
    hf_blob(ren, cx, row_y(d, j) + c * 0.5f, c * 0.40f, hf_with_alpha(glow, 0.8f), hf_rgba(0, 0, 0, 0), 10);
  }
  // Tendrils trailing off the stern: what the thing swims with.
  for (int k = 0; k < 4; k++) {
    const float sgn = (k & 1) ? -1.0f : 1.0f;
    const float spread = 0.25f + 0.30f * (float)(k / 2);
    const float x0 = cx + sgn * row_half_px(d, d->gh - 1) * spread;
    const float y0 = row_y(d, d->gh - 1) + c;
    hf_line(ren, x0, y0, x0 + sgn * 2.0f, y0 + 6.0f, hf_rgba(84, 32, 44, 190));
    hf_line(ren, x0, y0, x0 + sgn * 3.5f, y0 + 9.0f, hf_rgba(52, 18, 28, 150));
  }
}

static void bake_mark(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  switch ((hf_hull_mark)d->mark) {
    case HF_MARK_BATTERY: mark_battery(ren, d, rng); break;
    case HF_MARK_SPINAL: mark_spinal(ren, d, rng); break;
    case HF_MARK_HANGAR: mark_hangar(ren, d, rng); break;
    case HF_MARK_GOTHIC: mark_gothic(ren, d, rng); break;
    case HF_MARK_FORGE: mark_forge(ren, d, rng); break;
    case HF_MARK_PATCHWORK: mark_patchwork(ren, d, rng); break;
    case HF_MARK_RIBS: mark_ribs(ren, d, rng); break;
    case HF_MARK_HIVE: mark_hive(ren, d, rng); break;
    default: break;
  }
}

// ── greebles ─────────────────────────────────────────────────────────────────

// Hatches, vents and a dorsal conduit.
//
// The plating pass says the hull is made of sheets; this pass says people work
// inside it. It is deliberately sparse and always on the centre line or one
// cell off it, because a greeble at the edge competes with the silhouette, and
// the silhouette is the thing that has to survive being seen at 40% zoom.
static void bake_greebles(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const bool flesh = d->material == HF_MAT_FLESH;
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor dark = flesh ? hf_rgba(40, 14, 22, 190) : hf_rgba(16, 18, 26, 180);
  const SDL_FColor light = flesh ? hf_rgba(226, 150, 150, 70) : hf_rgba(226, 234, 250, 52);

  // The dorsal conduit used to run down the centre line here. It has been
  // replaced by the keel, which is drawn from the spar modules themselves:
  // two centre-line features in one place meant the ship had a painted stripe
  // sitting on top of its actual spine, and the eye followed the stripe.
  // What is left is the machinery either side of it.

  // Hatch covers and vents, alternating sides of the spine so the hull has a
  // handedness even when the outline does not.
  const int j0 = 1 + d->gh / 10;
  const int j1 = d->gh - 2 - d->gh / 12;
  const float keel_off = c * (d->halfw[d->gh / 2] >= 3.0f ? 1.9f : 1.1f);
  for (int j = j0 + 1; j < j1; j += 2) {
    const int side = ((j / 2) & 1) ? -1 : 1;
    const float off = (float)side * (keel_off + hf_rng_range(rng, 0.0f, 1.2f));
    const float x = cx + off;
    if (!hull_x_solid(d, j, x) || !hull_x_solid(d, j, x + 4.0f)) continue;
    const float y = row_y(d, j);
    if (hf_rng_chance(rng, 0.55f)) {
      // A hatch: a four-pixel cover with a hinge line and a handle.
      hf_fill_rect(ren, (SDL_FRect){x, y + 1.5f, 4.0f, 4.0f}, hf_shade(base, 1.22f));
      hf_fill_rect(ren, (SDL_FRect){x, y + 1.5f, 4.0f, 1.0f}, light);
      hf_fill_rect(ren, (SDL_FRect){x, y + 5.5f, 4.0f, 1.0f}, dark);
      hf_fill_rect(ren, (SDL_FRect){x + 1.0f, y + 3.5f, 2.0f, 1.0f}, dark);
    } else if (hf_rng_chance(rng, 0.5f)) {
      // A vent: three slots, which read as machinery at any zoom.
      for (int k = 0; k < 3; k++) {
        hf_fill_rect(ren, (SDL_FRect){x, y + 1.5f + (float)k * 1.5f, 4.0f, 1.0f}, dark);
      }
    } else {
      // A container or a sensor blister, slightly raised.
      raise_block(ren, (SDL_FRect){x, y + 2.0f, 3.0f, 3.0f}, hf_shade(base, 1.10f), 1.0f);
    }
  }

  // Masts near the bow, because a hull with nothing sticking up reads as a
  // plan view of a shape rather than of a ship.
  for (int k = 0; k < 2; k++) {
    const int j = 2 + k * 2;
    const float sgn = k ? -1.0f : 1.0f;
    const float x = cx + sgn * c * 0.6f;
    if (!hull_x_solid(d, j, x)) continue;
    const float y = row_y(d, j);
    hf_fill_rect(ren, (SDL_FRect){x - 0.5f, y - 4.0f, 1.0f, 6.0f}, dark);
    hf_fill_rect(ren, (SDL_FRect){x - 1.0f, y - 5.0f, 2.0f, 1.5f}, flesh ? hf_rgb(226, 160, 160)
                                                                            : hf_rgb(196, 206, 224));
  }
}

// ── the stern ────────────────────────────────────────────────────────────────

// The engine block.
//
// A top-down ship is recognised by its stern almost as much as by its bow: the
// transom is where the flat cut, the nozzles and the machinery all sit in one
// place, and without it the aft end of a tapered hull just fades out. Drawn
// before the module details so the nozzles end up on top of their housing
// rather than beside it.
static void bake_transom(SDL_Renderer *ren, const hf_ship_design *d) {
  const float c = (float)HF_PX_PER_CELL;
  const SDL_FColor base = hf_faction_color(d->faction);
  const bool flesh = d->material == HF_MAT_FLESH;
  const int j0 = (d->engine_row > 0) ? d->engine_row : d->gh - 2;

  for (int j = j0; j < d->gh; j++) {
    row_band(ren, d, j, -1.0f, 1.0f, hf_shade(base, flesh ? 0.72f : 0.62f));
  }
  // The lit leading edge of the block, which is what makes it a step rather
  // than a dark patch.
  {
    const float cx = mid_x(d);
    const float y = row_y(d, j0) + c * 0.5f;
    const float hw = d->halfw[j0] * c;
    hf_line(ren, cx - hw, y, cx + hw, y, flesh ? hf_rgba(198, 140, 140, 60) : hf_rgba(222, 232, 250, 60));
    hf_line(ren, cx - hw, y + 1.0f, cx + hw, y + 1.0f, hf_rgba(8, 10, 16, 120));
  }
  // The engine housing: a machined block across the transom that the nozzles
  // are mounted *in*, rather than the nozzles sitting on the deck. The old
  // stern was a dark plate with three bells on it; a block with a lit leading
  // edge, a bolt row and cooling inlets between the bells is the difference
  // between an engine and a hole with a light behind it.
  {
    int e0 = -1, e1 = -1;
    for (int j = d->engine_row; j < d->gh; j++) {
      int a = -1, b = -1;
      for (int i = 0; i < d->gw; i++) {
        if (cell_kind(d, i, j) != HF_CELL_ENGINE) continue;
        if (a < 0) a = i;
        b = i;
      }
      if (a < 0) continue;
      if (e0 < 0) e0 = a;
      if (b > e1) e1 = b;
    }
    if (e0 >= 0) {
      const float y = row_y(d, d->engine_row);
      const float x0 = cell_x(d, e0) - 1.0f, x1 = cell_x(d, e1) + c + 1.0f;
      hf_fill_rect(ren, (SDL_FRect){x0 + 1.0f, y + 1.0f, x1 - x0, (float)(d->gh - d->engine_row) * c},
                   hf_rgba(8, 10, 16, 150));
      hf_fill_rect(ren, (SDL_FRect){x0, y, x1 - x0, 2.0f}, hf_shade(base, 0.78f));
      hf_fill_rect(ren, (SDL_FRect){x0, y + 2.0f, x1 - x0, 1.0f}, hf_rgba(226, 236, 252, 46));
      // Cooling inlets between the bells, and a bolt row along the top.
      for (int i = e0; i <= e1; i++) {
        if (cell_kind(d, i, d->engine_row) == HF_CELL_ENGINE) continue;
        hf_fill_rect(ren, (SDL_FRect){cell_x(d, i) + 1.0f, y + 1.0f, c - 2.0f, c - 2.0f}, hf_rgb(22, 25, 33));
        for (int k = 0; k < 3; k++) {
          hf_fill_rect(ren, (SDL_FRect){cell_x(d, i) + 1.5f, y + 2.0f + (float)k * 1.8f, c - 3.0f, 1.0f},
                       hf_rgba(10, 12, 18, 160));
        }
      }
      bead_line(ren, x0 + 2.0f, y - 1.0f, x1 - 2.0f, y - 1.0f, 4.0f, 1.0f, hf_rgba(228, 236, 250, 60));
    }
  }
  // Ribs across the block, and a pair of cooling inlets on the flanks so the
  // stern has something to look at between the nozzles.
  for (int j = j0; j < d->gh; j++) {
    if (((j - j0) & 1) == 0) continue;
    const float cx = mid_x(d);
    const float y = row_y(d, j);
    const float hw = d->halfw[j] * c;
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      const float x = cx + sgn * hw;
      hf_line(ren, x, y, x - sgn * c * 1.4f, y, hf_rgba(10, 12, 18, 130));
    }
  }
  // The trailing edge, where the hull ends: a hard dark line and a hairline of
  // reflected light under it.
  {
    const float cx = mid_x(d);
    const float y = row_y(d, d->gh - 1) + c + 2.0f;
    const float hw = d->halfw[d->gh - 1] * c * 0.96f;
    hf_line(ren, cx - hw, y, cx + hw, y, hf_rgba(8, 9, 14, 150));
  }
}

// Pennant numbers.
//
// A named hull carries its own registry mark near the bow: three small blocks
// whose lengths come from the hash of its name, so every named ship wears a
// slightly different number and a player who has learned one can tell at a
// glance that the Iron Vow has come back. Rolled hulls get nothing — they are
// not ships, they are classes.
static void bake_registry(SDL_Renderer *ren, const hf_ship_design *d) {
  if (!d->name || d->material == HF_MAT_FLESH) return;
  const float c = (float)HF_PX_PER_CELL;
  const SDL_FColor paint = hf_rgba(232, 238, 250, 150);
  const int j = 1 + d->gh / 8;

  for (int side = 0; side < 2; side++) {
    const float sgn = side ? -1.0f : 1.0f;
    float x = mid_x(d) + sgn * (d->halfw[j] * c - 6.0f);
    const float y = row_y(d, j) + 2.0f;
    for (int k = 0; k < 3; k++) {
      const uint32_t n = (uint32_t)((d->seed >> (k * 5)) & 0x1Fu);
      const float w = 1.0f + (float)(n % 3u);
      hf_fill_rect(ren, (SDL_FRect){x - (sgn > 0 ? 0.0f : w), y + (float)k * 2.6f, w, 1.6f}, paint);
      x -= sgn * (w + 1.0f);
    }
  }
}

// ── lights and shading ───────────────────────────────────────────────────────

// Running lights and a specular streak: the two details that make a hull look
// like a machine somebody flies rather than a shape somebody drew.
static void bake_lights(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const float c = (float)HF_PX_PER_CELL;
  const float y0 = (float)HF_SPRITE_MARGIN;
  const float cx = mid_x(d);

  if (d->material == HF_MAT_FLESH) {
    // A grown hull gets bioluminescent spots instead: same idea, no politics
    // about which side is port.
    hf_blend(ren, SDL_BLENDMODE_ADD);
    for (int j = 1; j < d->gh - 1; j += 2) {
      int first = 0, last = 0;
      if (!row_span(d, j, &first, &last)) continue;
      const float x = cell_x(d, first) + hf_rng_range(rng, 1.0f, 4.0f);
      const float y = y0 + (float)j * c + c * 0.5f;
      const float a = 0.35f + 0.5f * hf_rng_f(rng);
      hf_blob(ren, x, y, 2.6f, hf_rgba(255, 130, 150, (int)(a * 255.0f)), hf_rgba(255, 60, 90, 0), 8);
      if (hf_rng_chance(rng, 0.5f)) {
        const float x2 = cell_x(d, last) + c - hf_rng_range(rng, 1.0f, 4.0f);
        hf_blob(ren, x2, y, 2.2f, hf_rgba(255, 150, 130, (int)(a * 200.0f)), hf_rgba(255, 60, 90, 0), 8);
      }
    }
    hf_blend(ren, SDL_BLENDMODE_BLEND);
    return;
  }

  // Port red down one side, starboard green down the other, at the widest
  // points rather than at every cell. Each lamp gets a halo under it, which is
  // the difference between a lamp and a red pixel.
  for (int j = 0; j < d->gh; j++) {
    int first = -1, last = -1;
    if (!row_span(d, j, &first, &last)) continue;
    if (j % 3 != 1) continue;
    const float ly = y0 + (float)j * c + c * 0.5f;
    const float lx_red = cell_x(d, first) + 1.0f;
    const float lx_grn = cell_x(d, last) + c - 2.5f;

    hf_blend(ren, SDL_BLENDMODE_ADD);
    hf_blob(ren, lx_red + 0.5f, ly, 2.6f, hf_rgba(255, 70, 60, 90), hf_rgba(255, 70, 60, 0), 8);
    hf_blob(ren, lx_grn + 0.5f, ly, 2.6f, hf_rgba(70, 255, 120, 90), hf_rgba(70, 255, 120, 0), 8);
    hf_blend(ren, SDL_BLENDMODE_BLEND);
    hf_fill_rect(ren, (SDL_FRect){lx_red, ly - 0.5f, 1.5f, 1.5f}, hf_rgb(255, 150, 140));
    hf_fill_rect(ren, (SDL_FRect){lx_grn, ly - 0.5f, 1.5f, 1.5f}, hf_rgb(170, 255, 190));
  }

  // Nose and stern: a white strobe forward and an amber one aft, so the ship
  // has a front even when it is a symmetrical slab.
  {
    int first = 0, last = 0;
    if (row_span(d, 0, &first, &last)) {
      hf_blend(ren, SDL_BLENDMODE_ADD);
      hf_blob(ren, cx, (float)HF_SPRITE_MARGIN + 1.0f, 3.2f, hf_rgba(210, 226, 255, 120), hf_rgba(120, 160, 255, 0), 8);
      hf_blend(ren, SDL_BLENDMODE_BLEND);
      hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, (float)HF_SPRITE_MARGIN, 2.0f, 2.0f}, hf_rgb(236, 244, 255));
    }
    if (row_span(d, d->gh - 1, &first, &last)) {
      const float y = y0 + (float)(d->gh - 1) * c + c - 1.0f;
      hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, y, 2.0f, 1.5f}, hf_rgb(255, 196, 120));
    }
  }

  // A specular streak along the lit edge: a bright thin line following one
  // side of the hull, breaking where the hull does.
  hf_blend(ren, SDL_BLENDMODE_ADD);
  for (int j = 0; j < d->gh; j++) {
    for (int i = 0; i < d->gw; i++) {
      if (!hull_cell(d, i, j)) continue;
      const bool open_l = (i == 0) || !hull_cell(d, i - 1, j);
      const bool open_u = (j == 0) || !hull_cell(d, i, j - 1);
      const float x = cell_x(d, i);
      const float y = row_y(d, j);
      // Only on the upper-left boundary, which is where the light is.
      if (open_u) hf_fill_rect(ren, (SDL_FRect){x, y, c, 1.0f}, hf_rgba(220, 232, 255, 40));
      if (open_l) hf_fill_rect(ren, (SDL_FRect){x, y, 1.0f, c}, hf_rgba(220, 232, 255, 26));
    }
  }
  hf_blend(ren, SDL_BLENDMODE_BLEND);
}

// The form pass: what makes the hull read as a solid lit from one side rather
// than as a flat sticker.
//
// The plating pass paints every cell its own flat shade, which is what gives
// the surface texture — and also what flattens it, because a hundred
// individual plate colours average out to no gradient at all. So the gradient
// goes back on top of everything: a lit band down the port side, a shadow down
// the starboard side, and a darker line just inside the starboard edge where
// the hull turns away from the light. It is drawn last of the surface passes
// and under the module details, so the guns and nozzles stay crisp on top.
static void bake_form(SDL_Renderer *ren, const hf_ship_design *d) {
  const bool flesh = d->material == HF_MAT_FLESH;
  const float c = (float)HF_PX_PER_CELL;
  const float cx = mid_x(d);
  const SDL_FColor dark = hf_rgba(6, 6, 12, flesh ? 26 : 44);
  const SDL_FColor light = hf_rgba(214, 226, 255, flesh ? 14 : 26);

  // Two bands a side, in fractions of the local beam: the hull is brightest
  // just inboard of its port edge and darkest at its starboard edge, which is
  // the only shading a sprite that gets rotated can carry.
  for (int j = 0; j < d->gh; j++) {
    row_band(ren, d, j, 0.25f, 0.70f, dark);
    row_band(ren, d, j, 0.70f, 1.02f, dark);
    row_band(ren, d, j, -0.70f, -0.25f, light);
    row_band(ren, d, j, -1.02f, -0.70f, light);
  }

  // The rim: a hard lit line down the port silhouette and a hard dark one down
  // the starboard, drawn on the outline itself rather than on cell edges. With
  // the fill following the curve this is what makes the hull read as a solid
  // with a thickness, and it replaces the per-cell bevel that used to leave
  // bright pixels hanging off the edge of the ship.
  for (int j = 0; j + 1 < d->gh; j++) {
    const float y0 = row_y(d, j) + c * 0.5f;
    const float y1 = row_y(d, j + 1) + c * 0.5f;
    const float hl0 = d->halfw[j] * c, hl1 = d->halfw[j + 1] * c;
    hf_line(ren, cx - hl0 + 1.0f, y0, cx - hl1 + 1.0f, y1, hf_rgba(226, 238, 255, flesh ? 34 : 58));
    hf_line(ren, cx + hl0 - 1.0f, y0, cx + hl1 - 1.0f, y1, hf_rgba(8, 9, 16, flesh ? 40 : 76));
    hf_line(ren, cx + hl0 - 2.5f, y0, cx + hl1 - 2.5f, y1, hf_rgba(8, 9, 16, 40));
  }
  // And across the nose, where the light lands square on the hull: a flat prow
  // gets a flat lit edge instead of two lines meeting at a point.
  {
    const float y0 = (float)HF_SPRITE_MARGIN - 3.0f;
    const float y1 = row_y(d, 0) + c * 0.5f;
    const float nc = end_cap_px(d, 0);
    hf_line(ren, cx - nc, y0 + 1.0f, cx - d->halfw[0] * c + 1.0f, y1, hf_rgba(226, 238, 255, flesh ? 30 : 54));
    hf_line(ren, cx + nc, y0 + 2.0f, cx + d->halfw[0] * c - 1.0f, y1, hf_rgba(8, 9, 16, flesh ? 30 : 60));
  }

  // Occlusion where the hull turns away, drawn per cell but only on cells that
  // are wholly inside, so nothing hangs in space.
  for (int j = 0; j < d->gh; j++) {
    for (int i = 0; i < d->gw; i++) {
      if (!cell_fits(d, i, j)) continue;
      const float x = cell_x(d, i);
      const float y = row_y(d, j);
      const bool dn = (j + 1 >= d->gh) || !hull_cell(d, i, j + 1);
      const bool rt = (i + 1 >= d->gw) || !hull_cell(d, i + 1, j);
      if (rt) hf_fill_rect(ren, (SDL_FRect){x + c - 2.0f, y, 2.0f, c}, hf_rgba(8, 8, 14, 30));
      if (dn) hf_fill_rect(ren, (SDL_FRect){x, y + c - 2.0f, c, 2.0f}, hf_rgba(8, 8, 14, 26));
    }
  }
}

// ── panel lines ──────────────────────────────────────────────────────────────

// The seams between frame and plating, drawn as runs that follow the hull.
//
// This replaced a fixed grid of lines on every other column and every third
// row. That version was cheap and it looked it: the lines ignored the
// silhouette, so a hull with a waist had seams marching straight through the
// pinch and out the other side, and at 40% zoom the ship read as a rectangle
// with a ship painted on it. Here the longitudinal seams are placed at
// fractions of the local half-width — the same trick the strakes use — and the
// transverse ones only span the row that is actually there.
static void bake_panel_lines(SDL_Renderer *ren, const hf_ship_design *d) {
  if (d->material == HF_MAT_FLESH) {
    // A grown hull has no plating and therefore no seams. What it has instead
    // is veins: runs that follow the same curve, drawn as dark wet lines with
    // a lighter edge, which is enough to read as tissue rather than as a hull
    // with the panel lines missing.
    const float c = (float)HF_PX_PER_CELL;
    const SDL_FColor vein = hf_rgba(58, 20, 30, 150);
    const SDL_FColor vein_hi = hf_rgba(226, 150, 150, 30);
    for (int j = 0; j + 1 < d->gh; j++) {
      const float y0 = row_y(d, j) + c * 0.5f;
      const float y1 = row_y(d, j + 1) + c * 0.5f;
      for (int side = 0; side < 2; side++) {
        const float sgn = side ? -1.0f : 1.0f;
        const float f = ((j / 3) & 1) ? 0.45f : 0.78f;
        const float x0 = mid_x(d) + sgn * f * row_half_px(d, j);
        const float x1 = mid_x(d) + sgn * f * row_half_px(d, j + 1);
        if (!hull_x_solid(d, j, x0)) continue;
        hf_line(ren, x0, y0, x1, y1, vein);
        hf_line(ren, x0 + 1.0f, y0, x1 + 1.0f, y1, vein_hi);
      }
    }
    return;
  }

  const float c = (float)HF_PX_PER_CELL;
  const SDL_FColor seam = hf_rgba(22, 26, 36, 120);
  const SDL_FColor seam_light = hf_rgba(214, 224, 240, 34);
  const float frac[2] = {0.30f, 0.72f};

  for (int j = 0; j + 1 < d->gh; j++) {
    const float y0 = row_y(d, j) + c - 0.5f;
    const float y1 = row_y(d, j + 1) + c - 0.5f;
    for (int side = 0; side < 2; side++) {
      const float sgn = side ? -1.0f : 1.0f;
      for (int f = 0; f < 2; f++) {
        const float x0 = mid_x(d) + sgn * frac[f] * row_half_px(d, j);
        const float x1 = mid_x(d) + sgn * frac[f] * row_half_px(d, j + 1);
        if (!hull_x_solid(d, j, x0) || !hull_x_solid(d, j + 1, x1)) continue;
        hf_line(ren, x0, y0, x1, y1, seam);
        hf_line(ren, x0, y0 + 1.0f, x1, y1 + 1.0f, seam_light);
      }
    }
  }
}

// ── module details ───────────────────────────────────────────────────────────

// The same modules, grown rather than built.
//
// Every detail has an organic counterpart doing the same job: a nozzle becomes
// a puckered orifice, a turret becomes a maw, the reactor becomes a heart sac
// that is visibly the thing keeping the ship alive. The grid underneath is
// identical, so a shot that would have taken out a turret now takes out a maw
// and the destruction model does not need to know the difference.
static void bake_flesh_details(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  const SDL_FColor wet = hf_rgba(232, 158, 158, 90);
  const SDL_FColor dark = hf_rgba(44, 16, 24, 190);

  for (int n = 0; n < d->n_mods; n++) {
    const hf_module *m = &d->mods[n];
    const float x = (float)m->px, y = (float)m->py;
    const float c = (float)HF_PX_PER_CELL;
    const float cx = x + c * 0.5f, cy = y + c * 0.5f;

    switch (m->kind) {
      case HF_CELL_ENGINE: {
        // A puckered vent, ringed with muscle.
        hf_blob(ren, cx, cy, c * 0.46f, hf_rgb(96, 48, 60), hf_rgb(96, 48, 60), 12);
        hf_blob(ren, cx, cy, c * 0.28f, hf_rgb(30, 10, 16), hf_rgb(30, 10, 16), 10);
        hf_fill_rect(ren, (SDL_FRect){x + 1, y + c - 2, c - 2, 1}, wet);
        break;
      }
      case HF_CELL_WEAPON: {
        // A maw: a dark throat with teeth around it.
        hf_blob(ren, cx, cy, c * 0.46f, hf_rgb(78, 34, 44), hf_rgb(78, 34, 44), 14);
        hf_blob(ren, cx, cy, c * 0.26f, hf_rgb(24, 6, 12), hf_rgb(24, 6, 12), 10);
        for (int k = 0; k < 6; k++) {
          const float a = 6.2831853f * (float)k / 6.0f;
          hf_fill_rect(ren, (SDL_FRect){cx + cosf(a) * c * 0.36f - 1.0f, cy + sinf(a) * c * 0.36f - 1.0f, 2.0f, 2.0f},
                       hf_rgb(238, 226, 206));
        }
        break;
      }
      case HF_CELL_REACTOR: {
        // The heart. It is the one module that glows, so a player learns to
        // aim at it without being told.
        hf_blob(ren, cx, cy, c * 0.48f, hf_rgb(96, 28, 40), hf_rgb(96, 28, 40), 14);
        hf_blob(ren, cx, cy, c * 0.30f, hf_rgba(255, 110, 110, 235), hf_rgba(180, 30, 60, 120), 12);
        break;
      }
      case HF_CELL_BRIDGE: {
        // A ganglion: a knot of nerves with an eye in it.
        hf_blob(ren, cx, cy, c * 0.44f, hf_rgb(70, 44, 58), hf_rgb(70, 44, 58), 12);
        hf_blob(ren, cx, cy, c * 0.20f, hf_rgb(226, 216, 170), hf_rgb(120, 110, 80), 10);
        hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, cy - 1.0f, 2.0f, 2.0f}, hf_rgb(20, 14, 10));
        break;
      }
      case HF_CELL_FUEL: {
        hf_blob(ren, cx, cy, c * 0.42f, hf_rgb(112, 118, 52), hf_rgb(60, 64, 28), 12);
        break;
      }
      case HF_CELL_MAGAZINE: {
        // A sac, taut and lit from inside: the living hull's equivalent of an
        // ammunition room, and the same bargain for the player who hits it.
        hf_blob(ren, cx, cy, c * 0.48f, hf_rgb(126, 46, 60), hf_rgb(70, 20, 32), 14);
        hf_blob(ren, cx - 0.5f, cy - 0.5f, c * 0.26f, hf_rgba(255, 196, 120, 220), hf_rgba(200, 80, 40, 90), 12);
        hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, cy + c * 0.34f, 2.0f, 1.0f}, dark);
        break;
      }
      case HF_CELL_SPAR: {
        // Vertebra: the keel pass draws the bone, this puts the joint in it.
        hf_fill_rect(ren, (SDL_FRect){cx - c * 0.34f, cy - c * 0.5f, c * 0.68f, 1.2f}, dark);
        hf_fill_rect(ren, (SDL_FRect){cx - 0.5f, cy, 1.0f, c * 0.5f}, dark);
        break;
      }
      case HF_CELL_HANGAR: {
        // A launch sac: a puckered opening ringed with muscle, lit from inside
        // because something is in there. The living hull has no deck to mark,
        // so the only thing that says "aircraft come out here" is the mouth.
        hf_blob(ren, cx, cy, c * 0.48f, hf_rgb(96, 40, 54), hf_rgb(70, 24, 36), 12);
        hf_blob(ren, cx, cy, c * 0.30f, hf_rgba(255, 176, 150, 200), hf_rgba(180, 60, 70, 90), 10);
        for (int k = 0; k < 4; k++) {
          const float a = 6.2831853f * (float)k / 4.0f + 0.78f;
          hf_fill_rect(ren, (SDL_FRect){cx + cosf(a) * c * 0.34f - 0.8f, cy + sinf(a) * c * 0.34f - 0.8f, 1.6f, 1.6f},
                       hf_rgb(238, 226, 206));
        }
        break;
      }
      case HF_CELL_ARMOR_HEAVY: {
        // A thickened carapace: the ridge is drawn twice as deep as the
        // ordinary plate, which is the only way a shell says "thicker" in a
        // view from directly above.
        const bool up = cell_kind(d, m->gx, m->gy - 1) != HF_CELL_ARMOR_HEAVY;
        const bool dn = cell_kind(d, m->gx, m->gy + 1) != HF_CELL_ARMOR_HEAVY;
        const bool lf = cell_kind(d, m->gx - 1, m->gy) != HF_CELL_ARMOR_HEAVY;
        const bool rt = cell_kind(d, m->gx + 1, m->gy) != HF_CELL_ARMOR_HEAVY;
        if (up) {
          hf_fill_rect(ren, (SDL_FRect){x, y, c, 3}, hf_rgba(198, 150, 150, 90));
          hf_fill_rect(ren, (SDL_FRect){x, y, c, 1}, wet);
        }
        if (lf) hf_fill_rect(ren, (SDL_FRect){x, y, 3, c}, hf_rgba(198, 150, 150, 70));
        if (dn) hf_fill_rect(ren, (SDL_FRect){x, y + c - 3, c, 3}, dark);
        if (rt) hf_fill_rect(ren, (SDL_FRect){x + c - 3, y, 3, c}, dark);
        break;
      }
      case HF_CELL_SENSOR: {
        hf_blob(ren, cx, cy, c * 0.34f, hf_rgb(220, 210, 160), hf_rgb(110, 100, 70), 10);
        hf_fill_rect(ren, (SDL_FRect){cx - 1.0f, cy - 1.0f, 2.0f, 2.0f}, hf_rgb(18, 12, 8));
        break;
      }
      case HF_CELL_ARMOR: {
        // Carapace: rounded ridges rather than a flat bevel, with a wet shine
        // along whichever edge faces open space.
        const bool up = (m->gy == 0) || !hull_cell(d, m->gx, m->gy - 1);
        const bool dn = (m->gy == d->gh - 1) || !hull_cell(d, m->gx, m->gy + 1);
        const bool lf = (m->gx == 0) || !hull_cell(d, m->gx - 1, m->gy);
        const bool rt = (m->gx == d->gw - 1) || !hull_cell(d, m->gx + 1, m->gy);
        if (up) {
          hf_fill_rect(ren, (SDL_FRect){x, y, c, 2}, hf_rgba(198, 150, 150, 70));
          hf_fill_rect(ren, (SDL_FRect){x, y, c, 1}, wet);
        }
        if (lf) hf_fill_rect(ren, (SDL_FRect){x, y, 2, c}, hf_rgba(198, 150, 150, 55));
        if (dn) hf_fill_rect(ren, (SDL_FRect){x, y + c - 2, c, 2}, dark);
        if (rt) hf_fill_rect(ren, (SDL_FRect){x + c - 2, y, 2, c}, dark);
        break;
      }
      default: {
        // Flesh: mottled, irregular, and occasionally opened by a pore.
        if (hf_rng_chance(rng, 0.45f)) {
          const float r = hf_rng_range(rng, 1.0f, c * 0.32f);
          const float gx_ = x + hf_rng_range(rng, 1.0f, c - 2.0f);
          const float gy_ = y + hf_rng_range(rng, 1.0f, c - 2.0f);
          const float k = hf_rng_range(rng, 0.72f, 0.94f);
          hf_blob(ren, gx_, gy_, r, hf_shade(hf_faction_color(d->faction), k),
                  hf_shade(hf_faction_color(d->faction), k * 0.8f), 8);
        }
        break;
      }
    }
  }
}

// A turret that looks like a turret.
//
// The old version was a circle with a stub: legible as "a thing" and not as
// "a gun". What the eye needs for a gun is a housing it can see the barrel
// come out of, a barrel with a top and a bottom, and a muzzle at the end of
// it. Barrels are aimed by a hash of the module index, so a ship's battery
// looks laid out rather than printed, and they are shortened whenever the aim
// would push the muzzle off the hull — a barrel in space grows its own contour
// and looks like a scratch on the screen.
static void draw_turret(SDL_Renderer *ren, const hf_ship_design *d, const hf_module *m, float yaw) {
  const float c = (float)HF_PX_PER_CELL;
  const float cx = (float)m->px + c * 0.5f;
  const float cy = (float)m->py + c * 0.5f;
  const float base_k = 1.10f;
  const SDL_FColor base = hf_faction_color(d->faction);
  const SDL_FColor house = hf_shade(base, base_k);
  const SDL_FColor ring = hf_shade(base, 0.62f);
  const SDL_FColor steel = hf_rgb(148, 154, 168);
  const SDL_FColor steel_hi = hf_rgb(212, 218, 230);
  const SDL_FColor throat = hf_rgb(18, 20, 26);

  // Barbette ring, then the shadow of the housing on it, then the housing.
  hf_blob(ren, cx, cy, c * 0.62f, ring, hf_shade(base, 0.44f), 12);
  hf_blob(ren, cx + 1.0f, cy + 1.0f, c * 0.44f, hf_rgba(10, 12, 18, 165), hf_rgba(10, 12, 18, 0), 10);
  hf_blob(ren, cx, cy, c * 0.40f, house, hf_shade(house, 0.82f), 10);
  hf_blob(ren, cx - 0.7f, cy - 0.7f, c * 0.24f, hf_shade(house, 1.40f), hf_shade(house, 1.12f), 8);

  // Two barrels, which is what separates a turret from a lamp.
  const float dirx = sinf(yaw), diry = -cosf(yaw);
  const float px = -diry, py = dirx; // perpendicular, for the second barrel
  const float len0 = c * 1.25f;
  for (int b = 0; b < 2; b++) {
    const float off = (b == 0) ? -1.4f : 1.4f;
    const float sx = cx + px * off;
    const float sy = cy + py * off;
    float len = len0;
    // Shorten until the muzzle is somewhere on the hull.
    for (; len > c * 0.25f; len -= 1.0f) {
      const float ex = sx + dirx * len, ey = sy + diry * len;
      const int j = (int)floorf((ey - (float)HF_SPRITE_MARGIN) / c);
      const int i = (int)floorf((ex - (float)HF_SPRITE_MARGIN) / c);
      if (hull_cell(d, i, j)) break;
    }
    const float ex = sx + dirx * len, ey = sy + diry * len;
    hf_line(ren, sx + 1.0f, sy + 1.0f, ex + 1.0f, ey + 1.0f, hf_rgba(8, 10, 16, 170));
    hf_line(ren, sx, sy, ex, ey, steel);
    hf_line(ren, sx - px, sy - py, ex - px, ey - py, steel_hi);
    hf_fill_rect(ren, (SDL_FRect){ex - 1.0f, ey - 1.0f, 2.0f, 2.0f}, throat);
  }
}

static void bake_module_details(SDL_Renderer *ren, const hf_ship_design *d, hf_rng *rng) {
  if (d->material == HF_MAT_FLESH) {
    bake_flesh_details(ren, d, rng);
    return;
  }

  const float c = (float)HF_PX_PER_CELL;
  const SDL_FColor accent = hf_faction_accent(d->faction);
  const SDL_FColor base = hf_faction_color(d->faction);

  for (int n = 0; n < d->n_mods; n++) {
    const hf_module *m = &d->mods[n];
    const float x = (float)m->px, y = (float)m->py;

    switch (m->kind) {
      case HF_CELL_ENGINE: {
        // A nozzle with a housing around it, not a square with a hole. The
        // housing is what makes the back of the ship look like it was built to
        // move: a bell mouth, a throat, and a lit lip where the flame leaves.
        hf_blob(ren, x + c * 0.5f, y + c * 0.5f, c * 0.62f, hf_shade(base, 0.72f), hf_shade(base, 0.5f), 12);
        hf_fill_rect(ren, (SDL_FRect){x - 1.0f, y, c + 2.0f, c}, hf_shade(base, 0.92f));
        hf_fill_rect(ren, (SDL_FRect){x - 1.0f, y, c + 2.0f, 1.0f}, hf_shade(base, 1.28f));
        hf_fill_rect(ren, (SDL_FRect){x + 0.5f, y + 1.0f, c - 1.0f, c - 2.0f}, hf_rgb(44, 48, 60));
        hf_fill_rect(ren, (SDL_FRect){x + 1.5f, y + 2.0f, c - 3.0f, c - 4.0f}, hf_rgb(22, 24, 32));
        hf_fill_rect(ren, (SDL_FRect){x + 1.0f, y + c - 2.0f, c - 2.0f, 1.5f}, hf_shade(accent, 0.85f));
        // Side vents on the housing, so the thing has plumbing.
        hf_fill_rect(ren, (SDL_FRect){x - 1.0f, y + c * 0.35f, 1.0f, c * 0.5f}, hf_rgb(20, 22, 30));
        hf_fill_rect(ren, (SDL_FRect){x + c, y + c * 0.35f, 1.0f, c * 0.5f}, hf_rgb(20, 22, 30));
        break;
      }
      case HF_CELL_WEAPON: {
        // Aimed by row: mounts forward of amidships look ahead, the amidships
        // pair is angled out, and the aft mounts cover the stern. A battery
        // that all points the same way is a row of dots.
        const float f = (float)m->gy / (float)(d->gh > 1 ? d->gh - 1 : 1);
        float yaw = (f - 0.45f) * 1.5f;
        yaw += ((m->gx < d->gw / 2) ? -0.18f : 0.18f);
        draw_turret(ren, d, m, yaw);
        break;
      }
      case HF_CELL_REACTOR: {
        hf_fill_rect(ren, (SDL_FRect){x + 1, y + 1, c - 2, c - 2}, hf_rgb(52, 58, 72));
        // A caged core: the glow is under a grid, so it reads as contained.
        hf_blob(ren, x + c * 0.5f, y + c * 0.5f, c * 0.30f, hf_with_alpha(accent, 0.95f), hf_with_alpha(accent, 0.2f), 10);
        hf_fill_rect(ren, (SDL_FRect){x + c * 0.5f - 0.5f, y + 1.0f, 1.0f, c - 2.0f}, hf_rgba(14, 16, 22, 120));
        hf_fill_rect(ren, (SDL_FRect){x + 1.0f, y + c * 0.5f - 0.5f, c - 2.0f, 1.0f}, hf_rgba(14, 16, 22, 120));
        break;
      }
      case HF_CELL_BRIDGE: {
        hf_fill_rect(ren, (SDL_FRect){x + 1, y + 1, c - 2, c - 2}, hf_rgb(46, 52, 66));
        hf_fill_rect(ren, (SDL_FRect){x + 1, y + 1, c - 2, 1.0f}, hf_rgb(78, 86, 104));
        hf_fill_rect(ren, (SDL_FRect){x + 1.5f, y + 2.5f, c - 3, 2}, hf_rgb(120, 196, 228));
        hf_fill_rect(ren, (SDL_FRect){x + 1.5f, y + 5.0f, c - 3, 1}, hf_rgb(70, 120, 150));
        break;
      }
      case HF_CELL_FUEL: {
        hf_fill_rect(ren, (SDL_FRect){x + 1.5f, y + 1.5f, c - 3, c - 3}, hf_rgb(92, 84, 70));
        hf_fill_rect(ren, (SDL_FRect){x + 2.5f, y + 2.5f, c - 5, 1}, hf_rgb(126, 114, 92));
        hf_fill_rect(ren, (SDL_FRect){x + 1.5f, y + c - 3.0f, c - 3, 1.0f}, hf_rgb(58, 52, 44));
        break;
      }
      case HF_CELL_HANGAR: {
        // A flight deck, drawn as a deck rather than as a room: dark decking, a
        // white centreline running the way the aircraft leave, a lit stripe
        // down the outboard edge, and one small delta parked on it — which is
        // the marking that actually says "aircraft", because a striped panel
        // could be anything. The run's forward end gets the door.
        //
        // Deliberately not in the faction accent: the accent is what the
        // magazine hazard bands are drawn in, and a capital is full of those.
        // The deck has to be findable at a glance in a fight, so it is the one
        // module on the hull drawn in white and black.
        const bool fore = cell_kind(d, m->gx, m->gy - 1) != HF_CELL_HANGAR;
        const bool aft = cell_kind(d, m->gx, m->gy + 1) != HF_CELL_HANGAR;
        const bool outboard = m->gx * 2 < d->gw;
        int back = 0;
        while (back < HF_GRID_MAX && cell_kind(d, m->gx, m->gy - 1 - back) == HF_CELL_HANGAR) back++;

        hf_fill_rect(ren, (SDL_FRect){x, y, c, c}, hf_rgb(26, 28, 36));
        hf_fill_rect(ren, (SDL_FRect){x + 1.0f, y, c - 2.0f, c}, hf_rgb(40, 43, 54));
        // The centreline, dashed.
        hf_fill_rect(ren, (SDL_FRect){x + c * 0.5f - 0.5f, y + 1.0f, 1.0f, c * 0.5f - 1.0f},
                     hf_rgba(228, 234, 246, 170));
        if (back == 1) {
          // One aircraft parked, nose towards the door.
          hf_line(ren, x + c * 0.5f, y + 2.0f, x + c * 0.5f - 2.2f, y + c - 2.5f, hf_rgb(226, 232, 244));
          hf_line(ren, x + c * 0.5f, y + 2.0f, x + c * 0.5f + 2.2f, y + c - 2.5f, hf_rgb(226, 232, 244));
          hf_line(ren, x + c * 0.5f - 2.2f, y + c - 2.5f, x + c * 0.5f, y + c - 4.0f, hf_rgb(226, 232, 244));
          hf_line(ren, x + c * 0.5f + 2.2f, y + c - 2.5f, x + c * 0.5f, y + c - 4.0f, hf_rgb(226, 232, 244));
        }
        // The outboard edge: white where the deck meets open space, dark
        // inboard where it meets the hull.
        hf_fill_rect(ren, (SDL_FRect){outboard ? x : x + c - 1.0f, y, 1.0f, c}, hf_rgba(238, 242, 250, 210));
        hf_fill_rect(ren, (SDL_FRect){outboard ? x + 1.0f : x + c - 2.0f, y, 1.0f, c}, hf_rgba(10, 12, 18, 170));
        if (fore) {
          // The door: a black slot with a lit rim. This is where the strike
          // craft come out, so it is also where the counter-attack goes.
          hf_fill_rect(ren, (SDL_FRect){x, y - 0.5f, c, 2.5f}, hf_rgb(12, 13, 18));
          hf_fill_rect(ren, (SDL_FRect){x + 0.5f, y + 2.0f, c - 1.0f, 0.8f}, hf_rgb(255, 196, 110));
        }
        if (aft) {
          hf_fill_rect(ren, (SDL_FRect){x, y + c - 1.5f, c, 0.8f}, hf_rgb(12, 13, 18));
          hf_fill_rect(ren, (SDL_FRect){x, y + c - 0.7f, c, 0.7f}, hf_rgb(255, 196, 110));
        }
        break;
      }
      case HF_CELL_MAGAZINE: {
        // An ammunition handling room: a hatch, a hazard band and a stack of
        // shells going down into the hull. It is drawn to be *found* — the
        // yellow band is the one saturated colour on a built hull, and it says
        // "this is the thing that goes up" without a label.
        hf_fill_rect(ren, (SDL_FRect){x + 1.0f, y + 1.0f, c - 2.0f, c - 2.0f}, hf_rgb(58, 54, 44));
        for (int k = 0; k < 3; k++) {
          hf_fill_rect(ren, (SDL_FRect){x + 1.5f, y + 1.5f + (float)k * 1.8f, c - 3.0f, 1.0f}, hf_rgb(96, 88, 64));
        }
        hf_fill_rect(ren, (SDL_FRect){x + 1.0f, y + 1.0f, c - 2.0f, 1.4f}, hf_rgb(214, 178, 62));
        hf_fill_rect(ren, (SDL_FRect){x + 1.0f, y + c - 2.6f, c - 2.0f, 1.4f}, hf_rgb(214, 178, 62));
        hf_fill_rect(ren, (SDL_FRect){x + c * 0.5f - 0.5f, y + 2.0f, 1.0f, c - 4.0f}, hf_rgba(12, 14, 20, 160));
        break;
      }
      case HF_CELL_SPAR: {
        // A keel segment: a machined girder with a flange either side and a
        // joint at the cell boundary. Drawn dark and hard so the bright ridge
        // the keel pass laid down reads as the top of it, and the joint line
        // is what makes a run of them read as one girder rather than as a row
        // of boxes.
        hf_fill_rect(ren, (SDL_FRect){x, y, c, 1.2f}, hf_rgba(228, 238, 252, 52));
        hf_fill_rect(ren, (SDL_FRect){x, y + c - 1.2f, c, 1.2f}, hf_rgba(8, 10, 16, 150));
        hf_fill_rect(ren, (SDL_FRect){x + c * 0.5f - 0.5f, y, 1.0f, c}, hf_rgba(12, 14, 20, 90));
        if (cell_kind(d, m->gx, m->gy + 1) != HF_CELL_SPAR) {
          hf_fill_rect(ren, (SDL_FRect){x, y + c - 2.4f, c, 1.2f}, hf_rgba(232, 240, 252, 34));
        }
        break;
      }
      case HF_CELL_ARMOR_HEAVY: {
        // The belt is painted by its own pass; what is left for the module
        // pass is the sign that this plate is a different order of thing from
        // the plating around it — a hard rim and a bolt row down the inboard
        // edge, drawn only where the belt stops so a run of cells stays a run.
        if (!cell_fits(d, m->gx, m->gy)) break;
        const bool up = cell_kind(d, m->gx, m->gy - 1) != HF_CELL_ARMOR_HEAVY;
        const bool dn = cell_kind(d, m->gx, m->gy + 1) != HF_CELL_ARMOR_HEAVY;
        if (up) hf_fill_rect(ren, (SDL_FRect){x, y, c, 1.0f}, hf_rgba(232, 240, 252, 60));
        if (dn) hf_fill_rect(ren, (SDL_FRect){x, y + c - 1.0f, c, 1.0f}, hf_rgba(6, 8, 14, 140));
        hf_rect_outline(ren, (SDL_FRect){x + 1.0f, y + 1.0f, c - 2.0f, c - 2.0f}, 1.0f, hf_rgba(10, 12, 18, 60));
        break;
      }
      case HF_CELL_SENSOR: {
        hf_blob(ren, x + c * 0.5f, y + c * 0.5f, c * 0.30f, hf_rgb(180, 214, 236), hf_rgb(80, 104, 128), 10);
        hf_fill_rect(ren, (SDL_FRect){x + c * 0.5f - 0.5f, y + 1.0f, 1.0f, c - 2.0f}, hf_rgba(16, 20, 28, 140));
        break;
      }
      case HF_CELL_ARMOR: {
        // A bevel along whichever sides face open space, two pixels deep with
        // a hairline of highlight on the lit ones. Only on cells that are
        // wholly inside the silhouette: the rim of the hull is drawn as a
        // curve by the form pass, and a bevel on a half-covered edge cell
        // would fight it and stick out past it.
        if (!cell_fits(d, m->gx, m->gy)) break;
        const SDL_FColor hi = hf_rgba(228, 234, 246, 52);
        const SDL_FColor lo = hf_rgba(14, 16, 24, 96);
        const bool up = (m->gy == 0) || !hull_cell(d, m->gx, m->gy - 1);
        const bool dn = (m->gy == d->gh - 1) || !hull_cell(d, m->gx, m->gy + 1);
        const bool lf = (m->gx == 0) || !hull_cell(d, m->gx - 1, m->gy);
        const bool rt = (m->gx == d->gw - 1) || !hull_cell(d, m->gx + 1, m->gy);
        if (up) hf_fill_rect(ren, (SDL_FRect){x, y, c, 1}, hi);
        if (lf) hf_fill_rect(ren, (SDL_FRect){x, y, 1, c}, hi);
        if (dn) {
          hf_fill_rect(ren, (SDL_FRect){x, y + c - 2, c, 2}, hf_rgba(14, 16, 24, 60));
          hf_fill_rect(ren, (SDL_FRect){x, y + c - 1, c, 1}, lo);
        }
        if (rt) {
          hf_fill_rect(ren, (SDL_FRect){x + c - 2, y, 2, c}, hf_rgba(14, 16, 24, 60));
          hf_fill_rect(ren, (SDL_FRect){x + c - 1, y, 1, c}, lo);
        }
        break;
      }
      default:
        // Frame modules get sparse greebles so a large flat interior is not a
        // featureless slab.
        if (hf_rng_chance(rng, 0.34f)) {
          const float gw_ = hf_rng_range(rng, 1.0f, c * 0.5f);
          const float gh_ = hf_rng_range(rng, 1.0f, c * 0.4f);
          const float gx_ = x + hf_rng_range(rng, 1.0f, c - gw_ - 1.0f);
          const float gy_ = y + hf_rng_range(rng, 1.0f, c - gh_ - 1.0f);
          const float k = hf_rng_range(rng, 0.66f, 0.88f);
          hf_fill_rect(ren, (SDL_FRect){gx_, gy_, gw_, gh_}, hf_shade(base, k));
          hf_fill_rect(ren, (SDL_FRect){gx_, gy_, gw_, 1.0f}, hf_rgba(226, 234, 250, 36));
        }
        break;
    }
  }

  // Weapon modules draw their barrels a full cell forward, which can reach
  // over the armour plate in front of them. Redrawing the bevel of the cell
  // the barrel crosses would be a second pass over the whole hull for a
  // two-pixel effect; the plating underneath already reads correctly, so the
  // barrels simply stay on top.
}

static bool bake_ship(hf_ship_design *d, SDL_Renderer *ren, hf_rng *rng) {
  const int body_w = d->gw * HF_PX_PER_CELL;
  const int body_h = d->gh * HF_PX_PER_CELL;
  d->sprite_w = body_w + 2 * HF_SPRITE_MARGIN;
  d->sprite_h = body_h + 2 * HF_SPRITE_MARGIN;
  d->world_per_px = d->cell / (float)HF_PX_PER_CELL;

  d->sprite = hf_sprite_new(ren, d->sprite_w, d->sprite_h);
  if (!d->sprite) return false;

  hf_sprite_begin(ren, d->sprite);

  SDL_FPoint outline[2 * HF_GRID_MAX + 8];
  const int n = hull_outline(d, outline);
  hf_lit_poly(ren, outline, n, hf_faction_color(d->faction), -0.55f, -0.83f);

  // Surface, then structure, then architecture, then the light, then the
  // working parts. The order matters more than it looks: the form pass has to
  // run after every flat-shaded surface or it has nothing to shade, and the
  // module details have to run after it or the guns go muddy with everything
  // else.
  //
  // The structure passes run before the wings and the superstructure because
  // both of those stand on top of the hull: a wing painted over a bay is a
  // wing, a bay painted over a wing is a mistake.
  bake_plating(ren, d, rng);
  bake_deck(ren, d);
  bake_frames(ren, d);
  bake_bays(ren, d, rng);
  bake_belt(ren, d);
  bake_wings(ren, d);
  bake_archetype(ren, d, rng);
  // The mark goes on last of the structure passes. It is the ship's identity,
  // and half of them want the centre line — which is exactly where a tower or
  // a spine ridge lives, so drawn underneath they simply disappeared: the
  // first version of the Long Litany's rose window was painted over by its own
  // superstructure and the ship looked like a plain slab with ribs.
  bake_mark(ren, d, rng);
  // The spine, and the bow, come after the mark: both are load-bearing lines
  // of the design and neither may be covered by a ship's heraldry.
  bake_keel(ren, d);
  bake_vertebrae(ren, d, rng);
  bake_prow(ren, d, rng);
  bake_greebles(ren, d, rng);
  bake_transom(ren, d);
  bake_registry(ren, d);
  bake_panel_lines(ren, d);
  bake_form(ren, d);
  bake_lights(ren, d, rng);
  bake_module_details(ren, d, rng);

  hf_sprite_end(ren);

  // The contour is what keeps a hull from dissolving into the starfield. It is
  // traced once here, at bake time; a damaged instance inherits it by copying
  // this sprite, so no per-hit pass ever has to reproduce it.
  hf_sprite_outline(ren, d->sprite, hf_shade(hf_faction_color(d->faction), 0.16f), HF_CONTOUR_PX);

  // And the lighting surface. Baked after the artwork because it is derived from
  // the grid rather than from the picture, and once per design rather than per
  // frame because the grid never changes — a hull that has been shot to pieces
  // keeps the same construction, and what changes is which parts of it are still
  // there, which the renderer already knows from the sprite's own alpha.
  hf_ship_bake_normal(d, ren);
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
