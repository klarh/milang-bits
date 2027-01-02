#!/bin/sh
# Makes kernels/cpu/prelude.mi, the C++ prelude (kernels/cpu/prelude.hpp) as a string.
# Run from the repository's root after changing prelude.hpp.
set -e
{
  echo '-- The C++ prelude of the code cpu.mi makes: kernels/cpu/prelude.hpp as a string'
  echo '-- (made by kernels/cpu/gen_prelude.sh from it: change that file, then run this)'
  echo 'text = """'
  sed 's/^/  /; s/^  $//' kernels/cpu/prelude.hpp
  echo '  """'
} > kernels/cpu/prelude.mi
