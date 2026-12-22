#!/usr/bin/env bash
# Profile-guided VPK: the compiler gets counts of what the game really runs.
#
#   tools/vita_pgo.sh count [cmake -D args...]    instrumented VPK -> build-count/twilight_vita.vpk
#     Run it with an input script (--vita-input-script): at the script's end, or at the run's end when
#     that comes first, the counts are in ux0:data/twilight-vita/profile_counts.bin (a test sequence's
#     run N: profile_counts-N.bin). The emulator will do: counts are not times.
#   tools/vita_pgo.sh merge COUNTS.bin...         one or more of those files -> $TWV_WORK/pgo/*.gcda
#   tools/vita_perf_build.sh BUILD-DIR -DTWV_PGO=USE [cmake -D args...]
#
# Same work tree (TWV_WORK) for the three steps. A function whose branches changed since the counted
# build is compiled without counts, so counts stay useful across small changes.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
export TWV_WORK=${TWV_WORK:-$HOME/twilight-vita-perf-work}
image=$(sed -n 's/^image=//p' "$repo/tools/vita_build.sh")
step=${1:-}; shift || true
case "$step" in
count)
  exec bash "$repo/tools/vita_perf_build.sh" build-count -DTWV_PGO=GENERATE "$@" ;;
merge)
  [ $# -gt 0 ] || { echo "merge needs at least one profile_counts.bin" >&2; exit 2; }
  mkdir -p "$TWV_WORK"
  new=$(mktemp -d "$TWV_WORK/pgo-new.XXXXXX"); in=$(mktemp -d); trap 'rm -rf "$in" "$new"' EXIT
  n=0; units=0
  for f in "$@"; do
    # Each file ends with "TWVCOUNT", its number of units and its size before that (runtime/profile_counts.cpp).
    size=$(stat -c %s -- "$f")
    read -r mark u bytes < <(tail -c 16 -- "$f" | od -An -v -w16 -t c -N 8 | tr -d ' \n'; echo -n ' '
      tail -c 8 -- "$f" | od -An -v -t u4) || true
    if [ "$mark" != TWVCOUNT ] || [ "$bytes" != $((size - 16)) ]; then
      echo "$f: cut short, or not a counts file" >&2; exit 1
    fi
    [ "$units" = 0 ] || [ "$units" = "$u" ] || { echo "$f: from another build ($u units, not $units)" >&2; exit 1; }
    units=$u; n=$((n + 1)); head -c -16 -- "$f" > "$in/$n.bin"
  done
  # The files name /w/pgo, the counts' folder in the build container.
  docker run --rm --network none --user "$(id -u):$(id -g)" -v "$new:/w/pgo" -v "$in:/in:ro" -w /w/pgo "$image" \
    sh -c 'for f in /in/*.bin; do "$VITASDK/bin/arm-vita-eabi-gcov-tool" merge-stream "$f" || exit 1; done'
  made=$(find "$new" -maxdepth 1 -name '*.gcda' | wc -l)
  [ "$made" = "$units" ] || { echo "$made units came out of $units" >&2; exit 1; }
  # Only now do the counts of before go.
  chmod 755 "$new"; rm -rf "$TWV_WORK/pgo"; mv "$new" "$TWV_WORK/pgo"
  echo "$n file(s) -> $made units in $TWV_WORK/pgo" ;;
*)
  sed -n '2,14s/^# \{0,1\}//p' "$0"; exit 2 ;;
esac
