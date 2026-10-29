/*
 * alert_service.h — Bus de alertas en segundo plano (MQTT).
 *
 * Escucha `labo/alerta/#` y por cada mensaje emite una notificación flotante
 * vía ui_notify. Así las alertas aparecen aunque estés en otra herramienta o
 * en la pantalla de reposo.
 *
 * Es agnóstico del equipo que las manda: el formato es
 * `{"origen","nivel","msg"}` y sumar una fuente nueva no requiere tocar nada
 * acá. Hoy las publica `servidor/monitor/pi_monitor.py` con la salud del servidor
 * (temperatura, disco), y `servidor/push/homelab_push.py` escucha el mismo bus para
 * reenviarlas al celular.
 *
 * Niveles: "alarma" → rojo, "aviso" → ámbar, "ok" → verde, cualquier otra
 * cosa → azul informativo.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Arranca la escucha. Se puede llamar antes de tener red: la conexión real
 * ocurre cuando haya Wi-Fi (esp-mqtt reintenta solo). Idempotente. */
void alert_service_init(void);

#ifdef __cplusplus
}
#endif
