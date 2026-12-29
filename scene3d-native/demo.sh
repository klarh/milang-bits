#!/bin/sh
# Run one of scene3d-native's examples, the renderer built first if it is
# not: ./demo.sh lists them and asks; ./demo.sh spin runs one.
#   WGPU=/path/to/wgpu-native (for the build), MILANG=milang (the compiler)
set -e
here=$(cd "$(dirname "$0")" && pwd)
milang=${MILANG:-milang}
names=$(cd "$here/examples" && ls *.mi | sed 's/\.mi$//')
if [ -n "$1" ]; then
  demo=$1
else
  echo "scene3d-native examples:"
  i=1
  for n in $names; do
    printf '  %d) %-14s %s\n' "$i" "$n" "$(head -1 "$here/examples/$n.mi" | sed 's/^-- *//')"
    i=$((i + 1))
  done
  printf 'which (number or name)? '
  read -r pick
  case $pick in
    ''|*[!0-9]*) demo=$pick ;;
    *) demo=$(echo "$names" | sed -n "${pick}p") ;;
  esac
fi
if [ ! -f "$here/examples/$demo.mi" ]; then
  echo "no example $demo (there are: $(echo $names))" >&2
  exit 1
fi
make -s -C "$here" milang-scene3d ${WGPU:+WGPU="$WGPU"}
cd "$here/examples" && exec "$milang" run "$demo.mi"
