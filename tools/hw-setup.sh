#!/bin/bash
# Uso (root): hw-setup.sh up UTENTE | down
# up: collega SYNA8007 a spidev e dà all'utente l'accesso a /dev/spidevN.0 e /dev/gpiochip0.
# down: scollega spidev e ripristina i permessi.
set -e
DEV=spi-SYNA8007:00
SYS=/sys/bus/spi/devices/$DEV
case "$1" in
up)
    modprobe spidev bufsiz=65536
    echo spidev > $SYS/driver_override
    [ -e $SYS/driver ] || echo $DEV > /sys/bus/spi/drivers/spidev/bind
    sleep 0.5
    node=/dev/$(ls $SYS/spidev/)
    chown "$2" $node /dev/gpiochip0
    echo "$node"
    ;;
down)
    [ -e $SYS/driver ] && echo $DEV > /sys/bus/spi/drivers/spidev/unbind || true
    echo > $SYS/driver_override
    chown root:root /dev/gpiochip0
    ;;
esac
