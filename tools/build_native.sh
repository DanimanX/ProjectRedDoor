#!/usr/bin/env bash
# Build the optional native-code variant on YOUR machine from YOUR Taitof3Decomp checkout and ROM.
# Nothing ROM-derived is committed or distributed: the generated table, the routines' object code and the
# verification profile all stay under the build directory.
#
#   tools/build_native.sh --decomp ~/src/Taitof3Decomp --rom ~/roms/elvactr.zip [--build DIR] [--seeds N] [--frames N]
#
# Steps: configure -DRD_NATIVE=ON, build, run the differential verifier (native vs interpreter) over N random
# input scripts to produce build-native/native_profile.tsv, then print the command to run with it.
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
decomp="${RD_DECOMP_DIR:-$here/external/Taitof3Decomp}"; rom=""; build="$here/build-native"; seeds=4; frames=6000
while [ $# -gt 0 ]; do
  case "$1" in
    --decomp) decomp="$2"; shift 2;; --rom) rom="$2"; shift 2;; --build) build="$2"; shift 2;;
    --seeds) seeds="$2"; shift 2;; --frames) frames="$2"; shift 2;;
    -h|--help) sed -n '2,10p' "$0"; exit 0;; *) echo "unknown option $1" >&2; exit 2;;
  esac
done
[ -f "$decomp/Makefile" ] || { echo "Taitof3Decomp checkout not found at $decomp (use --decomp)" >&2; exit 1; }
[ -n "$rom" ] && [ -f "$rom" ] || { echo "ROM zip required: --rom path/to/elvactr.zip" >&2; exit 1; }
command -v python3 >/dev/null || { echo "python3 is required (table generator)" >&2; exit 1; }

cmake -S "$here" -B "$build" -DCMAKE_BUILD_TYPE=Release -DRD_NATIVE=ON -DRD_DECOMP_DIR="$decomp"
cmake --build "$build" -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu)"
exe="$build/projectreddoor"; [ -x "$exe" ] || exe="$build/projectreddoor.exe"

work="$build/profile_work"; mkdir -p "$work"; cd "$work"
rm -f p*.tsv
for s in $(seq 1 "$seeds"); do
  echo "verify pass $s/$seeds ..."
  args="$(python3 "$here/tools/gen_inputs.py" "$s" "$frames")"
  # shellcheck disable=SC2086
  "$exe" "$rom" --native-verify --native-profile-out "p$s.tsv" --headless "$frames" "v$s.ppm" $args >"v$s.log" 2>&1 || true
  echo "  $(grep -c 'VERIFY MISMATCH' "v$s.log" || true) mismatch lines"
done
python3 "$here/tools/merge_profiles.py" "$build/native_profile.tsv" p*.tsv
echo
echo "Done. Run the native variant with:"
echo "  $exe \"$rom\" --native --native-profile \"$build/native_profile.tsv\" --native-report"
echo "Routines that differ from the interpreter are marked dirty in the profile and stay interpreted."
