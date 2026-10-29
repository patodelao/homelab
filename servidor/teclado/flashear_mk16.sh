#!/bin/sh
# flashear_mk16.sh <firmware.hex> — carga el firmware del MK-16 por el cable
# USB del Mac mini, sin pasar por el PC.
#
# El puente tiene tomado el puerto: se para mientras dura la carga y vuelve a
# arrancar pase lo que pase. El .hex sale de compilar en el PC:
#   arduino-cli compile -b arduino:avr:uno --output-dir build mk16_v2
#   scp build/mk16_v2.ino.hex homelab:/tmp/
#   ssh homelab homelab/flashear_mk16.sh /tmp/mk16_v2.ino.hex
set -eu

HEX=${1:?uso: flashear_mk16.sh <firmware.hex>}
[ -f "$HEX" ] || { echo "no existe $HEX" >&2; exit 1; }

# La misma ruta que usa el puente: MK16_USB de teclado.env, o el CH340.
PUERTO=$(sed -n 's/^MK16_USB=//p' "$(dirname "$0")/teclado.env" 2>/dev/null | tr -d '"')
[ -n "$PUERTO" ] || PUERTO=$(ls /dev/serial/by-id/usb-1a86_* 2>/dev/null | head -n 1)
[ -n "$PUERTO" ] || { echo "el teclado no esta enchufado por USB" >&2; exit 1; }

sudo systemctl stop homelab-teclado
trap 'sudo systemctl start homelab-teclado' EXIT
# -D: sin borrado previo, como el IDE de Arduino (optiboot borra por pagina).
avrdude -q -p atmega328p -c arduino -P "$PUERTO" -b 115200 -D -U "flash:w:$HEX:i"
echo "firmware cargado en $PUERTO"
