#!/bin/bash
# confirmar-respaldo.sh - el portatil confirma que tiene un respaldo del servidor.
#
# Es el comando forzado de la clave SSH homelab_confirma: lo unico que esa clave
# puede hacer. Recibe "<archivo> <sha256>" y, si coincide con el original, anota y
# publica la fecha del RESPALDO (no la de la confirmacion) como ultimo bueno.
set -u
DEST=/home/macmini/respaldo-homelab
ULTIMO_OK=/home/macmini/backup-servidor.ultimo-ok
read -r nombre huella sobra <<< "${SSH_ORIGINAL_COMMAND:-}"
[[ "$nombre" =~ ^homelab-[0-9]{8}-[0-9]{4}\.tar\.gz$ && "$huella" =~ ^[0-9a-f]{64}$ && -z "$sobra" ]] \
    || { echo "peticion invalida"; exit 2; }
[ -f "$DEST/$nombre" ] || { echo "no existe: $nombre"; exit 1; }
[ "$(sha256sum < "$DEST/$nombre" | cut -d' ' -f1)" = "$huella" ] || { echo "la huella no coincide"; exit 1; }
fecha=$(date -Iseconds -r "$DEST/$nombre")
# No retroceder si se confirma uno mas viejo que el ya anotado
if [ -s "$ULTIMO_OK" ] && [ "$(date -d "$fecha" +%s)" -lt "$(date -d "$(cat "$ULTIMO_OK")" +%s)" ]; then
    echo "confirmado (ya habia uno mas nuevo)"; exit 0
fi
echo "$fecha" > "$ULTIMO_OK"
mosquitto_pub -h 127.0.0.1 -q 1 -r -t labo/respaldo/ultimo_ok -m "$fecha" || echo "(no pude publicar)"
echo "confirmado: $nombre"
