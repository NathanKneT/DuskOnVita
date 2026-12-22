#!/usr/bin/env bash
# Profile-guided VPK: the compiler gets counts of what the game really runs.
#
#   tools/vita_pgo.sh count [cmake -D args...]    instrumented VPK -> build-count/twilight_vita.vpk
#     Run it with an input script (--vita-input-script); when the script ends the counts are in
#     ux0:data/twilight-vita/profile_counts.bin. The emulator will do: counts are not times.
#   tools/vita_pgo.sh merge COUNTS.bin...         one or more of those files -> $TWV_WORK/pgo/*.gcda
#   tools/vita_perf_build.sh BUILD-DIR -DTWV_PGO=USE [cmake -D args...]
#
# Same work tree (TWV_WORK) for the three steps. A function whose source changed since the counted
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
  out=$TWV_WORK/pgo; in=$(mktemp -d); trap 'rm -rf "$in"' EXIT
  mkdir -p "$out"; find "$out" -maxdepth 1 -name '*.gcda' -delete
  n=0; for f in "$@"; do n=$((n + 1)); cp -- "$f" "$in/$n.bin"; done
  docker run --rm --network none --user "$(id -u):$(id -g)" -v "$TWV_WORK:/w" -v "$in:/in:ro" -w /w "$image" \
    sh -c 'for f in /in/*.bin; do "$VITASDK/bin/arm-vita-eabi-gcov-tool" merge-stream "$f" || exit 1; done'
  echo "$n file(s) -> $(find "$out" -name '*.gcda' | wc -l) units in $out" ;;
*)
  sed -n '2,13s/^# \{0,1\}//p' "$0"; exit 2 ;;
esac
