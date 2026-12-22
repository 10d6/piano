#!/bin/bash
# Are two builds' renders byte-identical? (CLAUDE.md, Invariants; docs/TESTING.md)
#
#   tools/identical.sh [--allow-diff] <base dir> <base render> <head dir> <head render> <out dir>
#
# Each build renders its own checkout's `--check` (every test, preset and multi), and the
# scenarios below again at the block sizes and sample rate that take the SIMD loops'
# leftover-sample paths. Files present in both are compared with `cmp`. It reports which are
# identical, which differ, and which exist on one side only, and exits 1 if any differ, unless
# --allow-diff (an intended change to the sound: the list is still the review).
#
# Locally: build main in a worktree (`git worktree add ../base origin/main`, then build it
# there), build this checkout, and run
#   tools/identical.sh ../base ../base/build/piano_render . build/piano_render /tmp/identical
# The same binary twice must also pass (the renders are deterministic). For the plain path,
# compare a -DPIANO_SIMD_SCALAR build of this checkout against its normal build.
# IDENTICAL_TITLE sets the summary's heading. CI runs both (.github/workflows/identical.yml).
set -u
allow=0
if [ "${1:-}" = "--allow-diff" ]; then allow=1; shift; fi
if [ $# -ne 5 ]; then sed -n '2,18p' "$0"; exit 2; fi
bdir=$1; brender=$(realpath "$2"); hdir=$3; hrender=$(realpath "$4"); out=$5
rm -rf "$out"; mkdir -p "$out/base" "$out/head"

# scenarios rendered again: each piano, the heaviest load, ordinary playing, the reverb's tail
EXTRA="chord demo glissando-pedal pedal iowa kawai knight steinway-vcsl steinway-d mic-blend mic-model-blend restrike-keep prepared-measured"
VARIANTS="--block=1 --block=7 --block=37 --sr=44100"

render_side() {   # <checkout dir> <render binary> <out>
  local dir=$1 bin=$2 o=$3
  (cd "$dir" && "$bin" --check . --out "$o/check" > "$o/check.log" 2>&1) ||
    { echo "--check failed in $dir (see $o/check.log)"; tail -5 "$o/check.log"; return 1; }
  mkdir -p "$o/variants"
  for s in $EXTRA; do
    [ -f "$dir/tests/$s.json" ] || continue
    for v in $VARIANTS; do
      local flag=${v%%=*} val=${v#*=}
      (cd "$dir" && "$bin" "tests/$s.json" --out "$o/variants/$s$flag$val.wav" $flag "$val" > /dev/null 2>&1) ||
        { echo "render failed: $s $flag $val in $dir"; return 1; }
    done
  done
}

render_side "$bdir" "$brender" "$(realpath "$out/base")" &
bp=$!
render_side "$hdir" "$hrender" "$(realpath "$out/head")" || exit 1
wait $bp || exit 1

same=0; differ=(); onlyb=(); onlyh=()
while IFS= read -r f; do
  if [ ! -f "$out/head/$f" ]; then onlyb+=("$f")
  elif cmp -s "$out/base/$f" "$out/head/$f"; then same=$((same + 1))
  else differ+=("$f"); fi
done < <(cd "$out/base" && find . -name '*.wav' | sed 's|^\./||' | sort)
while IFS= read -r f; do
  [ -f "$out/base/$f" ] || onlyh+=("$f")
done < <(cd "$out/head" && find . -name '*.wav' | sed 's|^\./||' | sort)

{
  echo "### ${IDENTICAL_TITLE:-Renders against the base build}"
  echo
  echo "$same identical, ${#differ[@]} different, ${#onlyh[@]} new, ${#onlyb[@]} removed."
  if [ ${#differ[@]} -gt 0 ]; then
    echo; echo "Different:"; printf -- '- `%s`\n' "${differ[@]}"
  fi
  if [ ${#onlyh[@]} -gt 0 ]; then
    echo; echo "New (nothing to compare):"; printf -- '- `%s`\n' "${onlyh[@]}"
  fi
  if [ ${#onlyb[@]} -gt 0 ]; then
    echo; echo "Removed:"; printf -- '- `%s`\n' "${onlyb[@]}"
  fi
  if [ ${#differ[@]} -gt 0 ]; then
    echo
    if [ $allow = 1 ]; then echo "Allowed: this change is marked as changing the sound."
    else echo "Not allowed: a change that is meant to change the sound needs the \`sound-change\` label."; fi
  fi
} | tee "$out/summary.md"

[ ${#differ[@]} -eq 0 ] || [ $allow = 1 ]
