#!/bin/sh
# Run from the repo root on Linux with GCC/Clang, GNU ld and Python 3.
# Binaries and synthetic reports live in a private temporary directory.
set -eu
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cc -std=c17 -Wall -Wextra -Werror -pedantic -O2 -I. src/pacing.c tests/test-pacing.c -o "$work/pacing"
"$work/pacing" --benchmark
cc -std=c17 -Wall -Wextra -Werror -O2 -pthread -I. src/pacing.c src/qualification.c \
  tests/test-qualification.c -Wl,--wrap=clock_gettime -o "$work/observe"
"$work/observe" > "$work/windows.jsonl"
python3 - "$work/windows.jsonl" <<'PY'
import json, sys
if not __debug__:
    raise SystemExit("Run with assertions enabled")
with open(sys.argv[1]) as stream:
    off, first, resumed, sealed, toggled, full, empty, end = map(json.loads, stream)
assert off['live'] is None and not off['windows'] and not off['events']
assert first['history_ms'] == [31] and resumed['history_ms'] == []
stats = first['live']
assert stats['steps'] == 3 and stats['presented'] == 2 and stats['skipped'] == 1
assert stats['intervals'] == 1 and stats['mean_ms'] == 31 and stats['duration_ms'] == 40
assert stats['steps_per_sec'] == 75 and stats['presented_per_sec'] == 50
assert [stats[k] for k in ['sim_ms', 'render_ms', 'swap_ms']] == [2, 3, 4]
assert first['gpu']['renderer'] == 'GPU??' and first['gpu']['audio'] == 'open'
assert resumed['windows'] == [stats] and resumed['live']['intervals'] == 0
assert resumed['live']['duration_ms'] == 9 and resumed['t_ms'] == 300049
assert [e['name'] for e in resumed['events']] == ['suspended', 'play']
assert [w['intervals'] for w in sealed['windows']] == [0, 0] and sealed['live'] is None
assert [e['name'] for e in sealed['events']] == ['loading', 'play', 'settings', 'paused']
assert toggled['live'] is None and not toggled['windows']
assert len(full['events']) == 64 and len(full['windows']) == 8 and full['dropped'] == 58
assert not empty['events'] and not empty['windows'] and empty['dropped'] == 0
assert end['events'][-1]['name'] == 'session_end' and len(end['windows']) == 1
print("PASS real hooks, interval and stage attribution, exclusion, toggles, queue bounds and end flush")
PY
"$work/observe" --gaps
"$work/observe" --benchmark
