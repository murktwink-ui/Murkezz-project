#!/bin/sh
# Regenerate the optional Murkezz HUD atlas from its checked-in vector source.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
convert -background none -depth 8 mvg:"$root/tools/mods/bard_icons.mvg" \
  PNG32:"$root/mods/murkezz-mod/textures/MURKEZZ_BARD_ICONS.PNG"
identify "$root/mods/murkezz-mod/textures/MURKEZZ_BARD_ICONS.PNG"
