#!/bin/sh
# Makes cpu/prelude.mi, the C++ prelude (cpu/prelude.hpp) as a string.
# Run from the repository's root after changing prelude.hpp.
set -e
{
  echo '-- The C++ prelude of the code cpu.mi makes: cpu/prelude.hpp as a string'
  echo '-- (made by cpu/gen_prelude.sh from it: change that file, then run this)'
  echo 'text = """'
  sed 's/^/  /; s/^  $//' cpu/prelude.hpp
  echo '  """'
} > cpu/prelude.mi
