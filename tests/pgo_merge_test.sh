#!/usr/bin/env bash
# tools/vita_pgo.sh merge on made-up counts, with a stand-in for docker: what is cut short, missing, from another
# build or refused by gcov-tool leaves the counts of before as they were.
#   pgo_merge_test.sh COUNTS.bin    the file tests/profile_counts_test.cpp wrote
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd)
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
export TWV_WORK="$out/work" PATH="$out/bin:$PATH"
mkdir -p "$out/bin" "$TWV_WORK"
# Each line of a counts file is a unit's name here; "bad" is one that gcov-tool refuses.
cat > "$out/bin/docker" <<'SH'
#!/usr/bin/env bash
while [ $# -gt 0 ]; do
  case "$1" in -v) case "$2" in *:/w/pgo) to=${2%:/w/pgo} ;; *:/in:ro) in=${2%:/in:ro} ;; esac; shift ;; esac; shift
done
for f in "$in"/*.bin; do
  while read -r unit; do [ "$unit" != bad ] || exit 1; echo "$unit" >> "$to/$unit.gcda"; done < "$f"
done
SH
chmod +x "$out/bin/docker"
le32() { printf "\\x$(printf %02x $(($1 & 255)))\\x$(printf %02x $(($1 >> 8 & 255)))\\x00\\x00"; }
counts() { # FILE UNITS-SAID UNIT...
  local file=$1 units=$2; shift 2
  printf '%s\n' "$@" > "$file"
  { local bytes; bytes=$(stat -c %s "$file"); printf TWVCOUNT; le32 "$units"; le32 "$bytes"; } >> "$file"
}
merge() { bash "$repo/tools/vita_pgo.sh" merge "$@" > "$out/said" 2>&1; }
fail() { echo "pgo_merge_test: $1"; cat "$out/said"; exit 1; }
kept() { [ "$(cd "$TWV_WORK/pgo" && cat ./*.gcda)" = "$before" ] || fail "$1: the counts of before are gone"
  [ -z "$(find "$TWV_WORK" -maxdepth 1 -name 'pgo-new*')" ] || fail "$1: a folder is left"; }

counts "$out/a.bin" 3 one two three; counts "$out/b.bin" 3 one two three
merge "$out/a.bin" || fail "a whole file"
grep -q '1 file(s) -> 3 units' "$out/said" || fail "a whole file: the count"
merge "$out/a.bin" "$out/b.bin" || fail "two files"
[ "$(cat "$TWV_WORK/pgo/one.gcda")" = $'one\none' ] || fail "two files: not both"
before=$(cd "$TWV_WORK/pgo" && cat ./*.gcda)
# Cut in the end mark, before it, between two units, to nothing; longer than it says; no such file.
whole=$(stat -c %s "$out/a.bin")
for size in $((whole - 1)) $((whole - 8)) $((whole - 16)) 8 4 0; do
  head -c "$size" "$out/a.bin" > "$out/cut.bin"
  ! merge "$out/b.bin" "$out/cut.bin" || fail "cut to $size bytes"; kept "cut to $size bytes"
done
{ echo more; cat "$out/a.bin"; } > "$out/long.bin"
! merge "$out/long.bin" || fail "a longer file"; kept "a longer file"
! merge "$out/none.bin" || fail "no such file"; kept "no such file"
counts "$out/other.bin" 2 one two
! merge "$out/a.bin" "$out/other.bin" || fail "another build's"; kept "another build's"
counts "$out/refused.bin" 3 one bad three
! merge "$out/refused.bin" || fail "refused by the tool"; kept "refused by the tool"
counts "$out/fewer.bin" 4 one two three
! merge "$out/fewer.bin" || fail "a unit lost on the way"; kept "a unit lost on the way"
merge "$1" || fail "the console's file"
grep -q '1 file(s) -> 3 units' "$out/said" || fail "the console's file: the count"
merge "$out/b.bin" || fail "a whole file at the end"
[ "$(cat "$TWV_WORK/pgo/one.gcda")" = one ] || fail "a merge adds to the counts of before"
counts "$out/next.bin" 2 four five
merge "$out/next.bin" || fail "the next build's"
[ "$(cd "$TWV_WORK/pgo" && echo *)" = "five.gcda four.gcda" ] || fail "units of an older build are left"
echo "pgo_merge_test: whole counts replace the old ones; cut, missing, foreign and refused ones leave them"
