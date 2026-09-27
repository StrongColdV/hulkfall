// ship.h — procedurally generated hulls and the structural grid inside them.
//
// A ship is two things at once, and keeping them in one place is the point:
//
//   1. A smooth silhouette, so it looks like the painted top-down art this
//      game imitates. The whole outline comes from a single half-width
//      function along the hull's length, which makes it smooth by
//      construction and cheap to sample.
//   2. A grid of modules — armour, frame, weapons, engines, reactor, bridge —
//      laid over that silhouette. This is what weapons actually damage, and
//      what the destruction model pulls apart in milestone 2.
//
// The artwork is derived from the same grid, so what the player sees and what
// the simulation chews on can never drift apart.
#ifndef HF_SHIP_H
#define HF_SHIP_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#include "engine/core.h"
#include "engine/gfx.h"

// A fan polygon tops out at 62 vertices and the outline needs two per row,
// plus the nose and tail tips. 28 rows is the largest that still fits.
#define HF_GRID_MAX 28
#define HF_MOD_MAX 256
#define HF_MOD_NONE 0xFF

// Sprite resolution per grid cell, and the border left around the hull for the
// contour and the nozzles. Public because anything that cuts a piece out of a
// baked hull has to map its pixels back to the modules that own them.
#define HF_PX_PER_CELL 16
#define HF_SPRITE_MARGIN 10

// Thickness of the dark contour traced around a hull's outer silhouette, in
// sprite pixels. This is the weight the hull needs against a starfield; it is
// deliberately not reused for the rims of holes, because at 2px a bore in an
// 8px cell is almost entirely swallowed by its own outline. Holes get a
// narrower, explicitly drawn rim instead.
#define HF_CONTOUR_PX 2
// Width of the charred rim drawn around a hole.
#define HF_BORE_RIM_PX 1.4f

typedef enum {
  HF_CELL_EMPTY = 0,
  HF_CELL_ARMOR,       // outer plating: takes the hit first
  HF_CELL_ARMOR_HEAVY, // a second, much thicker layer. Slow to cut through and
                       // it turns light fire away entirely, which is what makes
                       // some hulls need a bigger gun rather than more shots.
  HF_CELL_STRUCTURE,   // frame: holds the ship together
  HF_CELL_SPAR,        // the load-bearing spine: a run of cells down the centre
                       // line that a hull is built around and that a player can
                       // learn to aim at. It is the toughest thing aboard after
                       // the reactor, and where the silhouette pinches — the
                       // waist of a wasp or a tadpole — it is the only thing
                       // crossing, which is what makes a spine shot at the
                       // waist take the front half off in one go.
  HF_CELL_WEAPON,      // a hardpoint that can be shot off
  HF_CELL_ENGINE,      // thrust; explodes when destroyed
  HF_CELL_REACTOR,     // core
  HF_CELL_BRIDGE,      // core
  HF_CELL_FUEL,        // explodes
  HF_CELL_HANGAR,      // a flight deck. It launches strike craft for as long as
                       // it is alive, and it is the only thing on the ship that
                       // does -- which makes it the target that matters when the
                       // small craft are the ones killing you, and gives a
                       // battleship a reason to be attacked from close in.
  HF_CELL_MAGAZINE,    // explodes hard, and takes its neighbours with it: the
                       // reason a hull can come apart in one hit instead of
                       // being nibbled to death
  HF_CELL_SENSOR,
  // A manoeuvring thruster. Not an engine: it moves the ship nowhere and only
  // turns it, so losing one costs agility and never speed, and the two are worth
  // telling apart in a damage model where everything else is about reach.
  //
  // Appended rather than inserted. The kind is stored as a byte and a hull's
  // anatomy is not persisted anywhere, but the name table is indexed by it and
  // an insertion would silently rename every kind after it.
  HF_CELL_RCS,
  HF_CELL_KIND_COUNT
} hf_cell_kind;

// Where the three heavy kinds come from, since it is not obvious from the
// outside and matters when reading a hull's grid: the generator places all of
// them from the silhouette and from what is already on the grid, never from a
// random draw.
//
//   ARMOR_HEAVY  the belt amidships where the hull holds its beam, the bow
//                face on a hull built to ram, and a casemate around each gun
//                mount
//   SPAR         the centre-line run, one cell wide on a narrow hull and three
//                on a capital, interrupted only by the core modules and the
//                bunkerage that already own those cells
//   MAGAZINE     one handling room in the frame inboard of each mount, and a
//                deep one beside the reactor when the mounts ran out

// A core module ending the ship when it dies. Everything else only removes a
// function, or — if it was load-bearing — sheds whatever it was holding on.
#define HF_MODF_CORE 0x01

// Materials. A built ship is plating and frame; a living one is carapace and
// meat, and the difference has to reach the artwork and the wreckage rather
// than only the statistics.
typedef enum {
  HF_MAT_METAL = 0,
  HF_MAT_FLESH,
} hf_material;

typedef struct {
  uint8_t kind;
  uint8_t flags;
  int8_t gx, gy;
  int16_t hp, hp_max;
  float wx, wy;           // local space, nose towards -Y
  int16_t px, py, pw, ph; // pixel rect inside the baked sprite
  uint8_t nbr[8];         // neighbouring module indices, HF_MOD_NONE if empty
} hf_module;

// Structural archetypes.
//
// The faction decides the silhouette's proportions; this decides what the hull
// is *made of* — whether it carries a dorsal tower, whether it is a catamaran
// of pods and struts, whether its bow is a ram. It is rolled per ship, not per
// faction, which is the point: a faction's profile on its own made every
// frigate of that faction the same ship, and the whole reason to have six
// factions is that they should not all look alike.
//
// Nothing here changes the module grid. Every archetype is geometry and detail
// drawn over the same structure, so the destruction model keeps working
// unchanged — a shot that would have taken out a plate on a plain hull takes
// out a plate on a towered one.
typedef enum {
  HF_HULL_MONO = 0,   // one solid wedge: the plain case
  HF_HULL_TOWER,      // a dorsal superstructure along the spine
  HF_HULL_SPINE,      // a raised ridge the length of the hull
  HF_HULL_OUTRIGGER,  // side pods on struts, joined to the hull
  HF_HULL_RAM,        // a blunt armoured prow built to hit things
  HF_HULL_DECK,       // a flat flight deck with a marked runway
  HF_HULL_SEGMENTED,  // grown: a body divided by joins, not built in storeys
  HF_HULL_SAC,        // grown: swollen where it carries its spores, lit inside
  HF_HULL_ARCHETYPE_COUNT
} hf_hull_archetype;

const char *hf_hull_archetype_name(hf_hull_archetype a);

// The finishing pass a named hull gets on top of the shared plating, greebles
// and lights.
//
// The archetypes above say what a hull is made of, and they are rolled: two
// Hegemony cruisers may be a tower or a deck. A named ship cannot be a roll of
// the dice, so each one also carries a mark — one specific piece of business
// drawn along its spine that nothing else in the game has. It is the same idea
// as a heraldic charge: the silhouette is what you recognise from a distance,
// the mark is what tells you which one it is when it is close enough to shoot.
typedef enum {
  HF_MARK_NONE = 0,
  HF_MARK_BATTERY,   // rows of gun houses along both flanks
  HF_MARK_SPINAL,    // one heavy axial mount, coils and all
  HF_MARK_HANGAR,    // a flight deck: runway, doors, deck-edge lights
  HF_MARK_GOTHIC,    // ribs and spires: a cathedral welded onto a hull
  HF_MARK_FORGE,     // gantries, cranes and ore hoppers: a working ship
  HF_MARK_PATCHWORK, // mismatched welded plates, rust running aft
  HF_MARK_RIBS,      // paired bone ribs over a spine, no spires
  HF_MARK_HIVE,      // sacs, tendrils and a wet sheen
  HF_MARK_COUNT
} hf_hull_mark;

const char *hf_hull_mark_name(hf_hull_mark m);

typedef enum {
  HF_SIZE_FIGHTER = 0,
  HF_SIZE_FRIGATE,
  HF_SIZE_DESTROYER,
  HF_SIZE_CRUISER,
  HF_SIZE_CAPITAL,
  HF_SIZE_COUNT
} hf_size_class;

typedef enum {
  HF_FACTION_PIRATE = 0,  // scavenged, rusty, aggressive
  HF_FACTION_HEGEMONY,    // blocky, armoured, disciplined
  HF_FACTION_TRI,         // sleek, fast, thin-skinned
  HF_FACTION_LUDD,        // bulbous, drab, built to be rebuilt
  HF_FACTION_REMNANT,     // bio-mechanical: grown over a hull that was built
  HF_FACTION_SWARM,       // living: chitin, muscle, no crew at all
  HF_FACTION_COUNT
} hf_faction;

// One gun mount on a hull that declares its own.
//
// The whole point of it is that a mount is not a point: it has a side, a field
// of fire, a speed at which it swings and a number of barrels. Two mounts with
// the same gun in them can be entirely different weapons because of those five
// numbers, which is exactly what a battleship's turret and a destroyer's
// barbette are.
typedef struct {
  // -1 port, 0 on the centreline, +1 starboard. Used by the masking rule: a gun
  // in a beam nest is masked when a centre-line mount is laid across it.
  int8_t side;
  // Where the field of fire is centred, in radians off the nose, and how wide it
  // is. A barbette in the stern nests is centred a little abaft the beam and
  // covers its own side and the stern; a turret is centred on the nose.
  float bearing, arc;
  // Radians per second the barrels swing onto what they are aimed at. A
  // battleship's turret is slow enough that a fighter can cross its arc while it
  // is coming round, which is what makes flanking one a tactic.
  float traverse;
  // 1, or 2 for a twin mount. A twin mount alternates its barrels, and they are
  // `sep` world units apart, so two muzzles are two places on the hull rather
  // than one place firing twice.
  uint8_t barrels;
  float sep;
  // The module the mount stands on, and therefore the only place its rounds can
  // leave from. Shoot that module off and the gun is gone — which is what a
  // hardpoint has always meant in this game.
  int8_t mod;
} hf_hardpoint;

#define HF_HARDPOINT_MAX 8
// Engines and manoeuvring thrusters together: a drawn hull can carry up to eight
// of each, and eight plus four is more than any hull has ever had.
#define HF_FIXTURE_MAX 16
#define HF_FIX_ENGINE 0
#define HF_FIX_RCS 1

typedef struct {
  hf_faction faction;
  hf_size_class size;
  // What the hull is made of. It does not change the structural grid at all —
  // a carapace plate and an armour plate are the same module with the same hit
  // points, and the destruction model neither knows nor cares. What it changes
  // is everything the player sees and hears: the palette, the surface detail,
  // and whether a hit throws sparks or blood.
  uint8_t material;
  uint8_t archetype; // hf_hull_archetype
  uint8_t mark;      // hf_hull_mark, HF_MARK_NONE on a rolled hull
  // The vessel's own name and type line, or NULL for a hull that is one of a
  // class rather than a ship. The HUD reads both, which is the whole point of
  // naming them: a boss the player can call something is a boss the player
  // remembers.
  const char *name;
  const char *class_line;
  // Index into HF_NAMED_HULLS, or -1 for a rolled hull. Kept as well as the
  // name because the tables that place these hulls (bosses, elites) need the
  // index, not the string.
  int named;
  uint64_t seed;

  int gw, gh;    // grid dimensions: columns across, rows along the length
  float cell;    // world units per grid cell
  float length;  // world units, nose to tail

  // The silhouette, in cells, indexed by row. Everything visual and
  // structural is derived from this one curve. `halfw_base` is the same curve
  // with the wings removed, so the wing plates can be drawn — and in
  // milestone 2 detached — as distinct surfaces rather than as a bulge.
  float halfw[HF_GRID_MAX];
  float halfw_base[HF_GRID_MAX];
  bool has_wings;

  int n_mods;
  hf_module mods[HF_MOD_MAX];
  uint8_t grid[HF_GRID_MAX * HF_GRID_MAX]; // module index per cell, or HF_MOD_NONE

  int core_mod;   // index of the reactor
  int n_engines;
  int8_t engine_col[4];
  int engine_row;

  // ── the hull's own mounts ──────────────────────────────────────────────────
  //
  // A hull that was drawn by hand can say where its guns are and what they can
  // do: which side each one is on, how far its barrels can swing, how fast they
  // get there and whether it has one barrel or two. A hull that says none of
  // that has no mounts at all, and its guns fall back to what they have always
  // done — the weapon table's own arc, and every hardpoint in rotation.
  //
  // This is what makes Filia's armament *hers* rather than a set of numbers on a
  // card: her turret is a slow, heavy thing that has to be brought round, and
  // her two nests are light barbettes that are already on the target.
  int n_hardpoints;
  hf_hardpoint hardpoints[HF_HARDPOINT_MAX];

  // The art that turns with each mount, cut out of the hull's own drawing.
  //
  // Owned by the design, and that is not a detail: `hf_sprite` deliberately does
  // not own the surface it wraps — it hands the pixels back out — so the surface
  // has to belong to somebody, and the somebody is the design that cut it. The
  // sprite is freed with it.
  //
  // `pivot_x, pivot_y` are the mount's own position *inside the patch*, in the
  // patch's pixels: the point it turns about.
  SDL_Surface *mount_surf[HF_HARDPOINT_MAX];
  hf_sprite *mount_art[HF_HARDPOINT_MAX];
  int16_t mount_pivot_x[HF_HARDPOINT_MAX], mount_pivot_y[HF_HARDPOINT_MAX];
  int16_t mount_art_w[HF_HARDPOINT_MAX], mount_art_h[HF_HARDPOINT_MAX];
  // How far the mount reaches from its pivot along the bearing it was drawn on,
  // in the patch's pixels: where the muzzle is.
  //
  // Measured off the artwork rather than assumed to be the top of the patch,
  // because the two are only the same for a mount drawn facing the nose. A stern
  // nest is drawn facing aft-outward, so the far corner of its patch is nowhere
  // near its barrels, and the flash would come out of the wrong end of a machine
  // gun. Zero for a mount with no art.
  int16_t mount_reach[HF_HARDPOINT_MAX];
  // Where the mount itself stands, in the hull's own frame and in world units —
  // as opposed to the module it happens to be bolted to.
  //
  // These are not the same place, and treating them as one is what put every gun
  // on Filia forty texels to the left of its own barbette: the art is placed by
  // its pivot, the pivot is derived from the mount's *declared* position, and the
  // client was handed the centre of the module instead. Measured on her turret:
  // declared (192, 376) in sprite pixels, module centre (152, 376).
  float mount_wx[HF_HARDPOINT_MAX], mount_wy[HF_HARDPOINT_MAX];
  // Which rows of the mount's own patch are *barrels*, signed: positive means the
  // top N rows, negative the bottom N. A gun's recoil is the barrel running back
  // inside its mount — the turret body and its barbette do not move — and a
  // renderer can only draw that if it knows where the barrel ends and the body
  // begins. Measured off the drawing: the barrels are what sticks out of the
  // largest disc that fits inside the mount (see barrel_rows in hull_art.c).
  int16_t mount_barrel_px[HF_HARDPOINT_MAX];

  // Where the ship's engines and its manoeuvring thrusters actually are, in the
  // hull's own frame.
  //
  // The drawing says so and the file that came with it says so — the mounts in a
  // hull's JSON are the author's own coordinates — and until this existed
  // nothing downstream of the loader could see them: the renderer hung one plume
  // off the stern of the sprite and sprayed the manoeuvring puffs off its
  // outline, which on a hull whose nozzles are two thirds of the way across the
  // transom puts the flame out of the ship's middle and the thrusters in empty
  // space behind it. The player's report was exactly that.
  struct {
    float wx, wy;
    float radius; // world units, the nozzle's own size, for the plume
    uint8_t kind; // HF_FIX_ENGINE or HF_FIX_RCS
  } fixtures[HF_FIXTURE_MAX];
  int n_fixtures;

  // The finished hull, contour included. A damaged instance copies this and
  // cuts holes into the copy, which is why there is no second un-contoured
  // version to keep in step.
  hf_sprite *sprite;
  // The same hull as a surface, for the renderer's lighting: RGB is the normal,
  // encoded 0..1 per channel.
  //
  // Baked rather than derived at the point of use, and the reason is a
  // measurement rather than a preference. The renderer can get a normal out of
  // the sprite for nothing, by treating brightness as height — and on a drawn
  // hull that is almost entirely wrong: the mean brightness gradient inside a
  // module measures 59 against 56 at the module's own edges, so a hundred and
  // five per cent of the relief the shader draws comes from the paint. A red
  // panel beside a grey one is coplanar and the shader lights the boundary of it
  // as a ridge.
  //
  // What the hull actually is, this struct already knows: a grid of modules of
  // known kinds with known pixel rectangles, which is a description of a surface
  // made of plates at different heights with grooves between them. That is what
  // the map is baked from. The paint stays the paint.
  hf_sprite *normal;
  int sprite_w, sprite_h;
  float world_per_px;
} hf_ship_design;

// What a cell kind is called, for anything that prints a hull's anatomy.
const char *hf_cell_kind_name(hf_cell_kind k);

const char *hf_size_name(hf_size_class s);
const char *hf_faction_name(hf_faction f);
// The inverses, case-insensitive. Return false and leave `out` alone on a name
// that matches nothing, so a caller can report the typo rather than guess.
bool hf_size_from_name(const char *name, hf_size_class *out);
bool hf_faction_from_name(const char *name, hf_faction *out);
SDL_FColor hf_faction_color(hf_faction f);
bool hf_faction_is_living(hf_faction f);

// Grown rather than built: a body divided by joins, a sac swollen where it
// carries its spores. The distinction matters because the organic factions are
// allowed these and are not allowed a tower — see the archetype test.
bool hf_archetype_is_grown(hf_hull_archetype a);
SDL_FColor hf_faction_accent(hf_faction f);

// ── named hulls ──────────────────────────────────────────────────────────────
//
// A hand-authored silhouette. Everything a rolled hull gets from
// `raw_profile()` — where the beam peaks, how blunt the bow is, where the
// wings sit — is typed out here row by row instead, which is the only way the
// ship looks the same in every run and the only way it can be *designed*
// rather than sampled.
//
// `hull` and `wing` hold one entry per row, nose first, as a percentage of the
// hull's own half-beam. `hull` is the bare hull and `wing` is the outer edge of
// the plates that stand proud of it; a row where the two agree has no wing.
// The pair is normalised at build time so the widest row touches the grid
// edge, exactly as the rolled generator does, which is what keeps the drawn
// outline and the structural grid in agreement.
//
// The rest is the ship's character as numbers rather than adjectives. A ram
// carries two rings of plating and few guns; a carrier carries one ring, more
// guns than anything else of its class, and enough engines to look like it is
// running away. The destruction model needs none of this — it is the same
// module grid either way — but the sum of the module hit points is what a
// player actually has to chew through, so it is balance, not decoration.
typedef struct {
  const char *name;       // "IRON VOW"
  const char *class_line; // "HEGEMONY LINE CRUISER"
  uint8_t faction;        // hf_faction
  uint8_t size;           // hf_size_class
  uint8_t archetype;      // hf_hull_archetype: what it is made of
  uint8_t mark;           // hf_hull_mark: what makes it that ship
  int cols, rows;         // grid dimensions; cols is forced odd
  float length;           // world units, nose to tail
  const uint8_t *hull;    // rows entries
  const uint8_t *wing;    // rows entries
  uint8_t guns;           // weapon hardpoints
  uint8_t engines;        // nozzles
  uint8_t plating;        // rings of armour from the silhouette inwards, 1+
  // Total module hit points: what the ship actually costs to kill, before the
  // battle's own multipliers. Authored as a total rather than as a per-module
  // multiplier because a drafted hull fills its grid and a rolled one does
  // not: a rolled cruiser's body averages about 45% of its beam, so at the
  // same grid size a named hull carries two to three times the modules. The
  // generator divides this total across whatever modules the silhouette
  // produced, which keeps the ship's durability a decision instead of a
  // side effect of how wide it was drawn.
  float hp_total;
  // Spawns as a named elite once the waves are heavy enough. The four boss
  // hulls leave this false: meeting a boss silhouette as rank and file would
  // spend the recognition the boss exists to earn.
  bool elite;
} hf_named_hull;

extern const hf_named_hull HF_NAMED_HULLS[];
extern const int HF_NAMED_HULLS_N;
// An upper bound for tables that have to be sized at compile time. The live
// count stays HF_NAMED_HULLS_N, which is derived from the table itself.
#define HF_NAMED_MAX 12

// Builds a named hull, its structural grid and its artwork. Takes no RNG at
// all: there is nothing to roll, so the same index produces the same ship in
// every run and on every machine by construction rather than by discipline.
bool hf_named_hull_generate(hf_ship_design *d, SDL_Renderer *ren, int index);

// Builds a hull, its structural grid and its baked artwork. Consumes `rng`
// deterministically: the same seed, faction and class always produce the same
// ship, byte for byte.
// How many grid rows a hull of this class is built with.
//
// The generator and the drawn-hull reader each had their own table of this, and
// they had drifted: the drawn hulls were read as 15 rows at destroyer and 25 at
// capital where the generator builds 17 and 27. Nothing compared them, and the
// difference is not cosmetic — the row count is what the module grid is cut
// from, so a drawn destroyer was described by a coarser grid than a built one of
// the same class, with different module sizes and a different anatomy. One
// definition now, and this is it.
int hf_ship_rows_for_size(hf_size_class size);

bool hf_ship_generate(hf_ship_design *d, SDL_Renderer *ren, hf_rng *rng, hf_faction faction, hf_size_class size);

// Bakes the relief the hull's own construction implies, as a normal map.
//
// Analytic and from the module grid: a plate stands proud of the frame, a
// recess falls away, and the join between two modules is a groove. No artwork is
// read, so it costs one pass over the grid at design time and nothing per frame.
// Returns false and leaves `d->normal` null when there is nothing to bake, which
// the renderer treats as "light this hull the old way".
bool hf_ship_bake_normal(hf_ship_design *d, SDL_Renderer *ren);

// Places flight decks on a hull whose modules were built somewhere else — the
// drawn hulls, which are cut out of artwork by hull_art.c and never see the
// traits table. Three rows of straight edge amidships become one deck, the same
// rule the generated hulls use; a hull with no room gets none.
void hf_ship_place_decks_for_class(hf_ship_design *d);

void hf_ship_design_free(hf_ship_design *d);

// Marks every module that still has a path to a core module through intact
// structure. Milestone 2 turns each unreachable group into a piece of debris.
void hf_ship_connected(const hf_ship_design *d, const uint8_t *alive, uint8_t *reachable);

// Which module owns a pixel of the baked sprite, or -1 for empty space, the
// contour or the margin. This is the bridge between "a weapon hit at this
// pixel" and "this module took the damage".
int hf_ship_module_at_pixel(const hf_ship_design *d, int sx, int sy);

#endif // HF_SHIP_H
