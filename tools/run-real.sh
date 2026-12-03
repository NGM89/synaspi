#!/bin/bash
# Lancia il driver sul sensore reale con le protezioni attive.
# Uso: tools/run-real.sh FILE_LOG [comandi_extra_esadecimali, es. 4f,50,44] [secondi]
# - contatori di errore azzerati, PairingData conservato
# - solo i comandi della lista base + quelli indicati (anche dentro TLS, controllati in chiaro)
# - al massimo 3 cicli di reset, poi il programma si ferma
cd "$(dirname "$0")/.." || exit 1
log=${1:?file di log}
# azzera solo i contatori di errore, conserva PairingData
sed -i -E "/^(deviceInitializeFailures|SetOwnershipFailureCount|UpdateFirmwareFailureCount)\t/d" winroot/registry/*.props 2>/dev/null
SYNASPI_CAPTURE="${SYNASPI_CAPTURE:-0}" SYNASPI_TLS_OK=1 SYNASPI_ALLOW="${2:-}" SYNASPI_MAX_RESETS="${SYNASPI_MAX_RESETS:-3}" SYNASPI_TEST_RESET="${SYNASPI_TEST_RESET:-}" SYNASPI_DRVLOG="${SYNASPI_DRVLOG:-}" SYNASPI_DUMP_DIR="${SYNASPI_DUMP_DIR:-}" SYNASPI_TEST_CANCEL="${SYNASPI_TEST_CANCEL:-}" SYNASPI_NO_NOTIFY="${SYNASPI_NO_NOTIFY:-}" SYNASPI_BACKEND=real timeout "${3:-120}" stdbuf -oL -eL ./build/probe > "$log" 2>&1
echo "exit=$?"
