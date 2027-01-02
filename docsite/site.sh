#!/bin/sh
# The documentation site of this repository: every module but tests,
# examples and scratch, through milang doc --json, then docsite.
#   docsite/site.sh OUT [SOURCE]      (run from the repository's root)
set -e
out=${1:-_site}
milang=${MILANG:-milang}
find . -name '*.mi' \
  -not -path '*/tests/*' -not -path '*/examples/*' -not -path './heavy/*' \
  -not -path './_os_test_*' -not -path './benchmarks/*' -not -path './tools/*' \
  -not -path './bugs/*' -not -path './docsite/build.mi' -not -name 'deps.mi' \
  | sort > "$out.files"
"$milang" doc --json $(cat "$out.files") -o "$out.json"
"$milang" run docsite/build.mi "$out.json" "$out" "milang-bits" "${2:-}"
rm -f "$out.files" "$out.json"
