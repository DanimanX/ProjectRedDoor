#!/usr/bin/env bash
# Package an aarch64 build as a PortMaster-style folder + zip (no ROM inside; the user adds elvactr.zip).
#   tools/package_portmaster.sh path/to/aarch64/projectreddoor [out_dir]
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
bin="${1:?usage: package_portmaster.sh path/to/aarch64/projectreddoor [out_dir]}"; out="${2:-$here/dist}"
if command -v file >/dev/null; then file "$bin" | grep -qi 'aarch64' || echo "warning: $bin does not look like an aarch64 binary" >&2; fi
rm -rf "$out/ProjectRedDoor"; mkdir -p "$out/ProjectRedDoor/projectreddoor/conf"
cp "$here/ports/portmaster/ProjectRedDoor.sh" "$out/ProjectRedDoor/"
cp "$here/ports/portmaster/projectreddoor.gptk" "$here/ports/portmaster/gamecontrollerdb.txt" "$bin" "$out/ProjectRedDoor/projectreddoor/"
cp "$here/THIRD_PARTY_LICENSES.md" "$here/README.md" "$out/ProjectRedDoor/projectreddoor/"
printf 'Put your own elvactr.zip (MAME romset) in this folder.\n' > "$out/ProjectRedDoor/projectreddoor/PUT_elvactr.zip_HERE.txt"
# PortMaster zips have the launcher script and the game folder at the archive root (extracted into ports/).
(cd "$out/ProjectRedDoor" && rm -f ../ProjectRedDoor-portmaster.zip && { command -v zip >/dev/null && zip -qr ../ProjectRedDoor-portmaster.zip . || cmake -E tar cf ../ProjectRedDoor-portmaster.zip --format=zip ProjectRedDoor.sh projectreddoor; })
echo "$out/ProjectRedDoor-portmaster.zip"
