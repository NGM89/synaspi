#!/bin/bash
# Uso (root): hw-setup.sh up UTENTE | down
# up:   collega il sensore Synaptics (ACPI SYNA8007) a spidev e dà all'utente l'accesso al nodo
#       /dev/spidevN.M e al chip GPIO. Stampa il nodo spidev.
# down: scollega spidev e ripristina i permessi.
# Variabili (facoltative, vedi /etc/synaspi.conf): SYNASPI_ACPI_DEV (predefinito
# spi-SYNA8007:00), SYNASPI_GPIOCHIP (predefinito /dev/gpiochip0).
set -e
DEV=${SYNASPI_ACPI_DEV:-spi-SYNA8007:00}
CHIP=${SYNASPI_GPIOCHIP:-/dev/gpiochip0}
SYS=/sys/bus/spi/devices/$DEV

# sicurezza: si lavora solo su un dispositivo SPI dichiarato dall'ACPI come sensore Synaptics,
# mai su altri dispositivi SPI (per esempio la flash del BIOS)
case "$DEV" in spi-SYNA*) ;; *) echo "dispositivo $DEV non ammesso (serve spi-SYNA...)" >&2; exit 1 ;; esac
[ -e "$SYS" ] || { echo "$SYS non esiste: sensore non trovato" >&2; exit 1; }
grep -q '^acpi:SYNA' "$SYS/modalias" || { echo "$DEV non è un dispositivo ACPI Synaptics" >&2; exit 1; }

case "$1" in
up)
    [ -n "$2" ] || { echo "uso: $0 up UTENTE" >&2; exit 1; }
    modprobe spidev bufsiz=65536
    echo spidev > "$SYS/driver_override"
    [ -e "$SYS/driver" ] || echo "$DEV" > /sys/bus/spi/drivers/spidev/bind
    for _ in 1 2 3 4 5 6 7 8 9 10; do [ -d "$SYS/spidev" ] && break; sleep 0.1; done
    node=/dev/$(ls "$SYS/spidev/")
    for _ in 1 2 3 4 5 6 7 8 9 10; do [ -c "$node" ] && break; sleep 0.1; done
    chown "$2" "$node" "$CHIP"
    chmod 600 "$node" "$CHIP"
    echo "$node"
    ;;
down)
    [ -e "$SYS/driver" ] && echo "$DEV" > /sys/bus/spi/drivers/spidev/unbind || true
    echo > "$SYS/driver_override"
    chown root:root "$CHIP"
    ;;
*)
    sed -n '2,7p' "$0"; exit 1 ;;
esac
