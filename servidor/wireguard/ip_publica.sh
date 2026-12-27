#!/bin/bash
# ip_publica.sh — avisa si cambia la IP pública de la casa, que es a donde
# apunta el túnel WireGuard del celular (Endpoint en celular-pato.conf).
#
# Lo corre homelab-ip-publica.timer cada 10 min, como root (lee y reescribe
# /etc/wireguard). Si la IP cambió: reescribe el Endpoint del .conf, rehace el
# QR y manda un aviso por labo/alerta/homelab (llega al celular por ntfy). El
# aviso NO lleva la IP: ntfy es un servicio de afuera.
#
# DuckDNS: si existe /etc/wireguard/duckdns.env (DOMINIO=... y TOKEN=..., root
# 600), en cada pasada le dice a DuckDNS la IP actual. Así el nombre
# <DOMINIO>.duckdns.org siempre apunta a la casa y el túnel del celular, que
# apunta a ese nombre, sigue andando solo aunque Movistar cambie la IP.
#
#   sudo /home/macmini/homelab/ip_publica.sh      a mano: lo mismo, y dice qué vio
set -u
DUCK=/etc/wireguard/duckdns.env
CONF=${WG_CLIENTE:-/etc/wireguard/celular-pato.conf}
ESTADO=/var/lib/homelab-wg/ip
mkdir -p -m 700 "$(dirname "$ESTADO")"

ip_de() { curl -s -4 -m 8 "$1" | tr -d '[:space:]'; }
es_ip() { [[ $1 =~ ^([0-9]{1,3}\.){3}[0-9]{1,3}$ ]]; }

# Dos fuentes: si una falla o miente, no se reescribe nada por error.
a=$(ip_de https://ifconfig.me/ip); b=$(ip_de https://api.ipify.org)
if ! es_ip "$a" || [ "$a" != "$b" ]; then
    echo "no se pudo saber la IP con seguridad (fuentes: '${a:-nada}' / '${b:-nada}')"; exit 0
fi
if [ -r "$DUCK" ]; then
    # shellcheck disable=SC1090
    . "$DUCK"
    if [ -n "${DOMINIO:-}" ] && [ -n "${TOKEN:-}" ]; then
        # El token va por --config (stdin) para que no aparezca en `ps`.
        r=$(printf 'url = "https://www.duckdns.org/update?domains=%s&token=%s&ip=%s"\n' "$DOMINIO" "$TOKEN" "$a" \
            | curl -s -m 10 --config -)
        [ "$r" = "OK" ] && echo "duckdns: $DOMINIO al día" || echo "duckdns: respondió '${r:-nada}'"
    fi
fi
antes=$(cat "$ESTADO" 2>/dev/null || true)
[ "$a" = "$antes" ] && { echo "sin cambios"; exit 0; }
echo "$a" > "$ESTADO"
[ -z "$antes" ] && { echo "primera vez: se anota la IP"; exit 0; }

if [ -f "$CONF" ]; then
    sed -i -E "s/^(Endpoint *= *)[0-9.]+(:[0-9]+)/\1$a\2/" "$CONF"
    command -v qrencode >/dev/null && qrencode -t png -s 8 -o "${CONF%.conf}.png" < "$CONF"
fi
if [ -n "${DOMINIO:-}" ]; then
    msg="Cambió la IP de la casa; DuckDNS ya la tiene, el túnel del celular sigue solo"
else
    msg="Cambió la IP de la casa: el túnel WireGuard del celular necesita el archivo nuevo (ver servidor/wireguard/README.md)"
fi
mosquitto_pub -h 127.0.0.1 -t labo/alerta/homelab -m "{\"origen\": \"Home-lab\", \"nivel\": \"aviso\", \"msg\": \"$msg\"}"
echo "la IP cambió: Endpoint actualizado y aviso enviado"
