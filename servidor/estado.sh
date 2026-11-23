#!/bin/bash
# estado.sh — la casa en una pantalla, para empezar a arreglar algo.
#
# Corre EN el servidor y solo mira: no reinicia ni cambia nada. Se llama igual
# desde cualquier terminal (PowerShell, bash, la app del celular):
#
#   ssh homelab homelab/estado.sh
#
# Existe porque los chequeos de siempre (servicios, contenedores, lo retenido en
# el broker) son una linea larga con comillas anidadas, y PowerShell 5.1 se come
# las comillas dobles al pasarselas a ssh.exe: el comando llega roto al
# servidor. Aca viven una sola vez y no hay nada que citar.
#
# Lo que esta mal sale marcado con !!, con el comando para mirar mas a fondo.
# Salida: 0 si todo esta bien, 1 si algo merece mirarse.
set -u
SERVICIOS="mosquitto homelab-tuya homelab-tuya-switch@luz_pieza homelab-led homelab-teclado homelab-push homelab-monitor homelab-logger homelab-presencia"
CONTENEDORES="homeassistant"
# Apagados a proposito: se muestran, pero no son un problema. CouchDB (Obsidian)
# se apago el 23-11-2026 hasta que se use: docker start couchdb-livesync.
APAGADOS="couchdb-livesync"
RESPALDO_MAX_DIAS=8     # el mismo umbral que la automatizacion respaldo_viejo
DISCO_MAX=90            # % del disco interno
hay_mal=0
bien() { printf '   %-30s %s\n' "$1" "$2"; }
mal()  { printf '!! %-30s %s\n' "$1" "$2"; hay_mal=1; }

echo "== Servicios"
for s in $SERVICIOS; do
    e=$(systemctl is-active "$s")
    if [ "$e" = active ]; then bien "$s" "$e"
    else mal "$s" "$e  ->  journalctl -u $s -n 50"; fi
done
# Cualquier otra unidad caida (por ejemplo una que se sumo y no esta en la lista).
for u in $(systemctl --failed --no-legend --plain | awk '{print $1}'); do
    case " $SERVICIOS " in *" ${u%.service} "*) ;; *) mal "$u" "failed  ->  systemctl status $u" ;; esac
done

echo "== Contenedores"
for c in $CONTENEDORES; do
    e=$(docker inspect -f '{{.State.Status}}{{if .State.Health}} ({{.State.Health.Status}}){{end}}' "$c" 2>/dev/null) || e="no existe"
    case $e in
        running|"running (healthy)") bien "$c" "$e" ;;
        *) mal "$c" "$e  ->  docker logs --tail 50 $c" ;;
    esac
done
for c in $APAGADOS; do
    e=$(docker inspect -f '{{.State.Status}}' "$c" 2>/dev/null) || e="no existe"
    bien "$c" "$e (apagado a proposito)"
done

echo "== Luces (sus puentes corren aca)"
# Retenido con Last Will: offline quiere decir que el puente se cayo o que no
# encuentra el aparato. -W 2 alcanza: lo retenido llega apenas se suscribe.
while read -r topic valor; do
    luz=${topic#labo/actuador/}; luz=${luz%/avail}
    if [ "$valor" = online ]; then bien "$luz" "$valor"
    else mal "$luz" "$valor  ->  journalctl -u del puente (README de servidor/tuya o led)"; fi
done < <(mosquitto_sub -h 127.0.0.1 -v -W 2 -t 'labo/actuador/+/avail' 2>/dev/null | sort -u)

echo "== Nodos (lo que dicen de si mismos)"
# Solo informa: un PC apagado o el nodo de prueba en offline son normales.
mosquitto_sub -h 127.0.0.1 -v -W 2 -t 'labo/nodo/+/estado' -t 'labo/nodo/+/status' \
    -t 'labo/nodo/+/version' 2>/dev/null | sort -u | sed 's|^labo/nodo/|   |'

echo "== Servidor"
bien "encendido" "$(uptime -p)"
t=$(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null) && bien "temperatura CPU" "$((t / 1000)) C"
uso=$(df --output=pcent / | tail -1 | tr -dc '0-9')
if [ "$uso" -lt "$DISCO_MAX" ]; then bien "disco interno" "$uso %"
else mal "disco interno" "$uso %  ->  du -sh ~/homelab/* | sort -h | tail"; fi

echo "== Respaldo"
if mountpoint -q /mnt/respaldo; then bien "disco externo" "montado"
else mal "disco externo" "sin montar  ->  sudo mount /mnt/respaldo"; fi
ultimo=$(cat ~/backup-servidor.ultimo-ok 2>/dev/null)
if [ -n "$ultimo" ]; then
    dias=$(( ( $(date +%s) - $(date -d "$ultimo" +%s) ) / 86400 ))
    if [ "$dias" -le "$RESPALDO_MAX_DIAS" ]; then bien "ultimo respaldo bueno" "hace $dias dias ($ultimo)"
    else mal "ultimo respaldo bueno" "hace $dias dias  ->  tail -20 ~/backup-servidor.log"; fi
else
    mal "ultimo respaldo bueno" "nunca  ->  tail -20 ~/backup-servidor.log"
fi

echo
if [ "$hay_mal" = 0 ]; then echo "Todo en orden."; else echo "Hay cosas marcadas con !!"; fi
exit "$hay_mal"
