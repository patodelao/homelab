#!/bin/bash
# recargar.sh — le pide a Home Assistant que recargue sus YAML, sin abrir la
# interfaz. Corre EN el servidor, despues de copiar automations.yaml o
# scripts.yaml:
#
#   ssh homelab homelab/recargar.sh                    automatizaciones
#   ssh homelab homelab/recargar.sh scripts
#   ssh homelab homelab/recargar.sh plantillas         los template: de configuration.yaml
#   ssh homelab homelab/recargar.sh nucleo             homeassistant: (customize: nombres e iconos)
#   ssh homelab homelab/recargar.sh temas              themes/ (y deja homelab como tema por defecto)
#   ssh homelab homelab/recargar.sh todo
#
# Publica en labo/admin/ha/recargar, que escucha la automatizacion
# recargar_por_mqtt. Ese topic esta cerrado a los anonimos en el ACL, asi que
# va con el usuario fleet (las credenciales de teclado.env, sin mostrarlas).
# Espera el acuse de HA: sin acuse, HA no lo recibio (caido, o la automatizacion
# todavia no cargada: la primera vez hay que recargar a mano o reiniciar HA).
#
# El resto de configuration.yaml NO se recarga asi: eso pide reiniciar HA.
# Las plantillas (template:) si: "plantillas" corre template.reload. Y el bloque
# homeassistant: (customize:) tambien: "nucleo" corre reload_core_config. Y los
# temas de themes/: "temas" corre frontend.reload_themes y frontend.set_theme.
#
# "automatizaciones" la hace el script recargar_automatizaciones, no la
# automatizacion que escucha: antes la recarga la borraba a ella misma a mitad de
# camino (InvalidStateError, tres veces el 23-11-2026) y quedaban a medio
# cargar. Si igual volviera a pasar (contesta y despues deja de contestar), lo
# arregla docker restart homeassistant.
set -u
QUE=${1:-automatizaciones}
case $QUE in automatizaciones|scripts|plantillas|nucleo|temas|todo) ;; *)
    echo "uso: $0 [automatizaciones|scripts|plantillas|nucleo|temas|todo]" >&2; exit 2 ;; esac

set -a; . /home/macmini/homelab/teclado.env; set +a
B=(-h 127.0.0.1 -u "$MQTT_USER" -P "$MQTT_PASS")

# Primero suscribirse al acuse, despues pedir: asi no se pierde si HA contesta
# antes de que el suscriptor este listo.
acuse=$(mktemp); trap 'rm -f "$acuse"' EXIT
mosquitto_sub "${B[@]}" -t labo/admin/ha/recargado -C 1 -W 10 > "$acuse" 2>/dev/null &
sub=$!
sleep 0.5
mosquitto_pub "${B[@]}" -q 1 -t labo/admin/ha/recargar -m "$QUE" || { echo "No pude publicar."; exit 1; }
wait $sub
if [ -s "$acuse" ]; then
    echo "HA recargo: $(cat "$acuse")"
else
    echo "HA no contesto en 10 s. Esta corriendo? Esta cargada recargar_por_mqtt?" >&2
    exit 1
fi
