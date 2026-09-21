// archetype_dump.c — what silhouette a hull rolls, so the spike can be pointed
// at archetypes it has not covered yet.
//
// The archetype is rolled from the design rng, so it cannot be asked for on the
// command line; the only way to get one is to try seeds. This prints the rolled
// properties for a faction/size/seed without exporting anything.
//
// Build (from the repo root, using the game's own objects):
//   cc -Isrc -o /tmp/archetype_dump tools/archetype_dump.c \
//      src/engine/*.o src/game/*.o $(ls src/*.o | grep -v main.o) -lSDL3 -lz -lm
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "engine/gfx.h"
#include "game/ship.h"

int main(int argc, char **argv) {
  hf_faction fac = HF_FACTION_HEGEMONY;
  hf_size_class sz = HF_SIZE_DESTROYER;
  int first = 1, last = 40;
  if (argc > 1) hf_faction_from_name(argv[1], &fac);
  if (argc > 2) hf_size_from_name(argv[2], &sz);
  if (argc > 3) first = atoi(argv[3]);
  if (argc > 4) last = atoi(argv[4]);

  hf_gfx g;
  if (!hf_gfx_init(&g, "hulkfall-archetype", 320, 240, true)) return 1;

  for (int seed = first; seed <= last; seed++) {
    hf_rng rng;
    hf_rng_seed(&rng, (uint64_t)seed, 0xd1);
    hf_ship_design d;
    if (!hf_ship_generate(&d, g.ren, &rng, fac, sz)) continue;
    printf("%-10s %-9s seed %5d  %-10s mark %-9s material %d  mods %3d  sprite %3dx%-3d  grid %dx%d\n",
           hf_faction_name(fac), hf_size_name(sz), seed, hf_hull_archetype_name(d.archetype),
           hf_hull_mark_name(d.mark), (int)d.material, d.n_mods, d.sprite_w, d.sprite_h, d.gw, d.gh);
    hf_ship_design_free(&d);
  }
  hf_gfx_free(&g);
  return 0;
}
