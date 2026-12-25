#!/bin/sh
# Whole-game comparison of the two engines; options in compare_engines.py. Example: sh tests/compare_engines.sh --bisect tests/input/play.txt
exec py -3 "$(dirname "$0")/compare_engines.py" "$@"
