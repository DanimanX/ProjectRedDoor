# Third-party licences

ProjectRedDoor's own code is MIT (see `LICENSE`). It includes or links the following components.
No game ROMs or ROM-derived data are included in any release or in this repository.

| Component | Where | Licence |
|---|---|---|
| Musashi 68000/68020 core (Karl Stenerud) | `third_party/musashi` | MIT |
| miniz | `third_party/miniz` | MIT |
| SDL3 | linked statically in release binaries | zlib |
| MAME Taito F3 video (`taito_f3_v.cpp`: Bryan McPhail, ywy, 12Me21, MAME contributors) | `src/video/f3_video.c` | BSD-3-Clause (text in `docs/VIDEO.md`) |
| MAME Taito EN sound board, ES5505/ES5506, ES5510, MB8421 | `src/sound/` | BSD-3-Clause (text in `src/sound/LICENSE-MAME`) |
| EEPROM 93C46 logic derived from Taitof3Decomp | `src/machine/eeprom93c46.c` | MIT |
| Taitof3Decomp decompiled routines (linked only when the submodule is present) | `external/Taitof3Decomp/elvactr/src` | MIT |
| ReplicantGaiden host/machine layer (this project's starting point) | whole tree | MIT |

The decompiled routines are a translation of the game's own program: they are built from the user's Taitof3Decomp
checkout and the user's ROM, and are not part of this repository or of any release binary published here.

"Elevator Action Returns" and "Taito F3" are trademarks of Taito Corporation. This project is independent and not
affiliated with Taito.
