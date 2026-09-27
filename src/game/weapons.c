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
// The four the player starts with teach the basics. The eight that arrived from
// the drop pool change how the ship is flown, not just how hard it hits: the beam
// wants the player to hold a line, the mines want them to lead a chase, the
// drones want them to stop thinking about one direction.
//
// `pattern` is the part of a row that decides what a volley looks like, and it
// is why the table is worth reading twice: the flak's cone, the swarm pod's
// ring and the mine layer's ripple are the same numbers game with three
// different answers to "where do the rounds go", and a player learns the
// answer long before they learn the damage figure.
const hf_weapon_def HF_WEAPONS[HF_WPN_COUNT] = {
    // ── the starting four ────────────────────────────────────────────────────
    // The autocannon is Filia's main gun and the game's metronome, and it is a
    // *naval* gun rather than a machine gun: it fires slowly, its pair of barrels
    // alternate, and what leaves them is a shell that bursts where it lands
    // rather than a round that has to hit. That last part is the whole reason it
    // can be the only gun in a battleship's turret — a slow-firing gun that
    // misses is a gun that does nothing, and a burst does not care whether the
    // barrel was a metre to the left.
    [HF_WPN_AUTOCANNON] = {"AUTOCANNON", "AC", 0.90f, 60.0f, 460.0f, 1.65f, 0.025f, 1, HF_SPREAD_CONE, 0.0f, 45.0f, 0,
                           0.0f, 3.4f, HF_PROJ_SHELL, HF_PROJ_STYLE_PLAIN, 640.0f, {255, 214, 150}, HF_FIRE_NORMAL,
                           0.0f, false, HF_MOUNT_TURRET, 2.60f, HF_RARITY_COMMON, HF_PAS_FLUX, HF_WPN_EV_GATLING, 0.0f,
                           2.20f, 2, 26.0f},
    // The machine gun in a barbette: small, quick, and mounted so lightly that it
    // is already on the target. Short-ranged on purpose — it is the gun a capital
    // keeps for what gets past the turret.
    [HF_WPN_MG] = {"MACHINE GUN", "MG", 0.09f, 5.0f, 520.0f, 1.05f, 0.070f, 1, HF_SPREAD_SWEEP, 0.0f, 0.0f, 0,
                   0.0f, 1.6f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 640.0f, {255, 242, 196}, HF_FIRE_NORMAL,
                   0.0f, false, HF_MOUNT_TURRET, 1.15f, HF_RARITY_COMMON, HF_PAS_FLUX, HF_WPN_EV_CYCLONE, 0.0f,
                   5.00f, 1, 0.0f},
    // The blaster: what everything in this sky shoots with that is not the
    // player. A bolt of light rather than a round — fast, flat, and nothing for a
    // plate to turn away, because a ricochet needs something solid to bounce.
    [HF_WPN_BLASTER] = {"BLASTER", "BLST", 0.55f, 12.0f, 430.0f, 1.00f, 0.020f, 1, HF_SPREAD_CONE, 0.0f, 0.0f, 0,
                        0.0f, 2.6f, HF_PROJ_BOLT, HF_PROJ_STYLE_ARC, 720.0f, {150, 220, 255}, HF_FIRE_NORMAL,
                        0.0f, false, HF_MOUNT_TURRET, 2.80f, HF_RARITY_COMMON, HF_PAS_FLUX, HF_WPN_EV_LANCE, 0.0f,
                        1.60f, 1, 0.0f},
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

    // ── the eight that came from the drop pool ───────────────────────────────
    // Nothing drops a weapon now, so a player meets these only where a hull is
    // drawn carrying one. The rows are kept whole: the mount picker installs any
    // row in this table, and the table is what a source of weapons would hand
    // over.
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
    // An anti-aircraft burst: dense rather than wide, because what it is for is
    // one small fast thing rather than a formation of them. Measured against a
    // weaving aircraft it used to land 15.6 damage a second against an
    // autocannon's 20.0 — a gun whose whole job is aircraft and which loses to a
    // general-purpose one is a gun nobody has a reason to fit.
    [HF_WPN_FLAK] = {"FLAK BURST", "FLK", 0.85f, 8.5f, 520.0f, 0.42f, 0.30f, 9, HF_SPREAD_CONE, 0.0f, 0.0f, 0, 0.0f,
                     2.5f, HF_PROJ_BULLET, HF_PROJ_STYLE_PLAIN, 380.0f, {255, 200, 140}, HF_FIRE_NORMAL, 0.0f, false,
                     HF_MOUNT_TURRET, 1.50f, HF_RARITY_COMMON, HF_PAS_FLUX, HF_WPN_EV_STORM, 0.0f, 6.50f, 1, 0.0f},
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
                         HF_EVOLVE_NONE, 0.0f, 6.50f, 1, 0.0f},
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
  // Fixed. A weapon's damage is the number in its row, full stop: what the gun
  // *is* does not change because the player has been flying it for a while, and
  // a balance measured on one number per gun is a balance that can be read off
  // the table. Levels still exist — they gate the recipes that turn one weapon
  // into another — but they buy no damage until something is designed to spend
  // them on, and that is a decision rather than an oversight.
  float dmg = d->damage;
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
// in on the mount picker and on the mount that carries one. The two "profile"
// mods are cold colours and the three that act on the hull are warm, so which
// half of the system a mod belongs to is readable before its name is.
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

// A field of fire given as a bearing and a half-width, both measured off the
// nose. This is what a hull that declares its own mounts uses instead of the
// mount *type*: a barbette in a stern nest is not "a broadside mount", it is a
// gun whose field is centred a little abaft its own beam.
bool hf_field_in_arc(float off, float bearing, float arc) {
  if (arc <= 0.0f) return false;
  float d = off - bearing;
  while (d > 3.14159265f) d -= 6.28318531f;
  while (d < -3.14159265f) d += 6.28318531f;
  return fabsf(d) <= arc;
}

// The bearing inside a field of fire closest to `off`, so a gun whose target is
// outside its arc can still be seen to be *trying*: the barrels swing to the edge
// of what they can cover and stop there, which is what a turret does and what
// tells the player why the gun is not firing.
float hf_field_clamp(float off, float bearing, float arc) {
  float d = off - bearing;
  while (d > 3.14159265f) d -= 6.28318531f;
  while (d < -3.14159265f) d += 6.28318531f;
  if (d > arc) d = arc;
  else if (d < -arc) d = -arc;
  return bearing + d;
}

// Whether a gun in a beam nest is masked by a centre-line mount laid across it.
//
// This is the rule the player asked for and it is a rule about the *ship*, not
// about a gun: a nest is an armoured pocket in the hull's side, and when the
// turret is swung out over that side its barrels and their blast are across the
// nest's line. Nothing is wrong with either mount — the ship simply cannot fire
// both of them into the same quarter at once, and a captain has to choose.
bool hf_nest_masked(int nest_side, float centre_bearing) {
  if (nest_side == 0) return false;
  const float beam = (nest_side > 0) ? 1.57079633f : -1.57079633f;
  float d = centre_bearing - beam;
  while (d > 3.14159265f) d -= 6.28318531f;
  while (d < -3.14159265f) d += 6.28318531f;
  return fabsf(d) <= HF_NEST_MASK;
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
    // The two the player's own hull carries reuse the voices of the guns they
    // are closest to. A machine gun is not a new noise, it is the autocannon's
    // noise at a smaller calibre; a blaster is the ion gun's.
    [HF_WPN_MG] = HF_SND_SHOT_AUTOCANNON,         [HF_WPN_BLASTER] = HF_SND_SHOT_ION,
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
  // Nothing is bolted anywhere until the battle layer says which of the hull's
  // mounts this gun went into; a gun with no mount falls back to the hull's own
  // hardpoints in rotation, which is how every hull fired before mounts existed.
  w->hardpoint = -1;
  w->barrel = 0;
}

// How fast this gun's barrels come round.
//
// A property of the mount first and of the gun second, which is why the rows
// carry a figure and the mount types have a default: a fixed mount is aimed by
// flying the ship and so is never "late", a turret is a mass on a ring, and a
// barbette is a machine gun on a pintle.
float hf_weapon_traverse(const hf_weapon_def *def) {
  if (!def) return 2.0f;
  if (def->traverse > 0.0f) return def->traverse;
  switch (def->mount) {
    case HF_MOUNT_FIXED: return 8.0f;
    case HF_MOUNT_OMNI: return 6.0f;
    case HF_MOUNT_BROADSIDE: return 1.10f;
    case HF_MOUNT_TURRET:
    default: return 1.80f;
  }
}

// Swings the barrels toward `want`, at `traverse` radians a second.
//
// This is the difference between a gun that is *pointed* at something and a gun
// that *follows* it. The old model snapped a turret's aim onto the target in the
// frame the target appeared, which made every mount in the game a turret on
// frictionless bearings and made the arc a stat that only ever mattered at the
// edges. Now the barrels have to arrive, and a battleship's turret arriving late
// is the reason flanking one is a tactic rather than a formality.
void hf_weapon_track(hf_weapon *w, float want, float traverse, float dt) {
  if (!w) return;
  if (traverse <= 0.0f) traverse = 1.0f;
  float d = want - w->aim;
  while (d > 3.14159265f) d -= 6.28318531f;
  while (d < -3.14159265f) d += 6.28318531f;
  const float step = traverse * dt;
  if (d > step) d = step;
  else if (d < -step) d = -step;
  w->aim += d;
  while (w->aim > 3.14159265f) w->aim -= 6.28318531f;
  while (w->aim < -3.14159265f) w->aim += 6.28318531f;
  w->aim_err = want - w->aim;
  while (w->aim_err > 3.14159265f) w->aim_err -= 6.28318531f;
  while (w->aim_err < -3.14159265f) w->aim_err += 6.28318531f;
}

bool hf_weapon_on_target(const hf_weapon *w) {
  if (!w) return false;
  const float tol = w->aim_tol > 0.0f ? w->aim_tol : HF_AIM_ON_TARGET;
  return fabsf(w->aim_err) <= tol;
}

// Where this gun's barrels are, in the hull's own frame.
//
// The far end of the barrel, not the plate the gun stands on: `mount_reach` is
// measured off the mount's own drawing — the longest opaque pixel of the patch
// along the bearing it was painted on — so a turret whose barrels stick twenty
// units out of its barbette throws its rounds from twenty units out, and the
// muzzle flash is there to be seen. Without it the round was born at the module
// and the flash was drawn in the middle of the ship, which is what "the shooting
// effects are wrong" looked like: measured on Filia, her turret's barrels reach
// 19.7 units past a plate that sits amidships.
//
// One mount means one place, unless it is a twin — and then it is two places,
// `sep` apart across the barrel's line, which is what makes a pair of barrels
// read as a pair: the barrels alternate, so the round leaves one and the next
// leaves the other.
//
// The barrels used to run out on their recoil as well — the firing barrel sat
// back nine units and the round left from there. It was taken out on request
// ("the recoil is not needed"), and what it cost was a hidden mechanic rather
// than a picture: the run-out moved the *muzzle*, so the round was born up to
// nine units behind the barrel it came out of, and a mount laid across the ship
// kicked backwards across it. Now the muzzle is the barrel, always.
static int muzzle_offsets(const hf_ship *owner, const hf_weapon *w, float *xs, float *ys, int cap) {
  const hf_ship_design *d = owner->design;
  const float cr = cosf(owner->rot), sr = sinf(owner->rot);
  if (w && w->hardpoint >= 0 && d && w->hardpoint < d->n_hardpoints) {
    const hf_hardpoint *hp = &d->hardpoints[w->hardpoint];
    if (hp->mod < 0 || hp->mod >= d->n_mods || !owner->alive[hp->mod]) return 0; // the mount is gone
    const int barrels = (hp->barrels >= 2 && hp->sep > 0.0f) ? 2 : 1;
    if (barrels > cap) return cap;
    // The barrel's line, in the hull's frame: the aim angle is a world bearing.
    const float ba = w->aim - owner->rot;
    const float ax = cosf(ba), ay = sinf(ba);
    const float px = -ay, py = ax; // across the barrel
    // From the mount, not from the module it stands on: the barrels are drawn
    // where the mount declares them, and on Filia's hull those two places are
    // forty texels apart.
    const float mx0 = d->mount_wx[w->hardpoint], my0 = d->mount_wy[w->hardpoint];
    // How far the barrels stick out of the mount. A mount drawn with its own
    // art knows this to the pixel; one that is a rectangle on a hull that was
    // drawn with its guns painted on does not, and gets the weapon's own calibre
    // as a stand-in rather than nothing at all.
    float reach = 0.0f;
    if (w->hardpoint < d->n_hardpoints) reach = (float)d->mount_reach[w->hardpoint] * d->world_per_px;
    if (reach <= 0.0f) reach = HF_WEAPONS[w->id].radius * 1.5f;
    // And how far they have run back out of it on this frame, along their own
    // axis: a fraction of the reach, so a stubby nest's barrels travel a little
    // and a long main gun's travel a lot.
    const float run = w->recoil * reach * HF_RECOIL_FRACTION;
    for (int i = 0; i < barrels; i++) {
      const float side = (barrels == 1) ? 0.0f : (i == 0 ? -0.5f : 0.5f);
      const float ox = ax * (reach - run) + px * (side * hp->sep);
      const float oy = ay * (reach - run) + py * (side * hp->sep);
      // Back into the hull's frame: everything downstream rotates these by the
      // hull's own angle, and the mount's position is already in it.
      xs[i] = mx0 + (ox * cr + oy * sr);
      ys[i] = my0 + (-ox * sr + oy * cr);
    }
    return barrels;
  }
  // A hull with no mounts of its own: every weapon module in rotation, which is
  // what a drawing that says nothing about its guns has always meant.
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

// Where a gun has to be pointed for its round to arrive with (tx, ty).
//
// The lead is the gun's own, because it is the gun's own muzzle velocity that
// decides how long the round is in the air: a machine gun and a howitzer firing
// at the same crossing fighter want two different bearings, and the difference
// is metres. A homing round needs none of this — it will find the target — and
// neither does a shell that bursts, whose blast is the point: leading those
// would only add error to weapons that already forgive it.
//
// Measured from the mount rather than from the middle of the ship. On a hull a
// hundred metres long a barrel fifty metres forward of the centre is a whole
// degree of parallax at close range, which is the difference between a hit and a
// miss exactly where a fight is decided.
float hf_weapon_bearing(const hf_weapon *w, const hf_ship *owner, float tx, float ty, float tvx, float tvy) {
  if (!w || !owner || !owner->design) return 0.0f;
  const hf_weapon_def *def = &HF_WEAPONS[w->id];
  float ax = tx, ay = ty;
  // A weapon with no muzzle velocity is a beam: it arrives in the same frame it
  // is fired, so there is nothing to lead and asking for the lead would divide by
  // zero and hand the mount a bearing of NaN — which is a gun that never fires
  // and never says why.
  if (def->homing <= 0.0f && def->blast <= 0.0f && def->speed > 1.0f) {
    lead_target(owner->x, owner->y, tx, ty, tvx, tvy, def->speed, &ax, &ay);
  }
  const hf_ship_design *d = owner->design;
  float ox = 0.0f, oy = 0.0f;
  if (w->hardpoint >= 0 && w->hardpoint < d->n_hardpoints) {
    const hf_module *m = &d->mods[d->hardpoints[w->hardpoint].mod];
    const float cr = cosf(owner->rot), sr = sinf(owner->rot);
    ox = m->wx * cr - m->wy * sr;
    oy = m->wx * sr + m->wy * cr;
  }
  return atan2f(ay - (owner->y + oy), ax - (owner->x + ox));
}

hf_fire_mode hf_weapon_try_fire(hf_weapon *w, hf_proj_pool *pool, const hf_ship *owner, float tx, float ty, float tvx,
                                float tvy, bool has_target, hf_rng *rng, bool *did_fire) {
  const hf_weapon_def *def = &HF_WEAPONS[w->id];
  if (did_fire) *did_fire = false;
  if (w->cd > 0.0f) return HF_FIRE_NORMAL;

  if (!has_target) {
    // Nothing to shoot at: hold fire and let the barrels rest where the hull
    // points. Nothing here sets the aim directly any more — the turret is swung
    // by hf_weapon_track, in the battle layer, so that a mount which is still
    // coming round cannot be teleported onto its target by a missing one.
    return HF_FIRE_NORMAL;
  }

  // Out of range is the same as no target, and the gun keeps tracking it.
  const float dx0 = tx - owner->x, dy0 = ty - owner->y;
  if (dx0 * dx0 + dy0 * dy0 > def->range * def->range) return HF_FIRE_NORMAL;
  // And a gun whose barrels have not arrived does not fire. The round follows
  // the barrel: this is the whole of what a traverse rate means.
  if (!hf_weapon_on_target(w)) return HF_FIRE_NORMAL;

  w->cd = hf_weapon_cooldown(w);
  if (did_fire) *did_fire = true;
  w->flash = 1.0f;
  w->recoil = 1.0f;

  // Weapons that are not a projectile: the battle layer resolves these against
  // the enemy list, which this function has no access to and should not.
  if (def->mode != HF_FIRE_NORMAL) return (hf_fire_mode)def->mode;

  float mx[HF_MOD_MAX], my[HF_MOD_MAX];
  const int n_muzzles = muzzle_offsets(owner, w, mx, my, HF_MOD_MAX);
  // A mount that has been shot off takes its gun with it. That has always been
  // the promise of a hardpoint; what is new is that the *only* muzzle a gun in a
  // declared mount has is that mount, so the promise can be kept.
  if (n_muzzles <= 0) return HF_FIRE_NORMAL;
  const int pellets = hf_weapon_pellets(w);
  const float damage = hf_weapon_damage(w);
  // The pattern's own cone. The mount's error is added to the finished volley
  // rather than folded in here: a mount points the whole volley, not each
  // round, and folding it in would widen a ring's radius — which is not an
  // error, it is the shape.
  const float spread = def->spread_rad;
  const float wobble = hf_rng_spread(rng, hf_weapon_mount_jitter(def->mount));
  // A queue is one line of rounds rather than a spread of them: see where it is
  // used below.
  const bool queue = (def->pattern == HF_SPREAD_RIPPLE || def->pattern == HF_SPREAD_LANCE);
  // Which barrel fires this volley, and which fires each round of it.
  //
  // A twin mount alternates: the first volley leaves the left barrel, the next
  // the right, and the round that follows inside one volley steps along too. It
  // is the difference between a pair of barrels and one barrel that fires twice
  // as often, and it is visible from outside because the two muzzles are two
  // places on the hull.
  const int barrel = (int)(w->volleys % (uint32_t)n_muzzles);
  // Where a ring or a star starts, drawn once for the volley. Load-bearing for
  // the shape: see place_shot().
  const float phase = hf_rng_range(rng, 0.0f, 6.2831853f);

  const float cr = cosf(owner->rot), sr = sinf(owner->rot);

  for (int p = 0; p < pellets; p++) {
    // Rounds alternate between barrels, so a twin mount visibly fires from both
    // rather than from one point twice. A queue is the exception, and has to be:
    // its whole idea is one line of rounds holding its spacing, and a line that
    // started alternating between two muzzles half a hull apart would be two
    // lines. The queue still alternates *volleys*, which is what a twin mount
    // does anyway.
    const int m = queue ? barrel : (barrel + p) % n_muzzles;
    const float ox = mx[m] * cr - my[m] * sr;
    const float oy = mx[m] * sr + my[m] * cr;

    // The round follows the barrel. The barrel has been swung onto the firing
    // solution by hf_weapon_track, and what leaves it is a shell along that line
    // — not a ray from the middle of the ship to wherever the crosshair is.
    // From the muzzle rather than from the centre, because on a hull a hundred
    // metres long that difference is the difference between hitting and missing.
    float ang = w->aim;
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
  float mx[HF_MOD_MAX], my[HF_MOD_MAX];
  // *This* weapon's muzzle, which it was not: the function threw `w` away and
  // answered with the first muzzle of the whole hull. Every beam trace, every
  // point-defence burst and every chain arc was therefore drawn from the same
  // place on the ship — the hull's first gun — whatever gun had actually fired.
  const int n = muzzle_offsets(owner, w, mx, my, HF_MOD_MAX);
  if (n <= 0) {
    *ox = owner->x;
    *oy = owner->y;
    return;
  }
  const int k = (int)(w->muzzle % (uint8_t)n);
  const float cr = cosf(owner->rot), sr = sinf(owner->rot);
  *ox = owner->x + (mx[k] * cr - my[k] * sr);
  *oy = owner->y + (mx[k] * sr + my[k] * cr);
}

int hf_weapon_muzzles(const hf_ship *owner, const hf_weapon *w, float *xs, float *ys, int cap) {
  return muzzle_offsets(owner, w, xs, ys, cap);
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

// How much of the pool a tier gets, when something is rolling for one.
//
// Nothing rolls for one at the moment: the roll lived in the chest, and the
// chests are gone. Kept with the `rarity` column it weights, because the column
// is what a tier *is* and a source of drops will want both back.
float hf_rarity_weight(hf_rarity r) {
  // Steeply thinning: a legendary should feel like an event, and the luck stat
  // has to have something to bite on or it is just a number.
  static const float W[HF_RARITY_COUNT] = {62.0f, 26.0f, 9.6f, 2.4f};
  return (r >= 0 && r < HF_RARITY_COUNT) ? W[r] : 0.0f;
}

// ── evolution ────────────────────────────────────────────────────────────────
//
// The recipe: a base weapon at its ceiling, plus its partner passive at the
// ceiling, becomes the row `evolves_into` names.
//
// The chest was the only thing that ever read it — that is where a weapon met
// its recipe — so nothing is asking at the moment. The three functions and the
// two columns behind them are kept deliberately: they are the whole of what an
// evolution *is*, they cost nothing while nothing asks, and a drop that turns
// into one would come through exactly this door.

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
  // evolution they are aiming at and spend for it.
  return passive_levels[d->evolve_passive] >= 5;
}

hf_rarity hf_weapon_rarity(uint8_t id) {
  if (id >= HF_WPN_COUNT) return HF_RARITY_COMMON;
  // Evolved weapons sit above the top tier: a drop that turns into one has to
  // read as better than any legendary, because it is.
  return HF_WEAPONS[id].rarity;
}
