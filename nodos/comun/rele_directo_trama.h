/*
 * rele_directo_trama.h — El camino directo a la lámpara del escritorio: lo que
 * viaja por ESP-NOW entre el HomeDeck y el relé ESP-01S, sin router ni broker
 * de por medio.
 *
 * Lo incluyen los dos firmwares (homedeck/main y esp01_relay/src), así que el
 * formato vive en un solo lugar: si cambia, se recompilan los dos.
 *
 * Por qué ESP-NOW y no Bluetooth: el ESP-01S es un ESP8266 y no tiene BT.
 * ESP-NOW usa la misma radio del WiFi, pero de aparato a aparato, sin pasar
 * por el router. Lo único que comparte con el WiFi es el CANAL: los dos tienen
 * que estar escuchando en el mismo, y por eso, cuando el router desaparece,
 * cada uno se queda quieto en el último canal en que lo vio.
 *
 * --- El intercambio ---------------------------------------------------------
 *
 * Siempre pregunta el reloj y contesta el relé:
 *
 *   CONSULTA  reloj -> relé   "¿cómo estás?"                (cada 15 s)
 *   ORDEN     reloj -> relé   "encendé" / "apagá"
 *   ESTADO    relé -> reloj   la respuesta a cualquiera de las dos
 *
 * La orden dice ON u OFF, nunca "cambiar": el reloj la manda también por MQTT,
 * y si llega por los dos caminos no pasa nada.
 *
 * Dos detalles de radio, medidos (28-10-2026), que no son obvios:
 *   - el reloj manda a 6 Mbps y no a 1: el relé tiene la radio en 802.11g a
 *     secas y no oye 802.11b, que es lo que ESP-NOW usa por defecto;
 *   - el relé contesta por difusión y no al reloj: de a uno, el ESP8266 pone
 *     la MAC de destino donde va el BSSID, y el ESP-IDF 5 del reloj descarta
 *     la trama. La firma y el nonce dicen igual para quién es.
 *
 * --- Por qué nadie más puede mandarla ----------------------------------------
 *
 * Cada trama va firmada con HMAC-SHA256 y una clave que tienen solo los dos
 * (secrets.h del reloj, secrets.ini del relé). Firmar no alcanza: alguien
 * podría GRABAR una orden y repetirla más tarde. Contra eso:
 *
 *   - sesion: el relé la sortea al arrancar. Una orden grabada antes de un
 *     reinicio trae la sesión vieja y se rechaza.
 *   - contador: cada orden lleva uno más que la anterior, y el relé solo
 *     acepta números que no vio. Repetir la última es inofensivo: el relé la
 *     reconoce (mismo número y mismo nonce), contesta y no vuelve a aplicarla.
 *     Por eso el reloj puede reenviarla sin miedo mientras espera respuesta.
 *   - nonce: lo sortea el reloj en cada pedido y el ESTADO lo devuelve. Así el
 *     reloj sabe que la respuesta es a SU pregunta de recién, y no una vieja
 *     grabada.
 *
 * El reloj no guarda sesión ni contador: los aprende de cada ESTADO. Si los
 * tiene viejos (arrancó él, o arrancó el relé), la orden vuelve DESFASADA con
 * los valores actuales y se reenvía con esos. Es un viaje más, de milisegundos.
 */
#pragma once

#include <stdint.h>

#define DIRECTO_VERSION 1

/* tipo */
#define DIRECTO_CONSULTA 1
#define DIRECTO_ORDEN    2
#define DIRECTO_ESTADO   3

/* resultado (solo en ESTADO) */
#define DIRECTO_RES_CONSULTA  0   /* contesta una consulta */
#define DIRECTO_RES_APLICADA  1   /* la orden se cumplió (o ya se había cumplido) */
#define DIRECTO_RES_DESFASADA 2   /* sesión o contador viejos: reenviar con estos */

typedef struct __attribute__((packed)) {
    uint8_t  version;
    uint8_t  tipo;
    uint8_t  valor;      /* ORDEN: lo pedido. ESTADO: cómo quedó. 1 = encendida */
    uint8_t  resultado;
    uint32_t sesion;     /* la del relé; 0 = el reloj todavía no la conoce */
    uint32_t contador;   /* ORDEN: su número. ESTADO: la última que aceptó */
    uint32_t nonce;      /* lo pone el reloj; el ESTADO devuelve el mismo */
    uint8_t  firma[16];  /* HMAC-SHA256 de los DIRECTO_FIRMADOS bytes de arriba,
                          * recortado a 16: alcanza y la trama queda en 32 */
} directo_trama_t;

#define DIRECTO_FIRMADOS 16

#ifdef __cplusplus
static_assert(sizeof(directo_trama_t) == 32, "la trama cambio de tamano");
#else
_Static_assert(sizeof(directo_trama_t) == 32, "la trama cambio de tamano");
#endif
