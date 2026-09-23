// weapons.c — see weapons.h.
#include "weapons.h"

#include "engine/gfx.h"

#include <math.h>
#include <string.h>

// The starting four. Each one exists to teach a different thing: the
// autocannon that firing is automatic, the railgun that position matters
// because the shot goes through everything in a line, the mortar that the
// destruction model is the point, and the missiles that the game will do the
// aiming for you if you let it.
// Twelve weapons. Each row is a whole weapon: the fire code below never
// special-cases an id, it only reads these numbers, so adding a thirteenth is
// a row and not a code path.
//
// The four the player starts with teach the basics. The eight that arrive as
// cards are meant to change how the ship is flown, not just how hard it hits:
// the beam wants the player to hold a line, the mines want them to lead a
// chase, the drones want them to stop thinking about one direction.
//
// `pattern` is the part of a row that decides what a volley looks like, and it
// is why the table is worth reading twice: the flak's cone, the swarm pod's
// ring and the mine layer's ripple are the same numbers game with three
// different answers to "where do the rounds go", and a player learns the
// answer long before they learn the damage figure.
const hf_weapon_def HF_WEAPONS[HF_WPN_COUNT] = {
    // ── the starting four ────────────────────────────────────────────────────
    // The autocannon is the game's metronome: one round at a time, and the
    // stream walks slowly from one side of its cone to the other, so a burst
    // laid into a swarm visibly rakes across it.
    [HF_WPN_AUTOCANNON] = {"AUTOCANNON", "AC", 0.22f, 7.0f, 620.0f, 0.85f, 0.045f, 1, HF_SPREAD_SWEEP, 0.0f, 0.0f, 0,
                           0.0f, 2.5f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 620.0f, {255, 226, 150}, HF_FIRE_NORMAL,
                           0.0f, false, HF_MOUNT_TURRET, 2.60f, HF_RARITY_COMMON, HF_PAS_FLUX, HF_WPN_EV_GATLING},
    // ── the kinetic family ──
    //
    // Rarity is the drop chance, and it is set against what the gun does rather
    // than against how it feels. The family deliberately does *not* out-damage
    // the autocannon: measured, a set of heavy guns with more damage each took
    // the player's output up far enough that large hulls died of core loss
    // instead of being chewed down to half their spars, and the harness's
    // structural check — a large hull coming apart, which is the spectacle this
    // game is for — stopped happening in any of its twelve runs. So they sit at
    // the autocannon's damage per second and differ in *how* they deliver it:
    // the gatling in a stream that has to spin up, the twins in pairs, the
    // rotary slowly and then all at once, the main gun as one heavy round.
    [HF_WPN_GATLING] = {"GATLING", "GAT", 0.12f, 2.6f, 700.0f, 0.80f, 0.075f, 1, HF_SPREAD_SWEEP, 0.0f, 0.0f, 0,
                        0.0f, 2.2f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 560.0f, {255, 232, 168}, HF_FIRE_NORMAL,
                        0.0f, false, HF_MOUNT_TURRET, 2.20f, HF_RARITY_COMMON, HF_PAS_FLUX, HF_WPN_EV_CYCLONE, 0.9f},
    // Two barrels, one trigger: the volley is a pair of heavy rounds rather
    // than one bigger round, so both can bite and a miss costs half the volley.
    [HF_WPN_TWIN_HEAVY] = {"TWIN HEAVY", "TWIN", 0.55f, 10.0f, 640.0f, 0.90f, 0.030f, 2, HF_SPREAD_RIPPLE, 0.0f, 0.0f, 0,
                           0.0f, 3.0f, HF_PROJ_SLUG, HF_PROJ_STYLE_PLAIN, 720.0f, {255, 214, 150}, HF_FIRE_NORMAL,
                           0.0f, false, HF_MOUNT_BROADSIDE, 1.60f, HF_RARITY_UNCOMMON, HF_PAS_TARGETING, HF_WPN_EV_BROADSIDE, 0.0f},
    // Rotary artillery: two seconds of spin before it is doing what it is for,
    // and the rounds are artillery rather than bullets — slower, heavier, and
    // they carry a small blast.
    [HF_WPN_ROTARY] = {"ROTARY ARTILLERY", "ROT", 0.30f, 9.0f, 520.0f, 1.10f, 0.085f, 1, HF_SPREAD_SWEEP, 0.0f, 0.0f, 0,
                       0.0f, 4.0f, HF_PROJ_SHELL, HF_PROJ_STYLE_PLAIN, 780.0f, {255, 198, 132}, HF_FIRE_NORMAL,
                       0.0f, false, HF_MOUNT_TURRET, 1.90f, HF_RARITY_RARE, HF_PAS_GANTRY, HF_WPN_EV_HAILSTORM, 2.0f},
    // The main gun. One round, a long reload, and the heaviest single hit in
    // the family — but it stops in the hull it hits. It carried `pierce 1` for
    // one round of play and that was measured as a loss: a round that goes
    // through a hull reaches the reactor and the bridge without taking the
    // structure apart on the way, and the harness's structural check went from
    // finding a large hull come apart in its runs to finding none in twelve.
    // The spectacle of a big ship breaking up is worth more than the extra hull
    // on the line, so the punch is in the damage instead.
    [HF_WPN_MAIN_GUN] = {"MAIN GUN", "MAIN", 1.80f, 48.0f, 1250.0f, 1.00f, 0.008f, 1, HF_SPREAD_LANCE, 0.0f, 0.0f, 0,
                         0.0f, 4.5f, HF_PROJ_SLUG, HF_PROJ_STYLE_LANCE, 1100.0f, {206, 232, 255}, HF_FIRE_NORMAL,
                         0.0f, false, HF_MOUNT_FIXED, 0.20f, HF_RARITY_LEGENDARY, HF_PAS_HARDENED, HF_WPN_EV_NOVA, 0.0f},

    // The railgun fires a lance: three slugs nose to tail down the same line,
    // each carrying a third of the shot. Damage is 36 rather than 34 so that
    // three rounds of 12 lose nothing to the integer truncation every hit
    // takes on the way into a module. The line ends on the first hull it meets
    // — the slugs are a burst into one ship, not a skewer through a formation.
    [HF_WPN_RAILGUN] = {"RAILGUN", "RG", 1.15f, 36.0f, 1500.0f, 0.60f, 0.010f, 3, HF_SPREAD_LANCE, 0.0f, 0.0f, 0,
                        0.0f, 3.0f, HF_PROJ_SLUG, HF_PROJ_STYLE_LANCE, 950.0f, {190, 226, 255}, HF_FIRE_NORMAL, 0.0f,
                        false, HF_MOUNT_FIXED, 0.16f, HF_RARITY_RARE, HF_PAS_TARGETING, HF_WPN_EV_LANCE},
    // The mortar is crude and lobs one shell wherever it likes, and the shell
    // drifts further off its line the longer it is in the air. It is the
    // weapon that taught the range lesson: a shell that landed exactly where
    // it was aimed made shooting from eight hundred units the same as shooting
    // from eighty.
    [HF_WPN_MORTAR] = {"HE MORTAR", "HE", 1.45f, 26.0f, 300.0f, 2.20f, 0.090f, 1, HF_SPREAD_SCATTER, 0.0f, 46.0f, 0,
                       0.0f, 5.0f, HF_PROJ_SHELL, HF_PROJ_STYLE_PLAIN, 520.0f, {255, 170, 90}, HF_FIRE_NORMAL, 0.0f,
                       false, HF_MOUNT_TURRET, 1.40f, HF_RARITY_UNCOMMON, HF_PAS_BULKHEAD, HF_WPN_EV_SIEGE},
    // A salvo is a fan: four tubes, four bearings, all of them aimed at the
    // same hull. They home, so the fan is not there to hit — it is there so
    // that a salvo reads as four missiles and not as one thick one.
    [HF_WPN_MISSILES] = {"MISSILE SALVO", "MSL", 1.80f, 12.0f, 260.0f, 3.20f, 0.26f, 4, HF_SPREAD_CONE, 0.0f, 22.0f, 0,
                         3.4f, 4.0f, HF_PROJ_MISSILE, HF_PROJ_STYLE_PLAIN, 700.0f, {255, 208, 170}, HF_FIRE_NORMAL,
                         0.0f, false, HF_MOUNT_TURRET, 2.60f, HF_RARITY_UNCOMMON, HF_PAS_GANTRY, HF_WPN_EV_SWARM_POD},

    // ── the card weapons ─────────────────────────────────────────────────────
    // Point defence spins: successive volleys land on bearings that never
    // repeat exactly, which is what a rotary mount does when it is slewing.
    [HF_WPN_PD_LASER] = {"PD LASER", "PD", 0.10f, 4.2f, 900.0f, 0.35f, 0.070f, 1, HF_SPREAD_SPIRAL, 0.0f, 0.0f, 0,
                         0.0f, 2.0f, HF_PROJ_BULLET, HF_PROJ_STYLE_NEEDLE, 340.0f, {150, 240, 255}, HF_FIRE_NORMAL,
                         0.0f, false, HF_MOUNT_OMNI, 3.15f, HF_RARITY_COMMON, HF_PAS_SHIELD, HF_WPN_EV_INTERCEPTOR},
    // The mining beam is traced, not fired, and it ends on the first hull it
    // touches — a rock, or a ship. It stops there: the cutting lance is what
    // goes through things, and it is the evolved form of this weapon.
    [HF_WPN_BEAM] = {"MINING BEAM", "BEM", 0.32f, 11.0f, 0.0f, 0.0f, 0.0f, 1, HF_SPREAD_CONE, 0.0f, 0.0f, 0, 0.0f, 0.0f,
                     HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 460.0f, {255, 140, 90}, HF_FIRE_HITSCAN, 9.0f, false,
                     HF_MOUNT_FIXED, 0.14f, HF_RARITY_RARE, HF_PAS_TARGETING, HF_WPN_EV_CUTTER},
    // The shotgun. Nine pellets dealt evenly across a 30-degree cone: the
    // spread is now the pattern rather than a random cloud, so the volley has
    // visible edges and the two outermost pellets are what kills the swarm.
    // 0.52 rather than the old 0.42 because the old cone was applied twice and
    // this one is applied once — see place_shot().
    [HF_WPN_FLAK] = {"FLAK BURST", "FLK", 0.85f, 5.5f, 520.0f, 0.42f, 0.52f, 9, HF_SPREAD_CONE, 0.0f, 0.0f, 0, 0.0f,
                     2.5f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 380.0f, {255, 200, 140}, HF_FIRE_NORMAL, 0.0f, false,
                     HF_MOUNT_TURRET, 1.50f, HF_RARITY_COMMON, HF_PAS_FLUX, HF_WPN_EV_STORM},
    // One enormous unstable bolt. Slow, so the drift has time to matter: it is
    // a siege weapon that is reliable against something that stands still.
    [HF_WPN_PLASMA] = {"PLASMA CANNON", "PLS", 2.10f, 55.0f, 380.0f, 1.60f, 0.030f, 1, HF_SPREAD_SCATTER, 0.12f,
                       78.0f, 0, 0.0f, 7.0f, HF_PROJ_SHELL, HF_PROJ_STYLE_BLOOM, 620.0f, {220, 150, 255},
                       HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_FIXED, 0.30f, HF_RARITY_LEGENDARY, HF_PAS_SHIELD,
                       HF_WPN_EV_SUNFIRE},
    [HF_WPN_ION] = {"ION CANNON", "ION", 1.60f, 18.0f, 700.0f, 1.20f, 0.025f, 1, HF_SPREAD_CONE, 0.05f, 30.0f, 0, 0.0f,
                    4.0f, HF_PROJ_SLUG, HF_PROJ_STYLE_ARC, 780.0f, {140, 190, 255}, HF_FIRE_NORMAL, 0.0f, false,
                    HF_MOUNT_FIXED, 0.25f, HF_RARITY_LEGENDARY, HF_PAS_HARDENED, HF_WPN_EV_DISRUPTOR},
    [HF_WPN_ARC] = {"ARC EMITTER", "ARC", 0.95f, 14.0f, 0.0f, 0.0f, 0.0f, 1, HF_SPREAD_CONE, 0.0f, 0.0f, 0, 0.0f, 0.0f,
                    HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 420.0f, {180, 220, 255}, HF_FIRE_CHAIN, 4.0f, false,
                    HF_MOUNT_TURRET, 2.20f, HF_RARITY_RARE, HF_PAS_FLUX, HF_WPN_EV_CROWN},
    // A mine layer leaves a queue, not a volley: the charges come out of the
    // same tube one after another and hold that order, so the line they were
    // laid in is the line the player drove.
    [HF_WPN_MINES] = {"MINE LAYER", "MNE", 1.30f, 30.0f, 40.0f, 14.0f, 0.55f, 2, HF_SPREAD_RIPPLE, 0.0f, 54.0f, 0,
                      0.0f, 5.0f, HF_PROJ_SHELL, HF_PROJ_STYLE_CHARGE, 300.0f, {255, 170, 110}, HF_FIRE_NORMAL,
                      0.0f, false, HF_MOUNT_OMNI, 3.15f, HF_RARITY_UNCOMMON, HF_PAS_GANTRY, HF_WPN_EV_MINEFIELD},
    [HF_WPN_DRONES] = {"DRONE BAY", "DRN", 2.40f, 9.0f, 700.0f, 1.10f, 0.08f, 1, HF_SPREAD_CONE, 0.0f, 0.0f, 0, 0.0f,
                       2.5f, HF_PROJ_BULLET, HF_PROJ_STYLE_DRONE, 620.0f, {200, 255, 210}, HF_FIRE_DRONE, 0.0f,
                       false, HF_MOUNT_OMNI, 3.15f, HF_RARITY_RARE, HF_PAS_BULKHEAD, HF_WPN_EV_HIVE},

    // ── evolved forms ────────────────────────────────────────────────────────
    //
    // Each is the answer to "what is this weapon for, taken seriously". The
    // gatling is the autocannon with the safety off; the lance is the railgun
    // with no reason left to stop; the hive is a drone bay that stopped
    // pretending to be a support weapon.
    //
    // An evolution is also the one place a pattern is allowed to become a
    // different pattern: a cone that closes into a sphere, a fan of four that
    // becomes a ring of nine. The escalation is meant to be visible before it
    // is countable.
    //
    // Faster than the autocannon and spinning as well as sweeping: the golden
    // angle between volleys is what makes a gatling look like a gatling rather
    // than a louder autocannon.
    [HF_WPN_EV_GATLING] = {"GATLING BATTERY", "GAT", 0.075f, 9.0f, 720.0f, 0.80f, 0.055f, 2, HF_SPREAD_SPIRAL, 0.0f,
                           0.0f, 0, 0.0f, 2.5f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 680.0f, {255, 238, 170},
                           HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_TURRET, 2.90f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE,
                           HF_EVOLVE_NONE},
    // Five rounds rather than three, at 19 each: the same 95 points of damage
    // strung out over twice the length of hull. This is the superweapon of the
    // two: the railgun's line no longer ends where the ships do, so a lance
    // battery fired into a formation comes out the far side of it.
    [HF_WPN_EV_LANCE] = {"LANCE BATTERY", "LNC", 0.85f, 95.0f, 2400.0f, 0.70f, 0.004f, 5, HF_SPREAD_LANCE, 0.0f,
                         0.0f, 0, 0.0f, 4.0f, HF_PROJ_SLUG, HF_PROJ_STYLE_LANCE, 1400.0f, {214, 240, 255},
                         HF_FIRE_NORMAL, 0.0f, true, HF_MOUNT_FIXED, 0.20f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE,
                         HF_EVOLVE_NONE},
    [HF_WPN_EV_SIEGE] = {"SIEGE MORTAR", "SGE", 0.95f, 50.0f, 340.0f, 2.40f, 0.09f, 1, HF_SPREAD_SCATTER, 0.13f,
                         96.0f, 0, 0.0f, 7.0f, HF_PROJ_SHELL, HF_PROJ_STYLE_PLAIN, 700.0f, {255, 186, 96},
                         HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_TURRET, 1.60f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE,
                         HF_EVOLVE_NONE},
    // The salvo stops aiming forward and clears the tubes in every direction
    // at once. Nine homing missiles thrown outward and then turning in is the
    // most legible escalation in the table.
    [HF_WPN_EV_SWARM_POD] = {"SWARM POD", "POD", 1.35f, 16.0f, 280.0f, 3.40f, 0.75f, 9, HF_SPREAD_RING, 0.0f, 26.0f, 0,
                             4.6f, 4.0f, HF_PROJ_MISSILE, HF_PROJ_STYLE_PLAIN, 820.0f, {255, 216, 180},
                             HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_TURRET, 3.14f, HF_RARITY_LEGENDARY,
                             HF_EVOLVE_NONE, HF_EVOLVE_NONE},
    // Two barrels, two rings, counter-phased: the grid fills the space around
    // the hull instead of tracking one approach.
    [HF_WPN_EV_INTERCEPTOR] = {"INTERCEPTOR GRID", "INT", 0.07f, 9.0f, 1000.0f, 0.40f, 0.080f, 2, HF_SPREAD_STAR,
                               0.0f, 0.0f, 0, 0.0f, 2.2f, HF_PROJ_BULLET, HF_PROJ_STYLE_NEEDLE, 540.0f,
                               {170, 250, 255}, HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_OMNI, 3.14f,
                               HF_RARITY_LEGENDARY, HF_EVOLVE_NONE, HF_EVOLVE_NONE},
    // The one true laser: the mining beam taken to its conclusion, and the
    // second of the game's two superweapons. It does not stop at the first
    // hull, or the fifth — it draws its line through the whole formation and
    // everything on that line takes it.
    [HF_WPN_EV_CUTTER] = {"CUTTING LANCE", "CUT", 0.26f, 30.0f, 0.0f, 0.0f, 0.0f, 1, HF_SPREAD_CONE, 0.0f, 0.0f, 0,
                          0.0f, 0.0f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 720.0f, {255, 160, 110}, HF_FIRE_HITSCAN,
                          15.0f, true, HF_MOUNT_FIXED, 0.20f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE, HF_EVOLVE_NONE},
    // The flak cone closes into a sphere: sixteen shrapnel rounds on
    // thirty-two bearings, two rings at two radii. Nothing survives standing
    // next to it, and nothing about it is aimed any more.
    [HF_WPN_EV_STORM] = {"SHRAPNEL STORM", "STM", 0.60f, 8.0f, 560.0f, 0.50f, 0.62f, 16, HF_SPREAD_STAR, 0.0f, 0.0f,
                         0, 0.0f, 2.6f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 460.0f, {255, 214, 160},
                         HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_TURRET, 1.50f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE,
                         HF_EVOLVE_NONE},
    [HF_WPN_EV_SUNFIRE] = {"SUNFIRE CANNON", "SUN", 1.70f, 105.0f, 420.0f, 1.80f, 0.030f, 1, HF_SPREAD_SCATTER, 0.14f,
                           140.0f, 0, 0.0f, 9.0f, HF_PROJ_SHELL, HF_PROJ_STYLE_BLOOM, 720.0f, {255, 190, 120},
                           HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_FIXED, 0.42f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE,
                           HF_EVOLVE_NONE},
    [HF_WPN_EV_DISRUPTOR] = {"DISRUPTOR ARRAY", "DIS", 1.10f, 40.0f, 820.0f, 1.30f, 0.020f, 1, HF_SPREAD_CONE, 0.06f,
                             52.0f, 0, 0.0f, 5.0f, HF_PROJ_SLUG, HF_PROJ_STYLE_ARC, 900.0f, {160, 210, 255},
                             HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_FIXED, 0.30f, HF_RARITY_LEGENDARY,
                             HF_EVOLVE_NONE, HF_EVOLVE_NONE},
    [HF_WPN_EV_CROWN] = {"TESLA CROWN", "TSC", 0.62f, 26.0f, 0.0f, 0.0f, 0.0f, 1, HF_SPREAD_CONE, 0.0f, 0.0f, 0, 0.0f,
                         0.0f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 560.0f, {200, 220, 255}, HF_FIRE_CHAIN, 9.0f,
                         false, HF_MOUNT_TURRET, 2.60f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE, HF_EVOLVE_NONE},
    // Four charges instead of two, laid in a longer line, which is what turns
    // a trail of mines into a wall of them.
    [HF_WPN_EV_MINEFIELD] = {"MINEFIELD PROJECTOR", "MNF", 0.80f, 46.0f, 60.0f, 16.0f, 0.85f, 4, HF_SPREAD_RIPPLE,
                             0.0f, 78.0f, 0, 0.0f, 6.0f, HF_PROJ_SHELL, HF_PROJ_STYLE_CHARGE, 380.0f,
                             {255, 190, 130}, HF_FIRE_NORMAL, 0.0f, false, HF_MOUNT_OMNI, 3.14f,
                             HF_RARITY_LEGENDARY, HF_EVOLVE_NONE, HF_EVOLVE_NONE},
    [HF_WPN_EV_HIVE] = {"DRONE HIVE", "HVE", 1.60f, 17.0f, 760.0f, 1.20f, 0.05f, 2, HF_SPREAD_CONE, 0.0f, 0.0f, 0,
                        0.0f, 2.8f, HF_PROJ_BULLET, HF_PROJ_STYLE_DRONE, 700.0f, {210, 255, 220}, HF_FIRE_DRONE,
                        0.0f, false, HF_MOUNT_OMNI, 3.14f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE, HF_EVOLVE_NONE},
    // ── the kinetic family, evolved ──
    // Each is its base with the thing the base was holding back removed: the
    // cyclone fires the gatling's round twice as fast and spins up in half the
    // time, the broadside turns two barrels into four, the hailstorm drops
    // artillery while it is still spinning, and the nova is the main gun with
    // the reload taken out of it.
    [HF_WPN_EV_CYCLONE] = {"CYCLONE", "CYC", 0.07f, 3.0f, 760.0f, 0.80f, 0.070f, 1, HF_SPREAD_SWEEP, 0.0f, 0.0f, 0,
                           0.0f, 2.2f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 620.0f, {255, 240, 190}, HF_FIRE_NORMAL,
                           0.0f, false, HF_MOUNT_TURRET, 2.40f, HF_RARITY_COMMON, HF_EVOLVE_NONE, HF_EVOLVE_NONE, 0.45f},
    [HF_WPN_EV_BROADSIDE] = {"BROADSIDE", "BRD", 0.42f, 11.0f, 680.0f, 0.95f, 0.055f, 4, HF_SPREAD_RIPPLE, 0.0f, 0.0f, 0,
                             0.0f, 3.2f, HF_PROJ_SLUG, HF_PROJ_STYLE_PLAIN, 780.0f, {255, 220, 158}, HF_FIRE_NORMAL,
                             0.0f, false, HF_MOUNT_TURRET, 1.90f, HF_RARITY_UNCOMMON, HF_EVOLVE_NONE, HF_EVOLVE_NONE, 0.0f},
    [HF_WPN_EV_HAILSTORM] = {"HAILSTORM", "HAI", 0.18f, 10.0f, 560.0f, 1.15f, 0.080f, 1, HF_SPREAD_SWEEP, 0.0f, 0.0f, 0,
                             0.0f, 4.2f, HF_PROJ_SHELL, HF_PROJ_STYLE_PLAIN, 860.0f, {255, 204, 140}, HF_FIRE_NORMAL,
                             0.0f, false, HF_MOUNT_TURRET, 2.10f, HF_RARITY_RARE, HF_EVOLVE_NONE, HF_EVOLVE_NONE, 0.85f},
    [HF_WPN_EV_NOVA] = {"NOVA GUN", "NOVA", 1.10f, 56.0f, 1400.0f, 1.05f, 0.006f, 1, HF_SPREAD_LANCE, 0.0f, 20.0f, 2,
                        0.0f, 5.0f, HF_PROJ_SLUG, HF_PROJ_STYLE_LANCE, 1200.0f, {214, 238, 255}, HF_FIRE_NORMAL,
                        0.0f, false, HF_MOUNT_FIXED, 0.24f, HF_RARITY_LEGENDARY, HF_EVOLVE_NONE, HF_EVOLVE_NONE, 0.0f},
};

// How much slop each mount adds on top of whatever the pattern asked for.
//
// These are added to the pattern's own spread, not multiplied into it. The
// first version of this multiplied, and it quietly deleted the flak's cone: a
// fixed mount is meant to shoot straighter than a turret, not to turn a
// shotgun into a rifle. The claim being made is only that two identical guns
// group differently depending on how they are bolted on.
static const float MOUNT_SLOP[HF_MOUNT_COUNT] = {
    0.004f, // FIXED: bolted down the hull's axis; what it hits is where the player pointed
    0.018f, // TURRET: always a little behind the target it is swinging onto
    0.035f, // OMNI: point defence, spraying at whatever came closest
};

float hf_weapon_mount_jitter(uint8_t mount) { return mount < HF_MOUNT_COUNT ? MOUNT_SLOP[mount] : MOUNT_SLOP[1]; }

int hf_weapon_pierce(const hf_weapon_def *def) {
  // The superweapons are the only weapons that ignore what is in front of them.
  // Everything else stops on the hull it hit: a round that carries on through a
  // frigate and into the one behind it is a round whose damage cannot be read
  // off the screen, because the player never sees which ship took what.
  return def->pierces_hulls ? HF_PIERCE_ALL : def->pierce;
}

float hf_weapon_reach(const hf_weapon_def *def) {
  if (!def) return 0.0f;
  const float speed = def->speed > 1.0f ? def->speed : 1.0f;
  return speed * (def->life > 0.0f ? def->life : 2.0f);
}

int hf_weapon_pellets(const hf_weapon *w) {
  const hf_weapon_def *d = &HF_WEAPONS[w->id];
  // Extra rounds every other level for the multi-shot weapons. A ripple of
  // separate charges — mines — grows the same way; a lance does not, because
  // its queue is one shot's damage strung out and more rounds would be more
  // damage rather than a longer line.
  if (d->pattern == HF_SPREAD_LANCE) return d->pellets + (w->level - 1) / 2;
  return d->pellets + (d->pellets > 1 ? (w->level - 1) / 2 : 0);
}

float hf_weapon_damage(const hf_weapon *w) {
  const hf_weapon_def *d = &HF_WEAPONS[w->id];
  // Linear, deliberately: exponential upgrades make the early levels feel like
  // nothing and the late ones like everything.
  float dmg = d->damage * (1.0f + 0.42f * (float)(w->level - 1));
  // A lance is one blow, not a burst: the queue is that blow strung out, so it
  // carries the total between its rounds however long the queue gets. Every
  // other pattern's rounds are independent and each carries the full figure.
  if (d->pattern == HF_SPREAD_LANCE) {
    const int n = hf_weapon_pellets(w);
    if (n > 1) dmg /= (float)n;
  }
  return dmg;
}

bool hf_weapon_add_mod(hf_weapon *w, uint8_t mod) {
  if (!w || mod >= HF_WMOD_COUNT) return false;
  if (w->mods[mod] >= HF_WMOD_MAX_LEVEL) return false;
  w->mods[mod]++;
  return true;
}

// Five mods, in the order the enum lists them, with the colours they are drawn
// in on the card and on the mount that carries one. The two "profile" mods are
// cold colours and the three that act on the hull are warm, so which half of the
// system a card belongs to is readable before its name is.
const hf_wmod_def HF_WMODS[HF_WMOD_COUNT] = {
  {"MINI BLAST", "the round bursts where it lands", {255, 150, 70}},
  {"PENETRATOR", "and goes on through the plate", {150, 190, 235}},
  {"INCENDIARY", "sets the module it hit alight", {245, 120, 55}},
  {"SHRAPNEL", "throws fragments into the hull beside", {220, 205, 140}},
  {"ELECTRIC", "arcs into the next module along", {120, 215, 235}},
};

bool hf_mount_in_arc(uint8_t mount, float off, float arc) {
  if (arc <= 0.0f) return false;
  if (mount == HF_MOUNT_BROADSIDE) {
    // Within `arc` of either beam. The first version of this took "anything
    // abeam" to mean "anything but straight ahead", which made a barbette able
    // to shoot out of its own stern as well — a sector that covers three
    // quarters of the compass is not a broadside, it is a turret with an excuse.
    return fabsf(fabsf(off) - 1.57079633f) <= arc;
  }
  return fabsf(off) <= arc;
}

bool hf_fit_is_broadside(const hf_weapon *weapons, int n) {
  for (int i = 0; i < n; i++) {
    if (weapons[i].id >= HF_WPN_COUNT) continue;
    if (HF_WEAPONS[weapons[i].id].mount == HF_MOUNT_BROADSIDE) return true;
  }
  return false;
}

uint16_t hf_weapon_all_mods(const hf_weapon *w) {
  if (!w) return 0;
  uint16_t packed = 0;
  for (int m = 0; m < HF_WMOD_COUNT; m++) packed |= (uint16_t)(w->mods[m] & 0x3u) << (2 * m);
  return packed;
}

uint8_t hf_weapon_mod_mask(const hf_weapon *w) {
  if (!w) return 0;
  return (uint8_t)(HF_WMOD_PACK(w, HF_WMOD_INCENDIARY) | HF_WMOD_PACK(w, HF_WMOD_SHRAPNEL) |
                   HF_WMOD_PACK(w, HF_WMOD_ELECTRIC));
}

float hf_weapon_cooldown(const hf_weapon *w) {
  const hf_weapon_def *d = &HF_WEAPONS[w->id];
  // Fire rate improves, but never past half the base time — otherwise the
  // autocannon outscales everything and the choice stops mattering.
  const float k = 1.0f - 0.5f * (float)(w->level - 1) / (float)(HF_WEAPON_MAX_LEVEL - 1);
  // ...and a gun whose barrels are turning fires faster than one whose are not.
  // The factor is capped at a little over half the interval, so a fully spun
  // rotary is quick but never a laser: what the player bought with the spin-up
  // is rate, not a different weapon.
  const float spun = (d->spin_up > 0.0f) ? (1.0f - 0.55f * w->spin) : 1.0f;
  return d->cooldown * k * spun;
}

// The spin itself: up while the gun is firing, down while it is not.
//
// Called from the weapon tick, before the cooldown is checked, so that a gun
// which has just fired counts as firing — the alternative is a rotary that
// never leaves its first round behind.
void hf_weapon_spin_tick(hf_weapon *w, float dt, bool firing) {
  const hf_weapon_def *d = &HF_WEAPONS[w->id];
  if (!w || d->spin_up <= 0.0f) return;
  // Falling is slower than rising, and deliberately: a rotary that has been
  // quiet for a moment should still be half up to speed, or the weapon is
  // unusable in the stop-start fighting this game is made of.
  const float rate = firing ? (1.0f / d->spin_up) : (1.0f / (d->spin_up * 2.6f));
  w->spin += firing ? rate * dt : -rate * dt;
  if (w->spin > 1.0f) w->spin = 1.0f;
  if (w->spin < 0.0f) w->spin = 0.0f;
}

// The voice each weapon fires with.
//
// The battle layer used to index the sound table with the weapon id directly,
// which was right for the twelve base weapons and wrong for every evolved one:
// id 12 is the impact sound, id 19 is the level-up chime, and the last two are
// past the end of the sound table and played nothing at all. An evolved weapon
// now reuses its base weapon's voice — the escalation is already in the
// cadence and the weight, and twelve more synthesiser rows would be twelve
// more chances for one of them to be silent.
static const uint8_t WEAPON_VOICE[HF_WPN_COUNT] = {
    [HF_WPN_AUTOCANNON] = HF_SND_SHOT_AUTOCANNON, [HF_WPN_RAILGUN] = HF_SND_SHOT_RAILGUN,
    [HF_WPN_MORTAR] = HF_SND_SHOT_MORTAR,         [HF_WPN_MISSILES] = HF_SND_SHOT_MISSILE,
    [HF_WPN_PD_LASER] = HF_SND_SHOT_PD,           [HF_WPN_BEAM] = HF_SND_SHOT_BEAM,
    [HF_WPN_FLAK] = HF_SND_SHOT_FLAK,             [HF_WPN_PLASMA] = HF_SND_SHOT_PLASMA,
    [HF_WPN_ION] = HF_SND_SHOT_ION,               [HF_WPN_ARC] = HF_SND_SHOT_ARC,
    [HF_WPN_MINES] = HF_SND_SHOT_MINE,            [HF_WPN_DRONES] = HF_SND_SHOT_DRONE,
    [HF_WPN_EV_GATLING] = HF_SND_SHOT_AUTOCANNON, [HF_WPN_EV_LANCE] = HF_SND_SHOT_RAILGUN,
    [HF_WPN_EV_SIEGE] = HF_SND_SHOT_MORTAR,       [HF_WPN_EV_SWARM_POD] = HF_SND_SHOT_MISSILE,
    [HF_WPN_EV_INTERCEPTOR] = HF_SND_SHOT_PD,     [HF_WPN_EV_CUTTER] = HF_SND_SHOT_BEAM,
    [HF_WPN_EV_STORM] = HF_SND_SHOT_FLAK,         [HF_WPN_EV_SUNFIRE] = HF_SND_SHOT_PLASMA,
    [HF_WPN_EV_DISRUPTOR] = HF_SND_SHOT_ION,      [HF_WPN_EV_CROWN] = HF_SND_SHOT_ARC,
    [HF_WPN_EV_MINEFIELD] = HF_SND_SHOT_MINE,     [HF_WPN_EV_HIVE] = HF_SND_SHOT_DRONE,
};

hf_snd_id hf_weapon_sound(uint8_t id) {
  if (id >= HF_WPN_COUNT) return HF_SND_SHOT_AUTOCANNON;
  return (hf_snd_id)WEAPON_VOICE[id];
}

void hf_weapon_init(hf_weapon *w, hf_weapon_id id) {
  memset(w, 0, sizeof *w);
  w->id = (uint8_t)id;
  w->level = 1;
  w->cd = 0.0f;
  w->aim = -1.5707963f; // nose up
}

// Finds the ship's hardpoints in local space, so rounds leave the barrels the
// artwork actually draws. Falls back to the nose when a hull has lost them all.
static int collect_muzzles(const hf_ship *owner, float *xs, float *ys, int cap) {
  const hf_ship_design *d = owner->design;
  int n = 0;
  for (int i = 0; i < d->n_mods && n < cap; i++) {
    if (d->mods[i].kind != HF_CELL_WEAPON) continue;
    if (!owner->alive[i]) continue;
    xs[n] = d->mods[i].wx;
    ys[n] = d->mods[i].wy;
    n++;
  }
  if (n == 0) {
    xs[0] = 0.0f;
    ys[0] = -d->length * 0.5f;
    n = 1;
  }
  return n;
}

// Where to aim so the round and the target arrive together.
//
// Three fixed-point iterations are plenty: the flight time is short, and each
// pass converges quickly because the correction is small compared to the
// distance. Returns the intercept point through `ox, oy`.
static void lead_target(float sx, float sy, float tx, float ty, float tvx, float tvy, float speed, float *ox,
                        float *oy) {
  *ox = tx;
  *oy = ty;
  for (int i = 0; i < 3; i++) {
    const float dx = *ox - sx, dy = *oy - sy;
    const float t = sqrtf(dx * dx + dy * dy) / speed;
    *ox = tx + tvx * t;
    *oy = ty + tvy * t;
  }
}

// Where one round of a volley goes, relative to the line the gun is aiming
// down. Angles are radians off that line, `ahead` is world units along it, and
// `speed` scales the round's muzzle velocity.
typedef struct {
  float angle;
  float ahead;
  float speed;
} hf_shot_place;

// The pattern, in one place.
//
// Until this existed the only pattern in the game was "a random offset inside
// a cone", and it was applied twice for any weapon with more than one pellet —
// `hf_rng_spread(rng, spread) + hf_rng_spread(rng, spread)` — which widened
// the flak's already-wide cone by about a factor of root two and did the same
// to every other multi-shot gun. The stray `* (pellets > 1 ? 1.0f : 1.0f)` on
// the line above it is what that leftover was meant to become. Both are gone:
// each pattern now states its own geometry, the cone is dealt evenly instead
// of sampled twice, and the flak's declared half-angle is the half-angle it
// actually fires.
//
// Everything here is driven by the volley's `hf_rng` or by the weapon's own
// volley counter, which is simulation state. Nothing reads a clock, so the
// same seed produces the same stream of fire and the same frame.
//
// `phase` is drawn once per volley, not once per round. That distinction is
// the whole difference between a ring and a scatter: a ring is a shape, and a
// shape cannot be assembled from nine independently chosen starting points.
// The first version of this drew the phase inside the per-round call and
// produced a volley that merely looked random in every direction at once.
static void place_shot(hf_shot_place *out, const hf_weapon_def *d, const hf_weapon *w, int p, int pellets,
                       float spread, float phase, hf_rng *rng) {
  out->angle = 0.0f;
  out->ahead = 0.0f;
  out->speed = 1.0f;

  switch ((hf_spread_pattern)d->pattern) {
    case HF_SPREAD_CONE: {
      // Dealt across the cone, innermost pellet first, so the fan is even
      // rather than centre-weighted. A single-pellet weapon has no fan to deal
      // and gets the old random-offset cone instead.
      if (pellets > 1) {
        out->angle = spread * (2.0f * (float)p / (float)(pellets - 1) - 1.0f);
      } else {
        out->angle = hf_rng_spread(rng, spread);
      }
      // A little jitter on top, or a nine-pellet fan reads as a ruler — but
      // less than half a step, so the fan stays a fan and the outermost
      // pellets stay the outermost pellets.
      const float step = pellets > 1 ? 2.0f * spread / (float)(pellets - 1) : spread;
      out->angle += hf_rng_spread(rng, step * 0.35f);
      break;
    }
    case HF_SPREAD_RING: {
      out->angle = phase + 6.2831853f * (float)p / (float)pellets;
      break;
    }
    case HF_SPREAD_STAR: {
      const float step = 6.2831853f / (float)pellets;
      out->angle = phase + step * (float)p;
      if (p & 1) {
        // The second ring lands between the first ring's bearings and travels
        // slower, so it reads as an inner ring rather than as a second volley
        // that happens to be late.
        out->angle += step * 0.5f;
        out->speed = 0.62f;
      }
      break;
    }
    case HF_SPREAD_SPIRAL: {
      // The golden angle between volleys: successive shots land on bearings
      // that never repeat and never clump, which is what a spinning barrel
      // does to a stream of fire.
      const float phase = 2.3999632f * (float)w->volleys;
      out->angle = spread * sinf(phase + 0.35f * (float)p);
      break;
    }
    case HF_SPREAD_SWEEP: {
      // A slow walk from one edge of the cone to the other and back: about ten
      // volleys each way, which at the autocannon's cadence is a traverse the
      // eye can follow instead of a vibration.
      const float phase = 0.62f * (float)w->volleys;
      out->angle = spread * sinf(phase + 0.30f * (float)p);
      break;
    }
    case HF_SPREAD_RIPPLE:
    case HF_SPREAD_LANCE: {
      // A queue down the firing line. The gap is a distance rather than a
      // delay, so the line keeps its spacing however fast the rounds are and
      // stays a line in flight; each round is a little slower than the one
      // ahead of it, so the queue stretches rather than staying rigid, and the
      // last one is visibly the last.
      out->ahead = (float)p * (14.0f + d->radius * 2.0f);
      out->speed = 1.0f - 0.05f * (float)p;
      out->angle = hf_rng_spread(rng, spread);
      break;
    }
    case HF_SPREAD_SCATTER:
    default: {
      // No pattern at all, and a speed spread as well: a crude weapon's
      // rounds do not even agree on how fast they are going.
      out->angle = hf_rng_spread(rng, spread);
      out->speed = hf_rng_range(rng, 0.93f, 1.07f);
      break;
    }
  }
}

hf_fire_mode hf_weapon_try_fire(hf_weapon *w, hf_proj_pool *pool, const hf_ship *owner, float tx, float ty, float tvx,
                                float tvy, bool has_target, hf_rng *rng, bool *did_fire) {
  const hf_weapon_def *def = &HF_WEAPONS[w->id];
  if (did_fire) *did_fire = false;
  if (w->cd > 0.0f) return HF_FIRE_NORMAL;

  if (!has_target) {
    // Nothing in range: hold fire rather than spraying at nothing. The barrel
    // keeps pointing where the hull points.
    w->aim = owner->rot - 1.5707963f;
    return HF_FIRE_NORMAL;
  }

  // Out of range is the same as no target, but the gun still tracks it.
  const float dx0 = tx - owner->x, dy0 = ty - owner->y;
  if (dx0 * dx0 + dy0 * dy0 > def->range * def->range) {
    w->aim = atan2f(dy0, dx0);
    return HF_FIRE_NORMAL;
  }

  // Where the round should actually be sent. A homing round does not need this
  // — it will find the target anyway — and neither does a mortar, whose blast
  // is the point; leading them would only add error to weapons that already
  // forgive it.
  float aim_x = tx, aim_y = ty;
  if (def->homing <= 0.0f && def->blast <= 0.0f) {
    lead_target(owner->x, owner->y, tx, ty, tvx, tvy, def->speed, &aim_x, &aim_y);
  }

  // The barrel still points at the target itself: it looks wrong for a turret
  // to aim at empty space, even when that is where the round is going.
  w->aim = atan2f(ty - owner->y, tx - owner->x);
  w->cd = hf_weapon_cooldown(w);
  if (did_fire) *did_fire = true;
  w->recoil = 1.0f;
  w->flash = 1.0f;

  // Weapons that are not a projectile: the battle layer resolves these against
  // the enemy list, which this function has no access to and should not.
  if (def->mode != HF_FIRE_NORMAL) return (hf_fire_mode)def->mode;

  float mx[HF_MOD_MAX], my[HF_MOD_MAX];
  const int n_muzzles = collect_muzzles(owner, mx, my, HF_MOD_MAX);
  const int pellets = hf_weapon_pellets(w);
  const float damage = hf_weapon_damage(w);
  // The pattern's own cone. The mount's error is added to the finished volley
  // rather than folded in here: a mount points the whole volley, not each
  // round, and folding it in would widen a ring's radius — which is not an
  // error, it is the shape.
  const float spread = def->spread_rad;
  const float wobble = hf_rng_spread(rng, hf_weapon_mount_jitter(def->mount));
  // A queue leaves one barrel — it is one shot — while a volley deals its
  // rounds across the hardpoints so a two-gun hull fires from both.
  const bool queue = (def->pattern == HF_SPREAD_RIPPLE || def->pattern == HF_SPREAD_LANCE);
  const int barrel = queue ? (int)(w->volleys % (uint32_t)n_muzzles) : 0;
  // Where a ring or a star starts, drawn once for the volley. Load-bearing for
  // the shape: see place_shot().
  const float phase = hf_rng_range(rng, 0.0f, 6.2831853f);

  const float cr = cosf(owner->rot), sr = sinf(owner->rot);

  for (int p = 0; p < pellets; p++) {
    // Rounds alternate between hardpoints, so a two-gun hull visibly fires
    // from both rather than from one point twice.
    const int m = queue ? barrel : p % n_muzzles;
    const float ox = mx[m] * cr - my[m] * sr;
    const float oy = mx[m] * sr + my[m] * cr;

    // Aim from the muzzle, not the centre: on a long hull the difference is
    // the difference between hitting and missing at close range.
    float ang = atan2f(aim_y - (owner->y + oy), aim_x - (owner->x + ox));
    hf_shot_place place;
    place_shot(&place, def, w, p, pellets, spread, phase, rng);
    ang += place.angle + wobble;

    hf_proj proto;
    memset(&proto, 0, sizeof proto);
    // A queue round starts further down the line it is about to travel, so the
    // queue exists from the first frame rather than assembling itself.
    proto.x = owner->x + ox + cosf(ang) * place.ahead;
    proto.y = owner->y + oy + sinf(ang) * place.ahead;
    proto.vx = cosf(ang) * def->speed * place.speed;
    proto.vy = sinf(ang) * def->speed * place.speed;
    proto.life = def->life * hf_rng_range(rng, 0.92f, 1.08f);
    proto.damage = damage;
    proto.radius = def->radius;
    // A wider burst and a deeper bite are properties of the round, so they are
    // settled here, once, where the rest of the volley's profile is settled.
    // A mini-blast on a gun that already bursts widens it rather than replacing
    // it, and a penetrator adds a hull to whatever the round already passes
    // through.
    proto.blast = def->blast + (float)w->mods[HF_WMOD_MINI_BLAST] * (def->blast > 0.0f ? 14.0f : 26.0f);
    proto.homing = def->homing;
    proto.pierce = (int8_t)(hf_weapon_pierce(def) + w->mods[HF_WMOD_PENETRATOR]);
    proto.from_player = 1;
    proto.weapon = w->id;
    proto.mods = hf_weapon_mod_mask(w);
    proto.kind = (uint8_t)def->kind;
    proto.style = def->style;
    proto.target = -1;
    proto.color = hf_rgb(def->rgb[0], def->rgb[1], def->rgb[2]);
    // Dispersion is drawn here, once, rather than applied per tick: the round
    // then curves the same way whichever machine replays the run.
    if (def->dispersion > 0.0f) {
      const float side = hf_rng_chance(rng, 0.5f) ? -1.0f : 1.0f;
      proto.drift = def->dispersion * side * hf_rng_range(rng, 0.6f, 1.4f);
    }

    hf_proj *live = hf_proj_spawn(pool, &proto);
    if (!live) break;
    // The owner's own motion is added after the fact so that the shot keeps
    // its speed relative to the ship, which is what makes firing while
    // thrusting feel right.
    live->vx += owner->vx;
    live->vy += owner->vy;
  }

  w->muzzle = (uint8_t)barrel;
  w->volleys++;
  return HF_FIRE_NORMAL;
}

void hf_weapon_muzzle(const hf_weapon *w, const hf_ship *owner, float *ox, float *oy) {
  (void)w;
  float mx[HF_MOD_MAX], my[HF_MOD_MAX];
  const int n = collect_muzzles(owner, mx, my, HF_MOD_MAX);
  const float cr = cosf(owner->rot), sr = sinf(owner->rot);
  *ox = owner->x + (mx[0] * cr - my[0] * sr);
  *oy = owner->y + (mx[0] * sr + my[0] * cr);
  (void)n;
}

// ── rarity ───────────────────────────────────────────────────────────────────

const char *hf_rarity_name(hf_rarity r) {
  static const char *N[HF_RARITY_COUNT] = {"COMMON", "UNCOMMON", "RARE", "LEGENDARY"};
  return (r >= 0 && r < HF_RARITY_COUNT) ? N[r] : "?";
}

SDL_FColor hf_rarity_color(hf_rarity r) {
  switch (r) {
    case HF_RARITY_UNCOMMON: return hf_rgb(120, 220, 130);
    case HF_RARITY_RARE: return hf_rgb(110, 180, 255);
    case HF_RARITY_LEGENDARY: return hf_rgb(255, 186, 70);
    default: return hf_rgb(198, 204, 216);
  }
}

float hf_rarity_weight(hf_rarity r) {
  // Steeply thinning: a legendary should feel like an event, and the luck stat
  // has to have something to bite on or it is just a number on a card.
  static const float W[HF_RARITY_COUNT] = {62.0f, 26.0f, 9.6f, 2.4f};
  return (r >= 0 && r < HF_RARITY_COUNT) ? W[r] : 0.0f;
}

// ── evolution ────────────────────────────────────────────────────────────────

uint8_t hf_weapon_evolution_of(uint8_t id) {
  if (id >= HF_WPN_BASE_COUNT) return HF_WPN_COUNT;
  return HF_WEAPONS[id].evolves_into;
}

uint8_t hf_weapon_evolution_passive(uint8_t id) {
  if (id >= HF_WPN_BASE_COUNT) return HF_EVOLVE_NONE;
  return HF_WEAPONS[id].evolve_passive;
}

bool hf_weapon_evolution_ready(uint8_t id, int weapon_level, const uint8_t *passive_levels) {
  if (id >= HF_WPN_BASE_COUNT) return false;
  const hf_weapon_def *d = &HF_WEAPONS[id];
  if (d->evolves_into >= HF_WPN_COUNT) return false;
  if (d->evolve_passive == HF_EVOLVE_NONE || d->evolve_passive >= HF_PAS_COUNT) return false;
  if (weapon_level < HF_WEAPON_MAX_LEVEL) return false;
  // The passive has to be maxed too, not merely taken. That is what makes a
  // build a plan rather than a pile: the player has to decide early which
  // evolution they are aiming at and spend cards on it.
  return passive_levels[d->evolve_passive] >= 5;
}

hf_rarity hf_weapon_rarity(uint8_t id) {
  if (id >= HF_WPN_COUNT) return HF_RARITY_COMMON;
  // Evolved weapons sit above the top tier: a drop that turns into one has to
  // read as better than any legendary, because it is.
  return HF_WEAPONS[id].rarity;
}
