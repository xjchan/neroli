#!/bin/sh
# Neroli: 3DS games with the Mali Vulkan driver, on the Apps shelf.
# The app's installer writes this tile with its own install path; this copy is
# for a checkout where the runtime lives under /data/banana/neroli.
R=/data/banana/neroli
V=$(cat "$R/current" 2>/dev/null)
[ -f "$R/runtime/$V/run.py" ] || V=$(cat "$R/previous" 2>/dev/null)
exec python3 "$R/runtime/$V/run.py" "$@"
