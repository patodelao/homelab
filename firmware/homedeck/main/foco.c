/*
 * foco.c — El modo foco: un rato de trabajo, y después una pausa.
 *
 * Se elige cuánto trabajar en la tool Foco (tools/tool_foco.c) y desde ahí
 * corre solo, aunque se cierre la tool o se apague la pantalla:
 *
 *   - Mientras se trabaja, los avisos que no son críticos van al historial
 *     (ui_notify_set_foco), la mascota se concentra y la línea del reposo dice
 *     cuánto falta.
 *   - Al terminar, la mascota festeja y empieza sola la pausa: 5 min si se
 *     trabajó hasta 30, 10 si más. El aviso de fin dice cuántos avisos
 *     esperaron.
 *   - Al terminar la pausa, otro aviso, y vuelve a nada.
 *
 * El estado va retenido a labo/estado/foco ("trabajo", "pausa", "nada"): con
 * eso HA tiñe la tira LED del escritorio (automatización foco_tira). Si el
 * reloj se reinicia a mitad de un rato, el foco se pierde y publica "nada", así
 * la tira no queda de un color para siempre.
 *
 * La cuenta la lleva lv_tick, en ms: alcanza para 90 min sin vueltas.
 */
#include "foco.h"

#include "mascota.h"
#include "mqtt_hub.h"
#include "ui_notify.h"

#include "esp_log.h"
#include "lvgl.h"

#include <stdio.h>

static const char *TAG = "foco";

#define T_FOCO "labo/estado/foco"

static const char *const NOMBRE[] = {
    [FOCO_NADA] = "nada", [FOCO_TRABAJO] = "trabajo", [FOCO_PAUSA] = "pausa",
};

static foco_estado_t s_estado = FOCO_NADA;
static uint32_t s_inicio, s_dura_ms;
static int s_minutos = 25;
static int s_publicado = -1;        /* lo último que tiene el broker; -1 = nada */

int foco_pausa_min(int minutos)
{
    return minutos <= 30 ? 5 : 10;
}

static void publicar(void)
{
    if (!mqtt_hub_connected()) {
        s_publicado = -1;            /* al volver la conexión, se repite */
        return;
    }
    if (s_publicado == (int)s_estado) return;
    if (mqtt_hub_publish(T_FOCO, NOMBRE[s_estado], 1, true) >= 0) s_publicado = s_estado;
}

static void pasar(foco_estado_t e, uint32_t dura_ms)
{
    s_estado = e;
    s_inicio = lv_tick_get();
    s_dura_ms = dura_ms;
    ui_notify_set_foco(e == FOCO_TRABAJO);
    ESP_LOGI(TAG, "%s (%lu min)", NOMBRE[e], (unsigned long)(dura_ms / 60000));
    publicar();
}

void foco_empezar(int minutos)
{
    if (minutos < 1) minutos = 1;
    s_minutos = minutos;
    ui_notify_retenidos_tomar();     /* la cuenta de avisos arranca de cero */
    pasar(FOCO_TRABAJO, (uint32_t)minutos * 60000u);
}

void foco_terminar(void)
{
    if (s_estado == FOCO_NADA) return;
    bool trabajando = s_estado == FOCO_TRABAJO;
    pasar(FOCO_NADA, 0);
    uint32_t n = ui_notify_retenidos_tomar();
    if (trabajando && n) {
        char msg[48];
        snprintf(msg, sizeof(msg), n == 1 ? "1 aviso esperó en Alertas"
                                          : "%lu avisos esperaron en Alertas",
                 (unsigned long)n);
        ui_notify_push("Foco", NOTIFY_INFO, msg);
    }
}

foco_estado_t foco_estado(void) { return s_estado; }
uint32_t foco_total_ms(void)    { return s_estado == FOCO_NADA ? 0 : s_dura_ms; }
int foco_minutos(void)          { return s_minutos; }

uint32_t foco_restante_ms(void)
{
    if (s_estado == FOCO_NADA) return 0;
    uint32_t pasado = lv_tick_get() - s_inicio;
    return pasado >= s_dura_ms ? 0 : s_dura_ms - pasado;
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    publicar();
    if (s_estado == FOCO_NADA || foco_restante_ms() > 0) return;

    if (s_estado == FOCO_TRABAJO) {
        int pausa = foco_pausa_min(s_minutos);
        pasar(FOCO_PAUSA, (uint32_t)pausa * 60000u);   /* antes del aviso: ya no calla */
        uint32_t n = ui_notify_retenidos_tomar();
        char msg[64];
        if (n) snprintf(msg, sizeof(msg), "Pausa de %d min. %lu %s", pausa,
                        (unsigned long)n, n == 1 ? "aviso esperó" : "avisos esperaron");
        else   snprintf(msg, sizeof(msg), "¡Listo! Pausa de %d min", pausa);
        ui_notify_push("Foco", NOTIFY_SUCCESS, msg);
        mascota_festejar();
    } else {
        pasar(FOCO_NADA, 0);
        ui_notify_push("Foco", NOTIFY_INFO, "Terminó la pausa");
    }
}

void foco_init(void)
{
    lv_timer_create(tick_cb, 1000, NULL);
}
