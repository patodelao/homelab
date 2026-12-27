#!/bin/bash
# backup-servidor.sh - respaldo del servidor del home-lab (Mac mini).
#
# Guarda lo IRRECUPERABLE: la configuracion de Home Assistant (automatizaciones,
# entidades, cuentas y su historial), el broker (usuarios y mensajes retenidos),
# los .env con las claves locales de Tuya y ntfy, y las unidades de systemd.
# Desde el 21-11-2026 tambien lo que obligaba a rehacer cosas a mano tras
# reinstalar: el emparejamiento Bluetooth del teclado MK-16, la identidad de
# Tailscale (sin ella el nodo se da de alta de nuevo y cambia de IP), la red
# (fstab y la conexion de NetworkManager con la IP fija), sudoers, las claves
# autorizadas de SSH y como estaban lanzados los contenedores (docker inspect).
# No guarda lo que se baja de nuevo (imagen de Docker, paquetes, el venv).
# Tampoco la base de CouchDB de Obsidian (~/homelab/obsidian/couchdb/data): es
# una replica cifrada de la boveda, que vive completa en cada dispositivo, y con
# PDFs adentro multiplicada por $RETENER llenaria el disco de respaldos. Su
# configuracion y su .env si entran.
#
# Lo corre root (cron), porque lee /etc/mosquitto/passwd y /var/lib/mosquitto.
# Destino: /mnt/respaldo/homelab, en el DISCO EXTERNO. Deja los ultimos
# $RETENER y borra los mas viejos.
#
# Restaurar todo:      sudo tar -xzf <archivo>.tar.gz -C /
# Restaurar historial: tar -xzOf <archivo>.tar.gz home-assistant_v2.db > \
#                        /home/macmini/homelab/ha-config/home-assistant_v2.db
#   (va aparte porque en el archivo esta en la raiz: es la copia consistente,
#    no la del directorio de HA, que se excluye por estar en uso)
#
# Desde el 30-09-2026 vive en un disco APARTE. Hasta entonces se guardaba en
# /home/macmini/backups, o sea en el mismo disco que protegia: si ese disco
# moria se llevaba los respaldos y lo respaldado de una sola vez, que es la
# unica falla de la que un respaldo no puede salvarte.
#
# AVISA COMO TERMINO. Del 04-10 al 15-11-2026 fallo ocho domingos seguidos (el
# disco externo no estaba enchufado) y nadie se entero: el unico registro era
# un log que nadie lee. Ahora publica por MQTT, retenido:
#   labo/respaldo/resultado   "ok", o el motivo si fallo
#   labo/respaldo/ultimo_ok   fecha ISO del ultimo respaldo BUENO (no cambia
#                             cuando falla: es lo que mira HA)
# y si falla, una alerta a labo/alerta/respaldo, que llega al celular
# (homelab-push) y al HomeDeck. Se anuncia a HA como dos sensores del
# dispositivo Servidor. Si el script ni siquiera corre (Mac apagado el domingo,
# cron roto) no puede avisar nada: eso lo cubre la automatizacion respaldo_viejo
# de HA, que se queja cuando ultimo_ok tiene mas de 8 dias.

set -u
DEST=/mnt/respaldo/homelab
RETENER=24                     # ~6 meses de respaldos semanales, ~3 GB
HOY=$(date +%Y%m%d-%H%M)
ARCHIVO=$DEST/homelab-$HOY.tar.gz
TMP=$(mktemp -d)
HA=/home/macmini/homelab/ha-config
# Fecha del ultimo respaldo bueno, en el disco INTERNO: sobrevive a que el broker
# pierda sus retenidos, y se republica en cada corrida, salga bien o mal.
ULTIMO_OK=/home/macmini/backup-servidor.ultimo-ok

# El log va al disco INTERNO a proposito: tiene que poder escribirse aunque el
# externo no este, que es justo cuando hay algo que contar.
exec >> /home/macmini/backup-servidor.log 2>&1
trap 'rm -rf "$TMP"' EXIT
echo "=== $(date) : inicio ${1:-} ==="

# --si-toca: lo usa homelab-respaldo-disco.service, que udev arranca al
# enchufar el disco (servidor/udev/). Monta siempre, porque un disco enchufado
# y sin montar es lo que hacia fallar el domingo; respalda solo si el ultimo
# bueno tiene mas de SI_TOCA_DIAS. Asi llevarse el disco y traerlo deja el
# respaldo al dia sin acordarse de nada, y enchufarlo dos veces el mismo dia no
# hace dos respaldos.
SI_TOCA_DIAS=${SI_TOCA_DIAS:-6}
if [ "${1:-}" = "--si-toca" ] && [ -s "$ULTIMO_OK" ]; then
    hace=$(( ( $(date +%s) - $(date -d "$(cat "$ULTIMO_OK")" +%s) ) / 86400 ))
    if [ "$hace" -lt "$SI_TOCA_DIAS" ]; then
        mountpoint -q /mnt/respaldo || mount /mnt/respaldo
        echo "disco enchufado: montado; el ultimo respaldo es de hace $hace dias, no toca"
        exit 0
    fi
    echo "disco enchufado: el ultimo respaldo es de hace $hace dias, respaldo ahora"
fi

# --- avisos por MQTT ---------------------------------------------------------
# Si el broker esta caido, el respaldo sigue igual: avisar es lo secundario.
publicar() {   # publicar <topic> <mensaje> [retenido: -r]
    mosquitto_pub -h 127.0.0.1 -q 1 ${3:-} -t "$1" -m "$2" 2>/dev/null \
        || echo "(no pude publicar en $1)"
}

anunciar() {   # discovery de HA, retenido: idempotente, va en cada corrida
    local dev='"device": {"identifiers": ["labo_macmini"], "name": "Servidor", "manufacturer": "home-lab"}'
    publicar homeassistant/sensor/labo_macmini_respaldo_ultimo/config \
        "{\"name\": \"Último respaldo\", \"unique_id\": \"labo_macmini_respaldo_ultimo\", \"state_topic\": \"labo/respaldo/ultimo_ok\", \"device_class\": \"timestamp\", \"icon\": \"mdi:backup-restore\", $dev}" -r
    publicar homeassistant/sensor/labo_macmini_respaldo_resultado/config \
        "{\"name\": \"Respaldo\", \"unique_id\": \"labo_macmini_respaldo_resultado\", \"state_topic\": \"labo/respaldo/resultado\", \"icon\": \"mdi:harddisk\", $dev}" -r
    [ -s "$ULTIMO_OK" ] && publicar labo/respaldo/ultimo_ok "$(cat "$ULTIMO_OK")" -r
}

fallo() {      # fallo <motivo>: lo anota, lo avisa y sale
    echo "ERROR: $1"
    publicar labo/respaldo/resultado "$1" -r
    publicar labo/alerta/respaldo "{\"origen\": \"Respaldo\", \"nivel\": \"aviso\", \"msg\": \"$1\"}"
    exit 1
}

anunciar

# El fstab monta el disco solo al ARRANCAR: si se enchufo con el Mac ya prendido
# (lo normal despues de llevarselo), queda conectado y sin montar, y el respaldo
# fallaba con el disco ahi mismo. Paso el 23-11-2026. Montarlo aca, con la
# entrada del fstab (que lo identifica por UUID), cubre ese caso; si el disco
# de verdad no esta, mount falla y sigue el chequeo de abajo.
if ! mountpoint -q /mnt/respaldo && mount /mnt/respaldo 2>/dev/null; then
    echo "disco externo: estaba enchufado pero sin montar; lo monte"
fi

# Sin el disco montado, /mnt/respaldo es un directorio vacio en el disco
# interno. Escribir ahi daria un respaldo con nombre y fecha correctos,
# viviendo justo donde no debe, y nadie se enteraria hasta necesitarlo.
if ! mountpoint -q /mnt/respaldo; then
    echo "       /mnt/respaldo no esta montado. No escribo nada: un respaldo en el"
    echo "       disco interno seria exactamente lo que este destino vino a evitar."
    fallo "No se respaldo: el disco externo no esta montado"
fi

mkdir -p "$DEST"
NOTAS=""

# 1) Home Assistant usa SQLite y esta escribiendo: copiarlo tal cual da un
#    archivo corrupto. sqlite3 .backup hace una copia consistente en caliente.
if [ -f "$HA/home-assistant_v2.db" ]; then
    if sqlite3 "$HA/home-assistant_v2.db" ".backup '$TMP/home-assistant_v2.db'"; then
        echo "historial de HA: copia consistente ($(du -h "$TMP/home-assistant_v2.db" | cut -f1))"
    else
        echo "historial de HA: NO se pudo copiar; sigo con el resto"
        NOTAS=" (sin el historial de HA)"
    fi
fi

# 2) Ficha del servidor, para saber que habia si hay que rearmarlo de cero
{
    echo "fecha:     $(date)"
    echo "equipo:    $(hostname) - $(grep PRETTY_NAME /etc/os-release | cut -d= -f2-)"
    echo "ip:        $(hostname -I)"
    echo "HA:        $(cat $HA/.HA_VERSION 2>/dev/null) en $(docker inspect -f '{{.Config.Image}}' homeassistant 2>/dev/null)"
    echo
    echo "--- servicios activos del home-lab ---"
    systemctl list-units --type=service --state=running --no-legend 'homelab-*' 'mosquitto*' 'docker*' | awk '{print $1}'
    echo
    echo "--- paquetes del venv ---"
    /home/macmini/venv/bin/pip list --format=freeze 2>/dev/null
} > "$TMP/ficha-servidor.txt"

# Como estaban lanzados los contenedores (imagen, red, volumenes, variables,
# politica de reinicio). HA se levanto con un "docker run" que solo estaba
# escrito en un README: aca queda el de verdad.
docker inspect homeassistant couchdb-livesync > "$TMP/docker-inspect.json" 2>/dev/null

# 3) El respaldo
tar -czf "$ARCHIVO" --warning=no-file-changed --ignore-failed-read \
    --exclude='__pycache__' --exclude='*.db-wal' --exclude='*.db-shm' \
    --exclude='home/macmini/homelab/ha-config/home-assistant_v2.db' \
    --exclude='*.log.1' --exclude='deps' --exclude='tts' \
    --exclude='home/macmini/homelab/obsidian/couchdb/data' \
    -C "$TMP" home-assistant_v2.db ficha-servidor.txt docker-inspect.json \
    -C / home/macmini/homelab home/macmini/devices.json home/macmini/tinytuya.json \
    etc/mosquitto var/lib/mosquitto etc/ssh/sshd_config.d etc/cron.d/homelab-backup \
    var/lib/bluetooth var/lib/tailscale etc/wireguard var/lib/homelab-wg etc/fstab etc/NetworkManager/system-connections \
    etc/sudoers.d home/macmini/.ssh/authorized_keys \
    $(cd / && ls -d etc/systemd/system/homelab-*.service etc/systemd/system/homelab-*.timer etc/systemd/system/mac-autoencendido.service 2>/dev/null)

if [ ! -s "$ARCHIVO" ]; then
    fallo "El respaldo salio vacio: revisar ~/backup-servidor.log"
fi
echo "listo: $ARCHIVO ($(du -h "$ARCHIVO" | cut -f1), $(tar -tzf "$ARCHIVO" | wc -l) archivos)"
chown macmini:macmini "$ARCHIVO"

date -Iseconds > "$ULTIMO_OK"
chown macmini:macmini "$ULTIMO_OK"
publicar labo/respaldo/ultimo_ok "$(cat "$ULTIMO_OK")" -r
publicar labo/respaldo/resultado "ok$NOTAS" -r

# 4) Rotacion
ls -1t "$DEST"/homelab-*.tar.gz 2>/dev/null | tail -n +$((RETENER + 1)) | while read -r v; do
    echo "borro viejo: $(basename "$v")"
    rm -f "$v"
done
echo "=== $(date) : fin ($(ls -1 "$DEST"/homelab-*.tar.gz | wc -l) respaldos guardados) ==="
