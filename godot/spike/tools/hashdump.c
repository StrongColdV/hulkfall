// Prints the hash slots for a module, to check the baked hash.png layout.
#include <stdio.h>
#include <stdint.h>
static inline uint32_t hf_mod_hash(uint64_t seed, int idx) {
  uint64_t h = seed ^ ((uint64_t)idx * 0x9e3779b97f4a7c15ULL);
  h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33;
  return (uint32_t)h;
}
int main(int argc, char **argv) {
  const uint64_t seed = 4242;
  for (int idx = 0; idx < 2; idx++) {
    const uint32_t h_bite = hf_mod_hash(seed ^ 0x1b873593ULL, idx * 29);
    const uint32_t h_split = hf_mod_hash(seed ^ 0x9e3779b9ULL, idx * 13);
    const uint32_t h_scar = hf_mod_hash(seed, idx);
    printf("idx %d h_bite=%u h_split=%u h_scar=%u\n", idx, h_bite, h_split, h_scar);
    for (int i = 0; i < 11; i++) printf("%u ", hf_mod_hash(seed ^ 0x51ed2701ULL, idx * 31 + i) % 256u);
    printf("\n");
    for (int i = 0; i < 9; i++) printf("%u ", hf_mod_hash(h_bite, i * 13 + 5) % 256u);
    printf("\n");
    const uint32_t s0 = hf_mod_hash(h_split, 7), s1 = hf_mod_hash(h_split, 31 + 7);
    printf("s0=%u s1=%u rib=%u bendA=%u bendB=%u\n", s0 % 256u, s1 % 256u, hf_mod_hash(h_split, 991) % 256u,
           (s0 >> 8) % 200u, (s1 >> 8) % 200u);
    for (int i = 0; i < 9; i++) printf("%u ", hf_mod_hash(0x7a11c0deULL ^ h_scar, i * 7 + 3) % 256u);
    printf("\n");
    for (int i = 0; i < 9; i++) printf("%u ", hf_mod_hash(0x7a11c0deULL ^ (h_scar ^ 0x5bd1e995ULL), i * 7 + 3) % 256u);
    printf("\n");
    for (int i = 0; i < 9; i++) printf("%u ", hf_mod_hash(0x7a11c0deULL ^ (h_split ^ 0x2545f491ULL), i * 7 + 3) % 256u);
    printf("\n\n");
  }
  return 0;
}
