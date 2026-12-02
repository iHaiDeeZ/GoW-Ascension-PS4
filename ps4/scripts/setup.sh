#!/bin/bash
# The European 1.00 EBOOT.ELF the port's addresses are written for, from YOUR decrypted US disc's
# (BCUS98232 1.00: PS3_GAME/USRDIR/EBOOT.BIN decrypted to an ELF with your own tools and keys):
#
#   bash ps4/scripts/setup.sh <your decrypted US EBOOT.elf>
#
# Writes ~/gowa-build/work/pristine/EBOOT.ELF (ps4/scripts/us_to_eu.py: the EU port's own conversion data,
# ascension/launcher/app/us_eboot.py, md5-checked). Then: bash ps4/scripts/prepare.sh. Nothing made from the
# game may be shared.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"   # this repository
US_ELF="${1:?usage: setup.sh <your decrypted US EBOOT.elf>}"
B="$HOME/gowa-build"
mkdir -p "$B/work/pristine" "$B/logs"
python3 -I "$REPO/ps4/scripts/us_to_eu.py" "$REPO" "$US_ELF" "$B/work/pristine/EBOOT.ELF"
echo "next: bash ps4/scripts/prepare.sh"
