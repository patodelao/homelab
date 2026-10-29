/*
 * ota_server.h — Actualizar el firmware por WiFi, sin cable.
 *
 * Un servidor HTTP mínimo con dos rutas:
 *
 *   GET  /                    -> página de estado (versión, IP, cómo actualizar)
 *   POST /update?key=<CLAVE>  -> recibe el .bin y reinicia en la ranura nueva
 *
 * REGLA IMPORTANTE (aprendida a los golpes en los nodos anteriores): esto
 * arranca **con la red y nada más**, nunca detrás de MQTT ni de ninguna otra
 * condición. Si el OTA dependiera del broker, un firmware que rompa el cliente
 * MQTT dejaría al equipo sin forma de actualizarse: habría que ir con el cable
 * justamente cuando el equipo está en su peor momento. El OTA es la salida de
 * emergencia; una salida de emergencia no se cierra con llave.
 *
 * Hay dos ranuras de aplicación (ota_0 / ota_1, ver partitions.csv): el
 * firmware nuevo se escribe en la que NO está corriendo, y el arranque recién
 * se cambia cuando el binario se validó entero. Una subida cortada no rompe
 * nada: sigue arrancando el viejo.
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Arranca el servidor (idempotente). Llamar apenas esté inicializada la red. */
void ota_server_start(void);

/* true si el servidor está escuchando. */
bool ota_server_running(void);

#ifdef __cplusplus
}
#endif
