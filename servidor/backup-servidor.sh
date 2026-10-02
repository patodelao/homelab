#!/bin/bash
# backup-servidor.sh - respaldo del servidor del home-lab (Mac mini).
#
# Guarda lo IRRECUPERABLE: la configuracion de Home Assistant (automatizaciones,
# entidades, cuentas y su historial), el broker (usuarios y mensajes retenidos),
# los .env con las claves locales de Tuya y ntfy, y las unidades de systemd.
# No guarda lo que se baja de nuevo (imagen de Docker, paquetes, el venv, ni
# los modelos de voz de ~/homelab/voz, que son 600 MB y se rebajan solos).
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

set -u
DEST=/mnt/respaldo/homelab
RETENER=24                     # ~6 meses de respaldos semanales, ~3 GB
HOY=$(date +%Y%m%d-%H%M)
ARCHIVO=$DEST/homelab-$HOY.tar.gz
TMP=$(mktemp -d)
HA=/home/macmini/homelab/ha-config

# El log va al disco INTERNO a proposito: tiene que poder escribirse aunque el
# externo no este, que es justo cuando hay algo que contar.
exec >> /home/macmini/backup-servidor.log 2>&1
trap 'rm -rf "$TMP"' EXIT
echo "=== $(date) : inicio ==="

# Sin el disco montado, /mnt/respaldo es un directorio vacio en el disco
# interno. Escribir ahi daria un respaldo con nombre y fecha correctos, viviendo
# justo donde no debe, y nadie se enteraria hasta necesitarlo.
if ! mountpoint -q /mnt/respaldo; then
    echo "ERROR: /mnt/respaldo no esta montado. Disco externo desenchufado?"
    echo "       No escribo nada: un respaldo en el disco interno seria"
    echo "       exactamente lo que este destino vino a evitar."
    exit 1
fi

mkdir -p "$DEST"

# 1) Home Assistant usa SQLite y esta escribiendo: copiarlo tal cual da un
#    archivo corrupto. sqlite3 .backup hace una copia consistente en caliente.
if [ -f "$HA/home-assistant_v2.db" ]; then
    if sqlite3 "$HA/home-assistant_v2.db" ".backup '$TMP/home-assistant_v2.db'"; then
        echo "historial de HA: copia consistente ($(du -h "$TMP/home-assistant_v2.db" | cut -f1))"
    else
        echo "historial de HA: NO se pudo copiar; sigo con el resto"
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

# 3) El respaldo
tar -czf "$ARCHIVO" --warning=no-file-changed --ignore-failed-read \
    --exclude='__pycache__' --exclude='*.db-wal' --exclude='*.db-shm' \
    --exclude='home/macmini/homelab/ha-config/home-assistant_v2.db' \
    --exclude='*.log.1' --exclude='deps' --exclude='tts' --exclude='home/macmini/homelab/voz' \
    --exclude='home/macmini/homelab/obsidian/couchdb/data' \
    -C "$TMP" home-assistant_v2.db ficha-servidor.txt \
    -C / home/macmini/homelab home/macmini/devices.json home/macmini/tinytuya.json \
    etc/mosquitto var/lib/mosquitto etc/ssh/sshd_config.d etc/cron.d/homelab-backup \
    $(cd / && ls -d etc/systemd/system/homelab-*.service etc/systemd/system/mac-autoencendido.service 2>/dev/null)

if [ -s "$ARCHIVO" ]; then
    echo "listo: $ARCHIVO ($(du -h "$ARCHIVO" | cut -f1), $(tar -tzf "$ARCHIVO" | wc -l) archivos)"
    chown macmini:macmini "$ARCHIVO"
else
    echo "ERROR: el respaldo salio vacio"
    exit 1
fi

# 4) Rotacion
ls -1t "$DEST"/homelab-*.tar.gz 2>/dev/null | tail -n +$((RETENER + 1)) | while read -r v; do
    echo "borro viejo: $(basename "$v")"
    rm -f "$v"
done
echo "=== $(date) : fin ($(ls -1 "$DEST"/homelab-*.tar.gz | wc -l) respaldos guardados) ==="
