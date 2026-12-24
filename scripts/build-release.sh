#!/usr/bin/env bash
# Build one static binary per x86-64 level, check that all searches agree, and write a launcher
# that starts the best one for the CPU.   usage: scripts/build-release.sh [output dir]
set -euo pipefail
cd "$(dirname "$0")/.."
out=${1:-dist}
mkdir -p "$out"
flags=" $(grep -m1 '^flags' /proc/cpuinfo) "
has() { for f in "$@"; do [[ $flags == *" $f "* ]] || return 1; done; }
ref=""
for a in x86-64-v2 x86-64-v3 x86-64-v4 x86-64-vnni512; do
  make -s -B engine ARCH=$a STATIC=1 OUT="$out/omniscient-$a"
  case $a in
    x86-64-v2) has sse4_2 popcnt || continue ;;
    x86-64-v3) has avx2 bmi2 || continue ;;
    x86-64-v4) has avx512f avx512bw avx512vl avx512dq bmi2 || continue ;;
    *) has avx512f avx512bw avx512vl avx512dq avx512_vnni bmi2 || continue ;;
  esac
  line=$("$out/omniscient-$a" bench 12 quit | grep ' nps' | tail -1)
  echo "$a: $line"
  n=${line%% *}
  [[ -z $ref || $ref == "$n" ]] || { echo "node count differs from the other builds" >&2; exit 1; }
  ref=$n
done
cat > "$out/omniscient" <<'L'
#!/usr/bin/env bash
d=$(dirname "$(readlink -f "$0")")
f=" $(grep -m1 '^flags' /proc/cpuinfo) "
has() { for x in "$@"; do [[ $f == *" $x "* ]] || return 1; done; }
a=x86-64-v2
has avx2 bmi2 && a=x86-64-v3
has avx512f avx512bw avx512vl avx512dq bmi2 && a=x86-64-v4
[[ $a == x86-64-v4 ]] && has avx512_vnni && a=x86-64-vnni512
exec "$d/omniscient-$a" "$@"
L
chmod +x "$out/omniscient"
