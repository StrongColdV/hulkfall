# Sound attribution

## Recorded sounds — `assets/snd/*.wav`

From **Kenney Sci-Fi Sounds** (https://kenney.nl/assets/sci-fi-sounds),
released under **CC0 1.0 Universal** (public domain dedication).

Obtained from the CC0 mirror at
https://github.com/Boyquotes/kenney-sci-fi-sounds-for-godot

| File here | Original | Used for |
|---|---|---|
| `explosion_small_a.wav` | `explosion_crunch_000.ogg` | a ship coming apart |
| `explosion_small_b.wav` | `explosion_crunch_001.ogg` | the same, for variety |
| `explosion_small_c.wav` | `explosion_crunch_002.ogg` | and again |
| `explosion_big.wav` | `low_frequency_explosion_000.ogg` | bosses and capitals dying |
| `impact_metal.wav` | `impact_metal_000.ogg` | rounds landing on a built hull |
| `impact_flesh.wav` | `slime_000.ogg` | rounds landing on a living one |
| `shield_hit.wav` | `force_field_002.ogg` | a shield absorbing a hit |

Processing: decoded from Ogg Vorbis, loudness-normalised to −16 LUFS with a
−2 dBTP ceiling, mixed to mono, resampled to 22050 Hz, stored as 16-bit PCM
WAV. Nothing else was changed.

## Procedural sounds

Everything else — every weapon, the engines, the warnings, the interface — is
synthesised at runtime in `src/engine/snd.c`. No files involved.

## Why WAV and not Ogg

The project links SDL3 only, deliberately: no `SDL3_mixer`, no `SDL3_image`,
no `SDL3_ttf`. SDL3 cannot decode Ogg Vorbis on its own, and pulling in a
decoder for seven short sounds would cost more than it saves. The WAVs are
converted at authoring time and the game reads them directly.
