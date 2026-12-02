#!/bin/sh
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
set -eu

stage=/tmp/keygate-film
install=/opt/keygate
policy=$install/etc/service.policy.bin

case "$1" in
    install)
        hostname qnx
        mkdir -m 0755 "$install" "$install/bin" "$install/etc"
        mkdir -m 0700 "$install/var" /etc/keygate
        cp "$stage/session-launcher" "$stage/service-clock" "$stage/keygate" "$install/bin/"
        cp "$stage/service.policy.bin" "$policy"
        chmod 0700 "$install/bin/session-launcher" "$install/bin/keygate"
        chmod 0755 "$install/bin/service-clock"
        chmod 0444 "$policy"
        cat >"$install/bin/service" <<'EOF'
#!/bin/sh
policy=/opt/keygate/etc/service.policy.bin
launcher=/opt/keygate/bin/session-launcher
if [ "$1" = locked ]; then
    exec on -S "$policy" -T svc_launcher "$launcher" locked
fi
exec on -S "$policy" -T svc_launcher "$launcher" open "$1"
EOF
        cat >"$install/bin/ask" <<'EOF'
#!/bin/sh
id -un
EOF
        chmod 0755 "$install/bin/service" "$install/bin/ask"
        on -d "$stage/fido-hid" </dev/null >"$stage/driver.out" 2>&1
        on -W 8 -w /dev/fido/0
        mount -T io-hid "$stage/devh-link.so"
        secpolpush "$policy"
        ;;
    audit)
        path=$install/var/audit.tsv
        if [ -f "$path" ]; then cat "$path"; fi
        ;;
    *) exit 2 ;;
esac
