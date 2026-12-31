# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Sirac Ozmen
#
# Makes the shader containers that only the benchmarks use, as
# tools/gen_test_shaders.py makes the tests': test/shaders/choose.* and
# chosen.*, the choosing benchmark's.
#
# It is not among tools/*.py because a program's cook may take the bytes of
# all of those as what its containers are made by, as Rawframe Engine's does:
# a benchmark's shader would have every one of them cooked again.
#
# usage: gen_bench_shaders.py [--check]

import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools"))
import gen_test_shaders  # noqa: E402

gen_test_shaders.CONTAINERS = (
    ("test/shaders", "choose", (("comp", "choose"),), True),
    ("test/shaders", "chosen", (("vert", "vs"), ("frag", "fs")), True),
)

if __name__ == "__main__":
    # --self-test proves the check on the tests' containers.
    sys.exit(gen_test_shaders.main(sys.argv[1:]))
