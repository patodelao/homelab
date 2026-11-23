/*
 * buenos_dias.c — La primera vez cada día que la pantalla despierta en la
 * mañana, un aviso con el clima: "Nublado, 12°. Máx 19°. Lluvia 15:00".
 *
 * Es lo que se mira al llegar al escritorio, antes de salir: si hace falta
 * chaqueta o paraguas. El dato lo arma HA (labo/estado/clima, ver
 * ha_service.h) y el texto ha_texto.c.
 *
 * Mismo esquema que modo_juego.c y aviso_apagado.c: un tick por segundo mira
 * el estado. El despertar deja un aviso pendiente, y el pendiente sale apenas
 * se cumple todo lo demás (la franja, la hora, un clima fresco), mientras la
 * pantalla siga despierta. Así el arranque con la pantalla ya encendida cuenta
 * como despertar, y no se pierde el aviso si el clima llega un momento después
 * de encenderla. Al dormirse, el pendiente se descarta: el próximo despertar
 * arma otro.
 *
 * Un aviso por día. El día no se guarda en NVS: si el reloj se reinicia y
 * vuelve a avisar, no pasa nada.
 */
#include "buenos_dias.h"

#include "ha_service.h"
#include "ha_texto.h"
#include "ui_notify.h"
#include "ui_power.h"

#include <time.h>

#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "buenos_dias";

/* La franja de la mañana, en horas locales: [DESDE, HASTA). Antes de las 5 es
 * una visita nocturna al escritorio, no el comienzo del día; después de las 12
 * el "buenos días" ya llega tarde y el clima de la mañana ya se vio. */
#define DESDE_H  5
#define HASTA_H 12

/* Pendiente desde el arranque: encender el reloj cuenta como despertar. */
static bool s_pendiente = true;
static bool s_dormida;
static int  s_dia_avisado = -1;     /* año * 1000 + día del año; -1 = ninguno */

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    bool dormida = ui_power_asleep();
    if (dormida) {
        s_pendiente = false;
    } else if (s_dormida) {
        s_pendiente = true;          /* acaba de despertar */
    }
    s_dormida = dormida;
    if (!s_pendiente) return;

    time_t ahora = time(NULL);
    if (ahora < 1700000000) return;  /* sin hora todavía: sin franja ni día */
    struct tm tm;
    localtime_r(&ahora, &tm);
    if (tm.tm_hour < DESDE_H || tm.tm_hour >= HASTA_H) {
        s_pendiente = false;         /* fuera de la franja: este despertar no cuenta */
        return;
    }
    int dia = (tm.tm_year + 1900) * 1000 + tm.tm_yday;
    if (dia == s_dia_avisado) { s_pendiente = false; return; }

    ha_clima_t c;
    if (!ha_clima(&c) || !ha_clima_vigente(&c, (int64_t)ahora)) return;   /* puede llegar */

    char msg[48];
    ha_texto_buenos_dias(msg, sizeof(msg), &c);
    ESP_LOGI(TAG, "%s", msg);
    ui_notify_push("Buenos días", NOTIFY_INFO, msg);
    s_dia_avisado = dia;
    s_pendiente = false;
}

void buenos_dias_init(void)
{
    lv_timer_create(tick_cb, 1000, NULL);
}
