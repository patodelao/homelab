#!/bin/bash
# desplegar.sh — compara lo que hay en el repo con lo que corre en el servidor.
#
# ~/homelab en el servidor NO es un clon: los archivos van sueltos, copiados con
# scp a mano, y con el tiempo el repo y la casa se separan sin que nadie lo
# note (un arreglo que quedo solo en el repo, un parche hecho en caliente que
# nunca volvio). Este script lo hace visible: un hash por archivo, en UNA sola
# conexion ssh, y para cada diferencia el comando exacto para desplegarla y el
# servicio que hay que reiniciar despues.
#
# NO escribe nada en el servidor, ni reinicia nada: solo mira. Desplegar sigue
# siendo una decision a mano, porque la casa depende de estos servicios.
#
#   servidor/desplegar.sh            todo
#   servidor/desplegar.sh -q         solo las diferencias
#   servidor/desplegar.sh -d         y el diff de cada una (- servidor, + repo)
#
# Al final compara el firmware del HomeDeck, y la version del agente
# del PC, con el ultimo cambio de su carpeta en el repo.
#
# Salida: 0 si todo coincide, 1 si hay diferencias, 2 si no hubo conexion.
set -u
cd "$(dirname "$0")" || exit 2
SRV=${SRV:-homelab}
H=/home/macmini/homelab
SOLO_DIF=0; VER_DIFF=0
for a in "$@"; do
    case $a in
        -q) SOLO_DIF=1 ;;
        -d) SOLO_DIF=1; VER_DIFF=1 ;;
        *)  echo "uso: $0 [-q|-d]" >&2; exit 2 ;;
    esac
done

# repo (relativo a servidor/) | destino en el servidor | que hacer despues
MAPA="
tuya/tuya_bulb.py|$H/tuya_bulb.py|sudo systemctl restart homelab-tuya
tuya/tuya_switch.py|$H/tuya_switch.py|sudo systemctl restart homelab-tuya-switch@luz_pieza
tuya/nuevo_tuya.py|$H/nuevo_tuya.py|-
tuya/refrescar_clave.py|$H/refrescar_clave.py|-
led/led_ble.py|$H/led_ble.py|sudo systemctl restart homelab-led
tuya_beacon/tuya_beacon_luz.py|$H/tuya_beacon_luz.py|sudo systemctl restart homelab-beacon@luz_bt
tuya_beacon/beacon_p2.py|$H/beacon_p2.py|sudo systemctl restart homelab-beacon@luz_bt
tuya_beacon/importar_claves.py|$H/importar_claves.py|-
logger/mqtt_logger.py|$H/mqtt_logger.py|sudo systemctl restart homelab-logger
monitor/pi_monitor.py|$H/pi_monitor.py|sudo systemctl restart homelab-monitor
presencia/presencia_wifi.py|$H/presencia_wifi.py|sudo systemctl restart homelab-presencia
graficos/graficos_widget.py|$H/graficos_widget.py|- (lo corre homelab-graficos.timer)
push/homelab_push.py|$H/homelab_push.py|sudo systemctl restart homelab-push
teclado/teclado_mk16.py|$H/teclado_mk16.py|sudo systemctl restart homelab-teclado
teclado/teclado.toml|$H/teclado.toml|sudo systemctl restart homelab-teclado
teclado/flashear_mk16.sh|$H/flashear_mk16.sh|-
homeassistant/ha_discovery.py|$H/ha_discovery.py|-
homeassistant/automations.yaml|$H/ha-config/automations.yaml|ssh homelab homelab/recargar.sh
homeassistant/scripts.yaml|$H/ha-config/scripts.yaml|ssh homelab homelab/recargar.sh scripts
homeassistant/themes/homelab.yaml|$H/ha-config/themes/homelab.yaml|ssh homelab homelab/recargar.sh temas
homeassistant/recargar.sh|$H/recargar.sh|-
homeassistant/configuration.yaml|$H/ha-config/configuration.yaml|reiniciar HA (docker restart homeassistant)
homeassistant/firmar_pc.py|$H/ha-config/firmar_pc.py|reiniciar HA (docker restart homeassistant)
backup-servidor.sh|$H/backup-servidor.sh|- (lo corre cron)
wireguard/ip_publica.sh|$H/ip_publica.sh|- (lo corre homelab-ip-publica.timer)
estado.sh|$H/estado.sh|- (chmod +x la primera vez)
obsidian/docker-compose.yml|$H/obsidian/docker-compose.yml|docker compose up -d (en ~/homelab/obsidian)
obsidian/livesync-init.sh|$H/obsidian/livesync-init.sh|-
mosquitto/acl|/etc/mosquitto/acl|sudo systemctl restart mosquitto
mosquitto/auth.conf|/etc/mosquitto/conf.d/auth.conf|sudo systemctl restart mosquitto
mosquitto/lan.conf|/etc/mosquitto/conf.d/lan.conf|sudo systemctl restart mosquitto
udev/90-homelab-respaldo.rules|/etc/udev/rules.d/90-homelab-respaldo.rules|sudo udevadm control --reload
systemd/homelab-graficos.timer|/etc/systemd/system/homelab-graficos.timer|sudo systemctl daemon-reload
ssh/10-solo-clave.conf|/etc/ssh/sshd_config.d/10-solo-clave.conf|sudo sshd -t && sudo systemctl reload ssh
ssh/20-respaldo.conf|/etc/ssh/sshd_config.d/20-respaldo.conf|opcional: lo instala obsidian/preparar-respaldo.sh
"
for u in systemd/*.service; do
    MAPA+="$u|/etc/systemd/system/$(basename "$u")|sudo systemctl daemon-reload
"
done

# Hashes locales y lista de destinos
declare -A LOCAL DESTINO ACCION
while IFS='|' read -r rep dst acc; do
    [ -n "$rep" ] || continue
    LOCAL[$rep]=$(sha256sum < "$rep" | cut -c1-64)
    DESTINO[$rep]=$dst; ACCION[$rep]=$acc
done <<< "$MAPA"

# Una sola conexion: hashes de los destinos (sudo -n, porque /etc/mosquitto/acl
# no es legible para macmini) y lo que hay en el servidor que el repo no conoce.
REMOTO=$(ssh -o BatchMode=yes -o ConnectTimeout=8 "$SRV" bash -s -- "${DESTINO[@]}" <<'EOF'
for f in "$@"; do
    h=$(sudo -n sha256sum -- "$f" 2>/dev/null | cut -c1-64)
    echo "H|$f|${h:-FALTA}"
done
for f in /home/macmini/homelab/*.py /home/macmini/homelab/*.sh /etc/systemd/system/homelab-*.service; do
    [ -e "$f" ] && echo "E|$f"
done
# Versiones que publican los aparatos (retenidas): V|<nodo>|<version>
mosquitto_sub -h 127.0.0.1 -v -W 2 -t 'labo/nodo/+/version' 2>/dev/null \
    | sed -n 's|^labo/nodo/\([^/]*\)/version |V\|\1\||p'
EOF
) || { echo "Sin conexion con $SRV." >&2; exit 2; }

declare -A REM
while IFS='|' read -r tipo f h; do
    [ "$tipo" = H ] && REM[$f]=$h
done <<< "$REMOTO"

dif=0
printf '%-34s %s\n' "ARCHIVO" "ESTADO"
for rep in $(printf '%s\n' "${!LOCAL[@]}" | sort); do
    dst=${DESTINO[$rep]}; r=${REM[$dst]:-FALTA}
    if [ "$r" = "${LOCAL[$rep]}" ]; then
        [ $SOLO_DIF = 1 ] || printf '%-34s igual\n' "$rep"
        continue
    fi
    case ${ACCION[$rep]} in opcional*) estado="no instalado (${ACCION[$rep]})"
        [ $SOLO_DIF = 1 ] || printf '%-34s %s\n' "$rep" "$estado"; continue ;; esac
    dif=1
    [ "$r" = FALTA ] && estado="FALTA en el servidor" || estado="DISTINTO"
    printf '%-34s %s\n' "$rep" "$estado"
    case $dst in
        /etc/*) printf '    scp servidor/%s %s:/tmp/ && ssh %s sudo install -m 644 /tmp/%s %s\n' \
                    "$rep" "$SRV" "$SRV" "$(basename "$rep")" "$dst" ;;
        *)      printf '    scp servidor/%s %s:%s\n' "$rep" "$SRV" "$dst" ;;
    esac
    [ "${ACCION[$rep]}" = - ] || printf '    despues: %s\n' "${ACCION[$rep]}"
    # Todos los del MAPA son archivos del repo, publicos: mostrarlos no expone nada.
    if [ $VER_DIFF = 1 ] && [ "$r" != FALTA ]; then
        diff <(ssh -o BatchMode=yes "$SRV" sudo -n cat -- "$dst") "$rep" | head -20 | sed 's/^/      /'
    fi
done

# Lo que corre en el servidor y el repo no tiene: retirado sin limpiar, o
# algo nuevo que nunca se subio. Ninguno de los dos es bueno de no saber.
conocidos=" ${DESTINO[*]} "
extra=""
while IFS='|' read -r tipo f _; do
    [ "$tipo" = E ] || continue
    case $conocidos in *" $f "*) ;; *) extra+="  $f"$'\n' ;; esac
done <<< "$REMOTO"
if [ -n "$extra" ]; then
    echo
    echo "En el servidor, pero no en el repo:"
    printf '%s' "$extra"
fi

# --- Firmware y agente: lo que corre en cada aparato contra el repo ---------
# El servidor es solo la mitad de la casa. Un aparato esta al dia si el commit
# que corre ya contiene el ultimo cambio de su carpeta; -dirty quiere decir que
# se compilo con cambios sin commit, y entonces no se puede saber que tiene.
declare -A VER
while IFS='|' read -r tipo nodo v; do
    [ "$tipo" = V ] && VER[$nodo]=$v
done <<< "$REMOTO"
# El HomeDeck no la publica por MQTT: la dice su pagina de estado.
VER[homedeck]=$(curl -s -m 4 "http://192.168.1.60/?key=homedeck-ota" 2>/dev/null \
    | sed -n 's|.*<td>version</td><td>\([^<]*\)</td>.*|\1|p' | head -1)

firmware() {   # firmware <nombre> <version que corre> <carpetas, desde la raiz del repo...>
    local nombre=$1 v=$2; shift 2
    local hash=${v%-dirty} ultimo
    # Solo cuenta lo que entra al binario: la documentacion y las pruebas de
    # host no cambian lo que corre en el aparato.
    ultimo=$(git -C .. log -1 --format=%h -- "$@" ':(exclude,glob)**/*.md' ':(exclude,glob)**/test/**')
    if [ -z "$ultimo" ]; then
        estado="no encuentro su carpeta en el repo"; dif=1
    elif [ -z "$v" ]; then
        estado="no contesto"
    elif ! git -C .. cat-file -e "$hash^{commit}" 2>/dev/null; then
        estado="corre $v, que no esta en este repo (git pull?)"; dif=1
    elif ! git -C .. merge-base --is-ancestor "$ultimo" "$hash"; then
        estado="ATRASADO: corre $v, el ultimo cambio es $ultimo"; dif=1
    elif [ "$v" != "$hash" ]; then
        estado="corre $v: compilado con cambios sin commit"
    else
        estado="al dia ($v)"
    fi
    if [ $SOLO_DIF = 0 ] || [ "${estado#al dia}" = "$estado" ]; then
        printf '%-34s %s\n' "$nombre" "$estado"
    fi
}
echo
printf '%-34s %s\n' "APARATO" "FIRMWARE"
firmware "HomeDeck"        "${VER[homedeck]:-}" firmware/homedeck firmware/comun
# El rele esta fuera de servicio (21-12-2026): solo si alguien lo conecta.
[ -n "${VER[rele]:-}" ] && firmware "Rele" "${VER[rele]}" firmware/esp01_relay firmware/comun
# El riego, solo si alguna vez se conecto: mientras no este armado no es una
# diferencia.
[ -n "${VER[riego]:-}" ] && firmware "Riego" "${VER[riego]}" firmware/riego
# El agente del PC lleva una fecha, no un commit: se compara con la del repo.
v_pc=$(sed -n 's/^VERSION *= *"\([^"]*\)".*/\1/p' ../pc/pc_agente.py)
if [ "${VER[pc]:-}" = "$v_pc" ]; then
    [ $SOLO_DIF = 1 ] || printf '%-34s %s\n' "Agente del PC" "al dia ($v_pc)"
elif [ -n "${VER[pc]:-}" ]; then
    printf '%-34s %s\n' "Agente del PC" "corre ${VER[pc]}, el repo dice $v_pc  ->  pc\\instalar.ps1"; dif=1
fi

exit $dif
