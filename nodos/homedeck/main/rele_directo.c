/*
 * rele_directo.c — Ver rele_directo.h.
 *
 * Todo el estado del camino vive en una sola tarea: el callback de ESP-NOW (que
 * corre en la tarea del WiFi) y los pedidos de la UI solo le dejan mensajes en
 * una cola. Así la sesión, el contador y lo que está en camino no necesitan
 * lock.
 */
#include "rele_directo.h"
#include "rele_directo_trama.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_now.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mbedtls/md.h"

#include "wifi_manager.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

static const char *TAG = "directo";

#define CONSULTA_MS        15000   /* cada cuánto se le pregunta cómo está */
#define VIVO_MS            40000   /* sin respuesta en este plazo, se da por perdido */
#define REENVIO_MS           250   /* lo que no tiene respuesta se reenvía cada tanto... */
#define PLAZO_ORDEN_MS      2500   /* ...una orden, hasta acá: antes de que la UI diga "no llegó" */
#define PLAZO_CONSULTA_MS    700   /* ...y una consulta, tres veces */
#define RESYNC_MAX             2   /* reenvíos con la sesión y el contador corregidos */

typedef enum { EV_RX, EV_ORDEN, EV_REAFIRMAR } ev_tipo_t;

typedef struct {
    ev_tipo_t tipo;
    bool on;
    int8_t rssi;
    uint8_t mac[6];
    directo_trama_t t;
} evento_t;

static QueueHandle_t s_cola;
static bool s_activo;
static volatile uint32_t s_visto;   /* ms de la última respuesta válida; 0 = nunca */

static uint32_t ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

bool rele_directo_vivo(void)
{
    uint32_t v = s_visto;
    return v && (ms() - v) < VIVO_MS;
}

#ifdef RELE_DIRECTO_CLAVE

static const uint8_t DIFUSION[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

static rele_directo_cb_t s_cb;

/* Lo que se sabe del relé. Se aprende de cada respuesta firmada. */
static uint8_t s_mac[6];
static bool s_mac_ok;           /* hasta saberla, se pregunta a todos (difusión) */
static uint32_t s_sesion;
static uint32_t s_contador;     /* el último número usado o aceptado */
static bool s_on;
static bool s_vivo_avisado;

/* Lo que está en camino: una consulta o una orden, de a una. */
static directo_trama_t s_pedido;
static bool s_pendiente;
static uint32_t s_t0, s_t_envio;
static int s_resync;
static bool s_reafirmar;        /* al llegar la respuesta, mandarla como orden */

/* La radio, despierta mientras se espera respuesta (ver el .h). */
static bool s_despierta;
static uint32_t s_despierta_hasta;

/* Para GET /directo */
static uint32_t s_n_enviadas, s_n_respuestas, s_n_perdidas, s_n_desfasadas, s_rtt;
static int s_rssi;              /* señal de la última respuesta: -90 dBm ya es el borde */
static volatile uint32_t s_n_crudas;               /* toda trama ESP-NOW que llega */
static volatile uint32_t s_n_tx_ok, s_n_tx_falla;  /* el acuse de la radio del relé */
static uint32_t s_n_tx_error;
static esp_err_t s_tx_ultimo_error;
static TaskHandle_t s_tarea;

/* ESP-NOW sale por defecto a 1 Mbps, que es 802.11b, y el relé tiene la radio
 * en 802.11g a secas (ver esp01_relay): a 1 Mbps no le llegaba ni una trama, a
 * 6 Mbps -la más lenta de 11g- todas (28-10-2026). */
static void tasa_11g(const uint8_t *peer)
{
    esp_now_rate_config_t c = { .phymode = WIFI_PHY_MODE_11G, .rate = WIFI_PHY_RATE_6M };
    esp_err_t err = esp_now_set_peer_rate_config(peer, &c);
    if (err != ESP_OK) ESP_LOGW(TAG, "no se pudo fijar la tasa: %s", esp_err_to_name(err));
}

/* Corre en la tarea del WiFi. En difusión siempre dice que salió: el acuse
 * existe solo de a uno. */
static void al_enviar(const uint8_t *mac, esp_now_send_status_t st)
{
    (void)mac;
    if (st == ESP_NOW_SEND_SUCCESS) s_n_tx_ok++;
    else                            s_n_tx_falla++;
}

static void firmar(const directo_trama_t *t, uint8_t out[16])
{
    uint8_t mac[32];
    const char *clave = RELE_DIRECTO_CLAVE;
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                    (const unsigned char *)clave, strlen(clave),
                    (const unsigned char *)t, DIRECTO_FIRMADOS, mac);
    memcpy(out, mac, 16);
}

static bool firma_ok(const directo_trama_t *t)
{
    uint8_t f[16];
    firmar(t, f);
    /* Sin cortar en el primer byte distinto: así el tiempo no delata cuántos
     * acertó. */
    uint8_t d = 0;
    for (int i = 0; i < 16; i++) d |= f[i] ^ t->firma[i];
    return d == 0;
}

/* Despertar son dos cosas: sacar al WiFi del modem-sleep, y abrir la ventana
 * en que ESP-NOW escucha, que fuera de esto queda cerrada (ver la init). */
static void despertar(uint32_t hasta)
{
    if (!s_despierta) {
        wifi_manager_despierto(true);
        esp_now_set_wake_window(UINT16_MAX);
        s_despierta = true;
    }
    s_despierta_hasta = hasta;
}

static void dormir_si_toca(uint32_t ahora)
{
    if (s_despierta && (int32_t)(ahora - s_despierta_hasta) >= 0) {
        esp_now_set_wake_window(0);
        wifi_manager_despierto(false);
        s_despierta = false;
    }
}

static void enviar(void)
{
    /* Despierta ANTES de mandar: el relé contesta en milisegundos. */
    uint32_t ahora = ms();
    despertar(ahora + REENVIO_MS + 50);
    /* Sin router, la radio va al canal donde espera el relé. Si justo está
     * buscando el router no se puede mover: sale igual, y el reenvío vuelve a
     * probar. */
    wifi_manager_al_canal();
    esp_err_t err = esp_now_send(s_mac_ok ? s_mac : DIFUSION, (const uint8_t *)&s_pedido, sizeof(s_pedido));
    if (err != ESP_OK) { s_n_tx_error++; s_tx_ultimo_error = err; }
    s_t_envio = ahora;
    s_n_enviadas++;
}

static void pedir(uint8_t tipo, bool on)
{
    memset(&s_pedido, 0, sizeof(s_pedido));
    s_pedido.version = DIRECTO_VERSION;
    s_pedido.tipo = tipo;
    s_pedido.valor = on ? 1 : 0;
    s_pedido.sesion = s_sesion;
    /* Cada orden lleva un número nuevo, aunque la anterior no haya tenido
     * respuesta: si llegó y lo que se perdió fue la vuelta, con el mismo
     * número el relé la tomaría por un reenvío y no aplicaría la nueva. */
    if (tipo == DIRECTO_ORDEN) s_pedido.contador = ++s_contador;
    s_pedido.nonce = esp_random();
    firmar(&s_pedido, s_pedido.firma);
    s_pendiente = true;
    s_t0 = ms();
    enviar();
}

static void aprender_mac(const uint8_t mac[6])
{
    if (s_mac_ok && memcmp(mac, s_mac, 6) == 0) return;
    if (s_mac_ok) esp_now_del_peer(s_mac);
    esp_now_peer_info_t p = { .channel = 0, .ifidx = WIFI_IF_STA, .encrypt = false };
    memcpy(p.peer_addr, mac, 6);
    if (esp_now_add_peer(&p) != ESP_OK) { s_mac_ok = false; return; }
    tasa_11g(mac);
    memcpy(s_mac, mac, 6);
    s_mac_ok = true;
    ESP_LOGI(TAG, "el relé está en " MACSTR, MAC2STR(mac));
}

static void recibir(const uint8_t mac[6], const directo_trama_t *t, int rssi)
{
    /* Solo sirve la respuesta a lo que está en camino. El nonce lo prueba: una
     * respuesta vieja, grabada y repetida, trae otro. */
    if (t->version != DIRECTO_VERSION || t->tipo != DIRECTO_ESTADO) return;
    if (!s_pendiente || t->nonce != s_pedido.nonce) return;
    if (!firma_ok(t)) { ESP_LOGW(TAG, "respuesta con la firma mala"); return; }

    uint32_t ahora = ms();
    aprender_mac(mac);
    if (t->sesion != s_sesion) {           /* el relé arrancó de nuevo */
        s_sesion = t->sesion;
        s_contador = t->contador;
    } else if (t->contador > s_contador) {
        s_contador = t->contador;
    }
    s_on = t->valor != 0;
    s_visto = ahora;
    s_vivo_avisado = true;
    s_n_respuestas++;
    s_rtt = ahora - s_t0;
    s_rssi = rssi;

    if (s_pedido.tipo == DIRECTO_ORDEN) {
        if (t->resultado == DIRECTO_RES_DESFASADA) {
            /* Ya aprendimos la sesión y el contador: la misma orden, con esos. */
            s_n_desfasadas++;
            if (s_resync++ < RESYNC_MAX) {
                uint32_t t0 = s_t0;
                pedir(DIRECTO_ORDEN, s_pedido.valor);
                s_t0 = t0;                 /* el plazo sigue contando desde el toque */
                return;
            }
            ESP_LOGW(TAG, "la orden sigue desfasada, la dejo");
            s_pendiente = false;
            if (s_cb) s_cb(RELE_DIRECTO_ESTADO, s_on);
        } else {
            s_pendiente = false;
            ESP_LOGI(TAG, "orden cumplida: %s (%lu ms)", s_on ? "ON" : "OFF", (unsigned long)s_rtt);
            if (s_cb) s_cb(RELE_DIRECTO_CONFIRMA, s_on);
        }
    } else {
        s_pendiente = false;
        if (s_cb) s_cb(RELE_DIRECTO_ESTADO, s_on);
        if (s_reafirmar) {
            s_reafirmar = false;
            s_resync = 0;
            pedir(DIRECTO_ORDEN, s_on);
            return;
        }
    }
    s_despierta_hasta = ahora;             /* ya contestó: la radio puede dormir */
}

static void tarea(void *arg)
{
    (void)arg;
    uint32_t prox_consulta = ms() + 3000;  /* que el WiFi alcance a arrancar */
    for (;;) {
        evento_t ev;
        TickType_t espera = pdMS_TO_TICKS((s_pendiente || s_despierta) ? 20 : 500);
        if (xQueueReceive(s_cola, &ev, espera) == pdTRUE) {
            switch (ev.tipo) {
            case EV_RX:
                recibir(ev.mac, &ev.t, ev.rssi);
                break;
            case EV_ORDEN:
                s_resync = 0;
                s_reafirmar = false;
                pedir(DIRECTO_ORDEN, ev.on);   /* pisa lo que hubiera en camino */
                break;
            case EV_REAFIRMAR:
                if (!s_pendiente) { s_reafirmar = true; pedir(DIRECTO_CONSULTA, false); }
                break;
            }
        }

        uint32_t ahora = ms();
        if (s_pendiente) {
            bool orden = s_pedido.tipo == DIRECTO_ORDEN;
            if ((int32_t)(ahora - s_t0) >= (orden ? PLAZO_ORDEN_MS : PLAZO_CONSULTA_MS)) {
                s_pendiente = false;
                s_reafirmar = false;
                s_n_perdidas++;
                if (orden) ESP_LOGW(TAG, "la orden no tuvo respuesta");
            } else if ((int32_t)(ahora - s_t_envio) >= REENVIO_MS) {
                enviar();
            }
        }
        if (!s_pendiente && (int32_t)(ahora - prox_consulta) >= 0) {
            pedir(DIRECTO_CONSULTA, false);
            prox_consulta = ahora + CONSULTA_MS;
        }
        if (s_vivo_avisado && !rele_directo_vivo()) {
            s_vivo_avisado = false;
            ESP_LOGW(TAG, "el relé no contesta");
            if (s_cb) s_cb(RELE_DIRECTO_SE_PERDIO, s_on);
        }
        dormir_si_toca(ahora);
    }
}

/* Corre en la tarea del WiFi: solo copia y encola. */
static void al_recibir(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    s_n_crudas++;
    if (len != sizeof(directo_trama_t)) return;
    evento_t ev = { .tipo = EV_RX, .rssi = info->rx_ctrl ? info->rx_ctrl->rssi : 0 };
    memcpy(ev.mac, info->src_addr, 6);
    memcpy(&ev.t, data, sizeof(ev.t));
    xQueueSend(s_cola, &ev, 0);
}

#endif /* RELE_DIRECTO_CLAVE */

void rele_directo_init(rele_directo_cb_t cb)
{
#ifndef RELE_DIRECTO_CLAVE
    (void)cb;
    ESP_LOGW(TAG, "sin RELE_DIRECTO_CLAVE en secrets.h: la lámpara va solo por MQTT");
#else
    s_cb = cb;
    s_cola = xQueueCreate(6, sizeof(evento_t));
    if (!s_cola || esp_now_init() != ESP_OK) {
        ESP_LOGE(TAG, "ESP-NOW no arrancó");
        return;
    }
    /* Por defecto ESP-NOW deja la radio escuchando siempre, y eso anula el
     * modem-sleep. Acá la ventana se abre solo mientras se espera respuesta. */
    esp_now_set_wake_window(0);
    esp_now_register_recv_cb(al_recibir);
    esp_now_register_send_cb(al_enviar);
    esp_now_peer_info_t p = { .channel = 0, .ifidx = WIFI_IF_STA, .encrypt = false };
    memcpy(p.peer_addr, DIFUSION, 6);
    esp_now_add_peer(&p);
    tasa_11g(DIFUSION);
    /* 4 KB: lo más hondo (contestar, firmar, avisar a ha_service) usa ~2,2 KB. */
    if (xTaskCreate(tarea, "directo", 4096, NULL, 4, &s_tarea) != pdPASS) {
        ESP_LOGE(TAG, "sin memoria para la tarea");
        return;
    }
    s_activo = true;
    ESP_LOGI(TAG, "camino directo a la lámpara abierto");
#endif
}

static void encolar(ev_tipo_t tipo, bool on)
{
    if (!s_activo) return;
    evento_t ev = { .tipo = tipo, .on = on };
    xQueueSend(s_cola, &ev, 0);
}

void rele_directo_pedir(bool on) { encolar(EV_ORDEN, on); }

void rele_directo_reafirmar(void) { encolar(EV_REAFIRMAR, false); }

void rele_directo_resumen(rele_directo_resumen_t *r)
{
    uint32_t v = s_visto;
    r->vivo = rele_directo_vivo();
    r->hace_s = v ? (int)((ms() - v) / 1000) : -1;
#ifdef RELE_DIRECTO_CLAVE
    r->hay_clave = true;
    r->rssi = s_rssi;
#else
    r->hay_clave = false;
    r->rssi = 0;
#endif
}

int rele_directo_diagnostico(char *buf, size_t len)
{
#ifndef RELE_DIRECTO_CLAVE
    return snprintf(buf, len, "{\"clave\":false}");
#else
    uint32_t v = s_visto;
    return snprintf(buf, len,
        "{\"clave\":true,\"activo\":%s,\"vivo\":%s,\"on\":%s,"
        "\"hace_s\":%ld,\"rtt_ms\":%lu,\"rssi\":%d,\"canal\":%d,\"wifi\":%s,"
        "\"rele\":\"" MACSTR "\",\"sesion\":\"%08lx\",\"contador\":%lu,"
        "\"enviadas\":%lu,\"respuestas\":%lu,\"sin_respuesta\":%lu,\"desfasadas\":%lu,"
        "\"crudas\":%lu,\"tx_ok\":%lu,\"tx_falla\":%lu,\"tx_error\":%lu,\"tx_ultimo\":\"%s\","
        "\"pila_libre\":%lu}",
        s_activo ? "true" : "false", rele_directo_vivo() ? "true" : "false",
        s_on ? "true" : "false",
        v ? (long)((ms() - v) / 1000) : -1L, (unsigned long)s_rtt, s_rssi,
        wifi_manager_canal(), wifi_manager_is_connected() ? "true" : "false",
        MAC2STR(s_mac), (unsigned long)s_sesion, (unsigned long)s_contador,
        (unsigned long)s_n_enviadas, (unsigned long)s_n_respuestas,
        (unsigned long)s_n_perdidas, (unsigned long)s_n_desfasadas,
        (unsigned long)s_n_crudas, (unsigned long)s_n_tx_ok, (unsigned long)s_n_tx_falla,
        (unsigned long)s_n_tx_error, s_n_tx_error ? esp_err_to_name(s_tx_ultimo_error) : "-",
        s_tarea ? (unsigned long)uxTaskGetStackHighWaterMark(s_tarea) : 0UL);
#endif
}
