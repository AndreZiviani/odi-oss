#!/bin/sh
# SPDX-FileCopyrightText: 2026 The odi-oss contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# svc-oamd.sh -- the /etc/inittab respawn entry for oamd, the OAM daemon of
# an EPON ONU (docs/EPON.md). It runs only on an EPON boot (PON_MODE 2 with
# EPON_MAC_ADDR, pon-mode.sh): on a GPON boot the entry parks in
# respawn-off.sh, as omcid does on an EPON one.
#
# oamd starts while rcS.pon is still bringing the EPON MAC up and waits for
# it by itself (it asks the kernel once a second), so nothing here waits.
# It never forks: the pid init tracks is the daemon.
[ -f /etc/config/modules.off ] && exec /etc/scripts/respawn-off.sh
[ -f /etc/config/oamd.off ] && exec /etc/scripts/respawn-off.sh
[ -x /bin/oamd ] || exec /etc/scripts/respawn-off.sh
[ "$(/etc/scripts/pon-mode.sh)" = epon ] || exec /etc/scripts/respawn-off.sh

# /etc/config/oamd.trace (touch it, then /etc/init.d/services start oamd)
# makes oamd log every OAMPDU but the plain Information exchange, both
# ways: what to turn on for a line that does not come up, and off again
# afterwards (rm it and start oamd again). Without the file the command
# line is the plain one.
FLAGS=
[ -f /etc/config/oamd.trace ] && FLAGS=-t

# oom_score_adj -1000, as omcid: without it the OLT takes the ONU off the
# line within seconds.
# shellcheck disable=SC2086 # FLAGS is empty or one word, on purpose
exec /etc/scripts/respawn.sh oamd -1000 /var/log/services.log /bin/oamd $FLAGS
