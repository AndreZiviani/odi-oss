#!/bin/sh
# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later

# Write and read back, over every class and attribute of the model, through
# the real omcid message path (roundtrip.py does the work). getall-test.sh
# checks the shape of an answer and fuzzing that omcid survives; this one
# checks the values. It expects what the generated model says, the one omcid
# is built from: a wrong width or access right in the model is not found here.
#
# For each class: where the OLT creates it, a Create with a distinct value in
# each set-by-create attribute, each readable one read back; a Set of every writable attribute to zero, all
# ones and a pattern, each read back; one Set and one Get naming several
# attributes at once; two rows into every table attribute,
# read back whole with Get next; a Set of every read-only attribute, refused
# and leaving the value as it was; and the attribute bits the class lacks,
# refused. Once in baseline frames and once in extended ones (OMCC 0xB0).
# What cannot go in a baseline frame is printed as skipped.
#
# Run from src/omci, inside the toolchain image (make test-omci-roundtrip):
#   docker run --rm -v "$PWD/../..":/src -w /src/src/omci "$(../../toolchain/image.sh diag)" \
#          sh roundtrip-test.sh
set -u
fail=0

mkdir -p /var/config /var/run /var/log
printf 'state 5 (O5)\nonu_id 1\nsn 4f44495400000001\nalloc_ids 0\n' > /tmp/rt-gpon

for mode in base ext; do
	rm -f /var/config/lastgood.xml /var/config/lastgood_hs.xml \
	      /var/config/omci-identity.on /var/run/omcid-mib.snap /var/run/omcid-resume-decision \
	      /var/run/omcid-swimage
	# Voice classes exist only with phone ports on.
	printf 'OMCI_POTS_PORTS=1\n' > /var/config/odi.conf
	if [ "$mode" = ext ]; then
		cp test/cfg_omcc_b0.xml /var/config/lastgood.xml
		: > /var/config/omci-identity.on
	fi
	timeout 300 python3 -I roundtrip.py "$mode" || fail=1
done

if [ "$fail" -eq 0 ]; then echo "roundtrip-test.sh: all checks passed"; else echo "FAILED"; fi
exit "$fail"
