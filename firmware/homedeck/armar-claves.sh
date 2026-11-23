#!/bin/bash
# armar-claves.sh — deja main/secrets.h listo para compilar el HomeDeck, sin
# copiar claves a mano y sin mostrarlas nunca en pantalla.
#
# Por que existe: secrets.h vivia solo en el equipo de desarrollo. Cuando el PC
# con Windows se reinstalo (20-11-2026) se fue con el, y no estaba en ningun
# respaldo. Sin el no se puede compilar, o sea no hay OTA. Ahora hay una copia
# en el servidor, dentro de ~/homelab, asi que entra en backup-servidor.sh como
# cualquier otro .env.
#
#   ./armar-claves.sh           trae la copia del servidor. Si no hay copia,
#                               la arma con lo que el servidor ya sabe y la sube.
#   ./armar-claves.sh --subir   sube el secrets.h local al servidor (tras
#                               editarlo a mano, por ejemplo para sumar una clave)
#
# De donde sale cada dato cuando hay que armarlo:
#   MQTT_USER / MQTT_PASS  teclado.env del servidor: el HomeDeck usa el mismo
#                          usuario `fleet` (ver servidor/mosquitto/auth.conf)
#   PC_PERMISO_KEY         ~/homelab/permiso-pc.key del servidor
#   WIFI_*                 la red WiFi a la que esta conectado este notebook, si
#                          NetworkManager la entrega. Es solo el respaldo: el
#                          reloj usa la red guardada en su NVS.
#   RELE_DIRECTO_CLAVE     no hay copia en ninguna parte: queda comentada y la
#                          lampara va solo por MQTT. Ver firmware/esp01_relay.
set -u
cd "$(dirname "$0")" || exit 1
SRV=${SRV:-homelab}
LOCAL=main/secrets.h
REMOTO=/home/macmini/homelab/firmware/homedeck-secrets.h
umask 077
SSH="ssh -o BatchMode=yes -o ConnectTimeout=8 $SRV"

subir() {
    $SSH "mkdir -p -m 700 $(dirname $REMOTO)" || exit 1
    scp -q -o BatchMode=yes "$LOCAL" "$SRV:$REMOTO" && $SSH "chmod 600 $REMOTO" \
        && echo "Copia guardada en el servidor ($REMOTO): entra en el respaldo."
}

c_str() {   # escapa para un literal de C
    printf '%s' "$1" | sed 's/\\/\\\\/g; s/"/\\"/g'
}

if [ "${1:-}" = "--subir" ]; then
    [ -s "$LOCAL" ] || { echo "No hay $LOCAL que subir." >&2; exit 1; }
    subir; exit
fi
[ $# -eq 0 ] || { echo "uso: $0 [--subir]" >&2; exit 1; }

# --- 1) Hay copia en el servidor: esa manda ----------------------------------
# ssh sale con 255 si no hubo conexion: eso NO es "no hay copia", y armar una
# nueva encima de una que existe pero no se vio seria perder la buena.
$SSH "test -s $REMOTO"; hay=$?
[ $hay -eq 255 ] && { echo "Sin conexion con $SRV." >&2; exit 1; }
if [ $hay -eq 0 ]; then
    tmp=$(mktemp)
    trap 'rm -f "$tmp"' EXIT
    scp -q -o BatchMode=yes "$SRV:$REMOTO" "$tmp" || exit 1
    if [ -e "$LOCAL" ] && ! cmp -s "$tmp" "$LOCAL"; then
        echo "$LOCAL ya existe y es distinto de la copia del servidor. No lo piso."
        echo "  Si el bueno es el local:    $0 --subir"
        echo "  Si el bueno es el servidor: borra $LOCAL y vuelve a correr esto."
        exit 1
    fi
    cp "$tmp" "$LOCAL"
    echo "$LOCAL traido del servidor."
    exit 0
fi

# --- 2) No hay copia: se arma -------------------------------------------------
if [ -e "$LOCAL" ]; then
    echo "$LOCAL existe pero el servidor no tiene copia. Para guardarla: $0 --subir"
    exit 1
fi

# Una sola conexion. Los valores quedan en variables, nunca en pantalla.
datos=$($SSH 'set -e
    sed -n "s/^MQTT_USER=//p; s/^MQTT_PASS=//p" ~/homelab/teclado.env
    tr -d "\r\n " < ~/homelab/permiso-pc.key; echo') || { echo "No pude leer los datos del servidor." >&2; exit 1; }
sin_comillas() { local v=$1; v=${v#\"}; v=${v%\"}; v=${v#\'}; v=${v%\'}; printf '%s' "$v"; }
user=$(sin_comillas "$(sed -n 1p <<< "$datos")")
pass=$(sin_comillas "$(sed -n 2p <<< "$datos")")
clave=$(sed -n 3p <<< "$datos")

# WiFi: la conexion activa de NetworkManager, si deja leer la clave sin root.
ssid=""; psk=""
con=$(nmcli -t -f NAME,TYPE connection show --active 2>/dev/null | sed -n 's/:802-11-wireless$//p' | head -1)
if [ -n "$con" ]; then
    ssid=$(nmcli -s -g 802-11-wireless.ssid connection show "$con" 2>/dev/null)
    psk=$(nmcli -s -g 802-11-wireless-security.psk connection show "$con" 2>/dev/null)
fi

{
    echo "/* secrets.h — armado por armar-claves.sh el $(date +%F). NO se versiona."
    echo " * La copia buena esta en el servidor: $REMOTO */"
    echo "#pragma once"
    echo
    if [ -n "$ssid" ] && [ -n "$psk" ]; then
        echo "#define WIFI_SSID     \"$(c_str "$ssid")\""
        echo "#define WIFI_PASSWORD \"$(c_str "$psk")\""
    else
        echo "/* WiFi de respaldo desconocida: el reloj usa la red guardada en NVS. */"
        echo "#define WIFI_SSID     \"MiRedWiFi\""
        echo "#define WIFI_PASSWORD \"mi-clave-wifi\""
    fi
    echo
    if [ -n "$user" ] && [ -n "$pass" ]; then
        echo "#define MQTT_USER \"$(c_str "$user")\""
        echo "#define MQTT_PASS \"$(c_str "$pass")\""
    else
        echo "// #define MQTT_USER \"fleet\"      /* no estaba en teclado.env */"
        echo "// #define MQTT_PASS \"tu-clave-mqtt\""
    fi
    echo
    if [[ $clave =~ ^[0-9a-f]{64}$ ]]; then
        echo "#define PC_PERMISO_KEY \"$clave\""
    else
        echo "// #define PC_PERMISO_KEY \"64-caracteres-hex\"   /* permiso-pc.key invalida */"
    fi
    echo
    echo "/* Sin copia: la lampara va solo por MQTT. Para volver al camino directo,"
    echo " * una clave nueva aca y la misma en esp01_relay/secrets.ini, y flashear los dos."
    echo " * Despues: ./armar-claves.sh --subir */"
    echo "// #define RELE_DIRECTO_CLAVE \"64-caracteres-hex\""
} > "$LOCAL"

# Lo que quedo, sin valores
echo "$LOCAL armado:"
grep -qE '^#define WIFI_SSID +"MiRedWiFi"' "$LOCAL" && echo "  WiFi           relleno (usa la de NVS)" || echo "  WiFi           ok (la red de este notebook)"
grep -q '^#define MQTT_USER' "$LOCAL" && echo "  MQTT           usuario $user" || echo "  MQTT           FALTA"
grep -q '^#define PC_PERMISO_KEY' "$LOCAL" && echo "  permiso del PC ok" || echo "  permiso del PC FALTA"
echo "  lampara directa sin clave (solo MQTT)"
subir
