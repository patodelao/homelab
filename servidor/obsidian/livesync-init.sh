#!/bin/bash
# livesync-init.sh - deja CouchDB listo para Obsidian Self-hosted LiveSync,
# todo por la API /_config, sin pasar por Fauxton.
#
# Idempotente: se puede correr de nuevo (p. ej. tras recrear el contenedor).
# Lee las credenciales de couchdb.env, al lado de este script.
#
#   ./livesync-init.sh                                   # contra 127.0.0.1:5984
#   COUCH_URL=https://homelab.tail32055c.ts.net:6984 ./livesync-init.sh

set -euo pipefail
cd "$(dirname "$0")"
set -a; . ./couchdb.env; set +a
URL=${COUCH_URL:-http://127.0.0.1:5984}
AUTH="$COUCHDB_USER:$COUCHDB_PASSWORD"

# cfg <seccion> <clave> <valor>: el valor va como string JSON ("true", no true)
cfg() {
    curl -fsS -u "$AUTH" -X PUT "$URL/_node/_local/_config/$1/$2" \
         -H 'Content-Type: application/json' \
         -d "$(jq -Rn --arg v "$3" '$v')" > /dev/null
    printf '  [%s] %s = %s\n' "$1" "$2" "$3"
}

echo "esperando a CouchDB en $URL ..."
for _ in $(seq 30); do
    curl -fsS -o /dev/null -u "$AUTH" "$URL/_up" && break
    sleep 2
done
curl -fsS -o /dev/null -u "$AUTH" "$URL/_up" || { echo "ERROR: no responde"; exit 1; }

# 1) Nodo unico y bases de sistema. Sin _users, CouchDB 3 repite
#    database_does_not_exist en el log cada 5 s. No se usa _cluster_setup:
#    con la imagen de Docker (bind_address = any) arranca en "cluster_enabled",
#    no en "cluster_disabled", y es facil saltarse el paso sin enterarse.
echo "nodo unico:"
cfg couchdb single_node true
for db in _users _replicator; do
    code=$(curl -sS -o /dev/null -w '%{http_code}' -u "$AUTH" -X PUT "$URL/$db")
    case $code in
        201|202) echo "  $db: creada" ;;
        412)     echo "  $db: ya estaba" ;;
        *)       echo "ERROR: crear $db dio HTTP $code"; exit 1 ;;
    esac
done

echo "autenticacion:"
cfg chttpd      require_valid_user true
cfg chttpd_auth require_valid_user true
cfg httpd       WWW-Authenticate   'Basic realm="couchdb"'

echo "CORS:"
cfg httpd  enable_cors true            # LiveSync lo revisa; en 3.x manda el de chttpd
cfg chttpd enable_cors true
cfg cors   credentials true
# escritorio (Electron) · iOS (Capacitor) · Android (Capacitor)
cfg cors   origins     'app://obsidian.md,capacitor://localhost,http://localhost'
cfg cors   headers     'accept, authorization, content-type, origin, referer'
cfg cors   methods     'GET, PUT, POST, HEAD, DELETE'
cfg cors   max_age     3600

echo "tamanos (PDFs e imagenes):"
cfg chttpd  max_http_request_size 4294967296   # 4 GB por request (_bulk_docs)
cfg couchdb max_document_size     50000000     # 50 MB por documento (def. 8 MB)

echo "listo."
