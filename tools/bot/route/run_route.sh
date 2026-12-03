#!/usr/bin/env bash
# The story's legs (route.txt), run one after the other by the headless runner, each from its start checkpoint to its
# script's end (BOFDQ_BOT_EXIT=1), its checkpoints written under the states folder.
#   tools/bot/route/run_route.sh [FIRST [LAST]]      legs FIRST..LAST (route.txt's numbers; all by default)
# Environment:
#   BOFDQ_ROUTE_STATES  the checkpoints' folder (build/bot/states); a leg's start checkpoint is read from it, or, when
#                       missing there, from BOFDQ_ROUTE_SEED (a folder of checkpoints made earlier) if set
#   BOFDQ_ROUTE_FRAMES  a leg's frame cap (game frames, absolute; 2000000)
# A leg stops the route when its checkpoint is not written (its log: <states>/logs/NN_SCRIPT.log says where it stood).
set -u
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../../.." && pwd)"
states="${BOFDQ_ROUTE_STATES:-$root/build/bot/states}"
seed="${BOFDQ_ROUTE_SEED:-}"
cap="${BOFDQ_ROUTE_FRAMES:-2000000}"
first="${1:-0}"; last="${2:-999}"
mkdir -p "$states/logs"
grep -v '^#' "$here/route.txt" | while read -r n from script to; do
    [ -z "$n" ] && continue
    i=$((10#$n))
    [ "$i" -lt "$first" ] && continue
    [ "$i" -gt "$last" ] && break
    load=()
    if [ "$from" != "-" ]; then
        start="$states/$from.state"
        [ -f "$start" ] || { [ -n "$seed" ] && [ -f "$seed/$from.state" ] && start="$seed/$from.state"; }
        [ -f "$start" ] || { echo "leg $n: no start checkpoint $from.state (in $states${seed:+ or $seed})"; exit 1; }
        load=(--load-state "$start")
    fi
    log="$states/logs/${n}_$script.log"
    echo "leg $n: $from -> $script -> $to"
    rm -f "$states/$to.state"
    BOFDQ_BOT="$here/$script.bot" BOFDQ_BOT_STATES="$states" BOFDQ_BOT_EXIT=1 \
        "$root/scripts/run.sh" "${load[@]}" --frames "$cap" > "$log" 2>&1
    grep "stopped\|gave up" "$log" | grep "bofdq:bot" | tail -2 | sed 's/^/    /'
    if [ ! -f "$states/$to.state" ]; then
        echo "leg $n: $to.state was not written (see $log)"
        exit 1
    fi
done
