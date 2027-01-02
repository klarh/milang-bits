#!/bin/sh
# Makes kernels/cpu/prelude.mi, the C++ prelude (kernels/cpu/prelude.hpp) as a string.
# Run from the repository's root after changing prelude.hpp.
set -e
{
  cat <<'END'
module :? """
  The C++ prelude of the code `kernels/cpu/cpu.mi` makes: GLSL's types and
  functions in C++, and the backends' primitives, as a string.

  It is `kernels/cpu/prelude.hpp`, made into this module by
  `kernels/cpu/gen_prelude.sh`: change that file, then run the script from
  the repository's root.
  """

text :? "The text of `kernels/cpu/prelude.hpp`, at the start of every source `kernels/cpu/cpu.mi` writes (after a pragma for -O3)."
END
  echo 'text = """'
  sed 's/^/  /; s/^  $//' kernels/cpu/prelude.hpp
  echo '  """'
} > kernels/cpu/prelude.mi
