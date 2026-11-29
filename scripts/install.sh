#!/usr/bin/env bash
# Install Vigia as a system service. Run it with sudo, after:
#   make
#   ./build/vigia init        (as your normal user: creates the keys)
set -euo pipefail
cd "$(dirname "$0")/.."

if [ "$(id -u)" -ne 0 ]; then
    echo "run with sudo: sudo ./scripts/install.sh" >&2
    exit 1
fi
OWNER=${SUDO_USER:?run with sudo from your normal user}
OWNER_HOME=$(getent passwd "$OWNER" | cut -d: -f6)
PUBKEY="$OWNER_HOME/.config/vigia/public.key"

if [ ! -f "$PUBKEY" ]; then
    echo "no public key: run './build/vigia init' as $OWNER first" >&2
    exit 1
fi

install -Dm755 build/vigiad /usr/local/bin/vigiad
install -Dm755 build/vigia  /usr/local/bin/vigia
install -Dm644 "$PUBKEY"    /etc/vigiad/public.key
install -Dm644 systemd/vigiad.sysusers /usr/lib/sysusers.d/vigiad.conf
install -Dm644 systemd/vigiad.service  /etc/systemd/system/vigiad.service
for unit in vigia-notify.service vigia-notify.timer vigia-summary.service \
            vigia-summary.timer vigia-boot.service; do
    install -Dm644 "systemd/$unit" "/etc/systemd/user/$unit"
done

systemd-sysusers /usr/lib/sysusers.d/vigiad.conf
systemctl daemon-reload
systemctl enable vigiad.service
systemctl restart vigiad.service      # also picks up a new version

echo
echo "vigiad is running. Now, as $OWNER (without sudo), enable the"
echo "notifications:"
echo "  systemctl --user daemon-reload"
echo "  systemctl --user enable --now vigia-notify.timer vigia-summary.timer"
echo "  systemctl --user enable vigia-boot.service"
