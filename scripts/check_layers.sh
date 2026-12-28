#!/usr/bin/env bash
# Enforces DEVELOPMENT.md: cli -> msg -> ltp -> ndb -> util.
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.." || exit 1

engine="engine"
if [ ! -f "$engine/scripts/check_layers.sh" ]; then
    echo "Missing integrated engine in $engine" >&2
    exit 1
fi
bash "$engine/scripts/check_layers.sh" || exit 1

fail=0

forbid() { # <scope> <pattern> <why>
    local scope="$1" pattern="$2" why="$3" matches status
    [ -d "$scope" ] || return 0
    if matches=$(rg -n "$pattern" "$scope"); then
        echo "LAYER VIOLATION ($why) in $scope:"
        printf '%s\n' "$matches"
        fail=1
    else
        status=$?
        if [ "$status" -ne 1 ]; then
            echo "Layer check failed in $scope (rg exit $status)" >&2
            fail=1
        fi
    fi
}

forbid src/ltp 'openmailstudio/(msg|writer|cli)/' 'ltp must not know msg/writer/cli'
forbid include/openmailstudio/ltp 'openmailstudio/(msg|writer|cli)/' 'ltp public headers'

# Catch a second copy before local include lookup can silently shadow the shared core.
shopt -s globstar nullglob
for file in include/**/*.h src/{ndb,util,ltp,writer,msg}/**/*.{h,cpp} src/cli/{full_conversion,gui_events,read_only,ostinfo}.{cpp,h} src/gui/protocol.{cpp,h}; do
    if [ -f "$file" ] && [ -f "$engine/$file" ]; then
        echo "Duplicate engine source in OpenMailStudio: $file" >&2
        fail=1
    fi
done

if [ "$fail" -eq 0 ]; then
    echo "OpenMailStudio layer check: OK"
fi
exit "$fail"
