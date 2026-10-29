/*
 * rele_directo.h — La lámpara del escritorio sin router ni broker: el reloj le
 * habla directo al relé ESP-01S por ESP-NOW.
 *
 * Es un SEGUNDO camino, no un reemplazo. Cada orden a la lámpara sale por MQTT
 * como siempre y, a la vez, por acá; la orden dice "encender" o "apagar" y no
 * "cambiar", así que si llega por los dos lados no pasa nada. Sirve justo
 * cuando MQTT no: el router colgado, el Mac mini apagado, o el relé que perdió
 * el broker pero sigue a un metro del reloj.
 *
 * Además de las órdenes, el reloj le pregunta cómo está cada 15 s. Con eso
 * sabe si el camino está vivo, y en qué estado está la lámpara aunque no haya
 * broker que lo cuente.
 *
 * El formato de la trama, y por qué nadie más puede mandarla, está en
 * firmware/comun/rele_directo_trama.h.
 *
 * La radio: con el WiFi en modem-sleep (lo pide la batería, ver
 * wifi_manager.c) el reloj no escucha casi nunca, y la respuesta del relé se
 * perdería. Así que la despierta solo mientras espera una respuesta.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    RELE_DIRECTO_ESTADO,     /* contestó una consulta: así está la lámpara */
    RELE_DIRECTO_CONFIRMA,   /* contestó una orden: la cumplió, y así quedó */
    RELE_DIRECTO_SE_PERDIO,  /* hace rato que no contesta */
} rele_directo_aviso_t;

/* Corre en la tarea del camino directo, no en la de la UI. */
typedef void (*rele_directo_cb_t)(rele_directo_aviso_t aviso, bool on);

/* Llamar después de wifi_manager_init(): ESP-NOW necesita el WiFi arrancado.
 * Sin RELE_DIRECTO_CLAVE en secrets.h no hace nada y el camino queda cerrado. */
void rele_directo_init(rele_directo_cb_t cb);

/* Pide encender o apagar. No bloquea: la reenvía sola hasta que el relé
 * conteste, durante un poco menos que la espera de la UI (HA_LUZ_ACK_TIMEOUT_MS). */
void rele_directo_pedir(bool on);

/* true si el relé contestó por este camino hace poco. */
bool rele_directo_vivo(void);

/* Para probar el camino sin tocar la lámpara: pregunta cómo está y le manda
 * eso mismo como orden. Recorre todo -la firma, el contador, la confirmación-
 * y la luz no cambia. */
void rele_directo_reafirmar(void);

/* Lo justo para mostrarlo en pantalla (Ajustes > Enlaces). */
typedef struct {
    bool hay_clave;    /* sin RELE_DIRECTO_CLAVE el camino no existe */
    bool vivo;
    int hace_s;        /* desde la última respuesta; -1 si nunca contestó */
    int rssi;          /* de esa respuesta, en dBm */
} rele_directo_resumen_t;

void rele_directo_resumen(rele_directo_resumen_t *r);

/* JSON con lo que se sabe del camino, para GET /directo. */
int rele_directo_diagnostico(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
