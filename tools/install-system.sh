#!/bin/bash
# Installa (o rimuove) il servizio di sistema synaspi-fprintd, compatibile con fprintd.
# Uso (root):  install-system.sh install     copia i file, crea il servizio, maschera fprintd
#              install-system.sh uninstall   annulla tutto (i dati in /var/lib/synaspi restano)
#              install-system.sh purge       come uninstall, e cancella anche /var/lib/synaspi
#
# File installati (di proprietà di root, così un programma dell'utente non può modificare
# codice che gira come root):
#   /opt/synaspi/{build/probe, driver/*.dll, tools/synaspi-fprintd.py, tools/hw-setup.sh}
#   /var/lib/synaspi/   (0700) dati del driver: abbinamento al sensore, taratura, impronte
#   /etc/systemd/system/synaspi-fprintd.service
set -euo pipefail
SRC="$(cd "$(dirname "$0")/.." && pwd)"
OPT=/opt/synaspi
DATA=/var/lib/synaspi
UNIT=/etc/systemd/system/synaspi-fprintd.service
[ "$(id -u)" = 0 ] || { echo "serve root" >&2; exit 1; }

case "${1:-}" in
install)
    [ -x "$SRC/build/probe" ] || { echo "manca build/probe: esegui make" >&2; exit 1; }
    install -d -m 755 "$OPT" "$OPT/build" "$OPT/driver" "$OPT/tools"
    install -m 755 "$SRC/build/probe" "$OPT/build/probe"
    install -m 644 "$SRC"/driver/*.dll "$OPT/driver/"
    install -m 755 "$SRC/tools/synaspi-fprintd.py" "$SRC/tools/hw-setup.sh" "$OPT/tools/"
    if [ ! -d "$DATA" ]; then
        # primo avvio: dati presi da winroot del progetto (abbinamento, taratura, impronte registrate)
        cp -a "$SRC/winroot" "$DATA"
        echo "dati copiati da $SRC/winroot in $DATA"
    fi
    chown -R root:root "$DATA"
    chmod 700 "$DATA"
    cat > "$UNIT" <<EOF
[Unit]
Description=Lettore di impronte Synaptics SYNA8007 (synaspi, compatibile con fprintd)
After=dbus.service
Conflicts=fprintd.service

[Service]
Type=dbus
BusName=net.reactivated.Fprint
Environment=SYNASPI_WINROOT=$DATA
ExecStartPre=$OPT/tools/hw-setup.sh up root
ExecStart=/usr/bin/python3 $OPT/tools/synaspi-fprintd.py
TimeoutStartSec=90
Restart=on-failure
RestartSec=5

[Install]
WantedBy=multi-user.target
EOF
    systemctl daemon-reload
    systemctl stop fprintd.service 2>/dev/null || true
    systemctl mask fprintd.service      # il fprintd originale non deve prendere il nome D-Bus
    systemctl enable synaspi-fprintd.service
    systemctl restart synaspi-fprintd.service   # anche se già attivo: carica i file nuovi
    systemctl --no-pager --lines=5 status synaspi-fprintd.service || true
    ;;
uninstall|purge)
    systemctl disable --now synaspi-fprintd.service 2>/dev/null || true
    rm -f "$UNIT"
    systemctl daemon-reload
    systemctl unmask fprintd.service
    [ -x "$OPT/tools/hw-setup.sh" ] && "$OPT/tools/hw-setup.sh" down || true
    rm -rf "$OPT"
    if [ "$1" = purge ]; then rm -rf "$DATA"; echo "rimosso anche $DATA"; else echo "dati conservati in $DATA"; fi
    ;;
*)
    sed -n '2,12p' "$0"; exit 1 ;;
esac
