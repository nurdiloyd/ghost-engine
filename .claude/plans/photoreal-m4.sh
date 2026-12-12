#!/bin/bash
# The M4 run photoreal.md M0 asks for (D8): builds this checkout's Debug
# editor, opens it, writes the four test scenes, measures them and renders
# their references, and leaves everything in one folder to hand back:
#
#   ghost-engine-workspace/work/screenshots/photoreal/m0-<machine>/
#     measure.json   frame and stage times at seven qualities, the probe, the machine
#     reference/     each scene's converged picture, a real-time frame, and how far apart
#     levers/        M4's frame off and on at two light sizes, against those pictures
#     measure-city.json  M6b's city (pr-city, from your Cities project) timed as the scenes are
#
# Run it from the repository's root, on the branch the plan is on, with the
# screen unlocked and nothing else on the GPU (a locked screen spoils every
# frame interval: CLAUDE.md): ./.claude/plans/photoreal-m4.sh
# It takes about an hour, and asks the AI nothing; if the editor waits on
# its API-key screen, give it the key as usual. The city is copied from the
# Cities project in the main checkout's projects folder (or CITIES=<its
# directory>), and its asphalt texture is fetched from Poly Haven (CC0,
# 2.5 MB) into the copy if it is not there already; without a Cities project
# the city is skipped.
set -euo pipefail
cd "$(dirname "$0")/../.."

MACHINE=$(sysctl -n hw.model | tr -c 'A-Za-z0-9\n' '-')
OUT="ghost-engine-workspace/work/screenshots/photoreal/m0-$MACHINE"
mkdir -p "$OUT"
export GHOST_AGENT=photoreal-m4

./ghost-engine-source/export-debug.sh
./ghost-engine-source/run-debug.sh
PORT=$(cat ghost-engine-workspace/work/agent-port 2>/dev/null || echo 9090)
for attempt in $(seq 1 60); do
    if curl -s --max-time 2 -H "X-Ghost-Agent: $GHOST_AGENT" "http://127.0.0.1:$PORT/commands" -o /dev/null; then
        break
    fi
    sleep 1
done
./ghost-engine-source/command-debug.sh go_home > /dev/null || true

python3 .claude/plans/photoreal-measure.py install
if python3 .claude/plans/photoreal-measure.py city ${CITIES:+"$CITIES"}; then
    HAS_CITY=1
else
    HAS_CITY=0
fi
python3 .claude/plans/photoreal-measure.py measure "$OUT/measure.json" 2>&1 | tee "$OUT/measure.log"
python3 .claude/plans/photoreal-measure.py reference "$OUT/reference" 2>&1 | tee "$OUT/reference.log"
# M6b's city (photoreal.md M6b): the frame rate D7 asks of it.
if [ "$HAS_CITY" = 1 ]; then
    python3 .claude/plans/photoreal-measure.py measure "$OUT/measure-city.json" pr-city 2>&1 | tee "$OUT/measure-city.log"
fi
# M4's frame off and on (photoreal.md M4c), against the references just made.
python3 .claude/plans/photoreal-measure.py levers "$OUT/levers" --references "$OUT/reference" 2>&1 | tee "$OUT/levers.log"
echo
echo "Done. Hand back $OUT (measure.json, measure-city.json and reference/)."
