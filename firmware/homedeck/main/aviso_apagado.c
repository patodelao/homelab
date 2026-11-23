/*
 * aviso_apagado.c — Cuando el PC empieza una cuenta regresiva para apagarse y
 * la orden NO salió del reloj (la pidió HA, una automatización, el panel), el
 * HomeDeck la muestra: abre la pantalla PC, con su anillo y su Cancelar.
 *
 * Antes la cuenta solo se veía si uno ya estaba en la pantalla PC, o sea si la
 * había pedido desde el reloj. Un apagado de HA corría sus 20 s sin que el
 * aparato del escritorio dijera nada, que es justo donde está el dedo que lo
 * puede cancelar. El dato sale de labo/nodo/pc/apagado (ver ha_service.c).
 *
 * Mismo esquema que modo_juego.c: un tick por segundo mira el estado, y lo que
 * este abrió lo cierra él, solo si sigue abierto. Si saliste a mano, no se toca
 * nada.
 */
#include "aviso_apagado.h"

#include "ha_service.h"
#include "tool.h"
#include "ui_home.h"
#include "ui_menu.h"
#include "ui_notify.h"
#include "ui_power.h"

#include <stdio.h>

#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "aviso_apagado";

extern const tool_t tool_pc;
extern const tool_t tool_rendimiento;

/* Cuanto se deja la pantalla PC abierta despues de que la cuenta termina (se
 * cancelo, o el PC se apago): lo justo para ver como termino. Abierta mantiene
 * la pantalla encendida, asi que no se queda ahi para siempre. */
#define CERRAR_TRAS_S 6

static bool s_corriendo;
static bool s_lo_abri;      /* la pantalla PC la abrio este aviso */
static const tool_t *s_vuelta;  /* lo que estaba abierto antes (NULL = reposo/menu) */
static int  s_cerrar_en;    /* ticks que faltan para cerrarla; 0 = nada pendiente */

static bool hay_cuenta(void)
{
    ha_pc_apagado_t ap = ha_pc_apagado();
    return ap == HA_PC_EN_CURSO || ap == HA_PC_CANCELAR_FALLO;
}

/* Si se le puede quitar la pantalla a lo que esta abierto. Con el reloj en
 * reposo, en el menu o con la pantalla apagada no hay nada que quitarle. En
 * Rendimiento si: es lo que deja abierto el modo juego, y un apagado mientras
 * se juega es justo el caso en que mas importa poder cancelarlo. En cualquier
 * otra tool estas haciendo algo a proposito, y ahi va un aviso en vez de
 * cambiarte la pantalla. */
static bool puedo_abrir(const tool_t *actual)
{
    return actual == NULL || ui_power_asleep() || actual == &tool_rendimiento;
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    bool corriendo = hay_cuenta();
    const tool_t *actual = ui_menu_tool_actual();

    if (corriendo && !s_corriendo) {
        s_cerrar_en = 0;
        int seg = ha_pc_apagado_restante();
        ESP_LOGI(TAG, "el PC se apaga en %d s", seg);
        if (actual == &tool_pc) {
            /* ya estaba ahi: lo normal cuando la orden salio del reloj */
        } else if (puedo_abrir(actual)) {
            if (ui_home_active()) ui_home_hide();
            /* Sobre la tool abierta, sin cerrarla antes: asi el gesto de volver
             * de la pantalla PC lleva a Rendimiento, que es donde estabas. */
            s_vuelta = ui_power_asleep() ? NULL : actual;
            ui_menu_open_tool(&tool_pc);
            ui_power_wake();
            s_lo_abri = true;
        } else {
            /* ALERT y no WARNING: los criticos pasan aunque haya juego o foco. */
            char msg[48];
            snprintf(msg, sizeof(msg), "Se apaga en %d s. Cancelar en PC", seg);
            ui_notify_push("PC", NOTIFY_ALERT, msg);
        }
    } else if (!corriendo && s_corriendo && s_lo_abri) {
        s_cerrar_en = CERRAR_TRAS_S;
    }
    s_corriendo = corriendo;

    if (s_cerrar_en > 0 && --s_cerrar_en == 0) {
        if (s_lo_abri && ui_menu_tool_actual() == &tool_pc) {
            /* Se cancelo en medio de un juego: de vuelta al monitor, que el
             * modo juego sigue a cargo. Si no, al reposo. */
            if (s_vuelta == &tool_rendimiento && ha_pc_encendido()) {
                ui_menu_open_tool(&tool_rendimiento);
            } else {
                ui_menu_cerrar_tool();
                ui_home_show();
            }
        }
        s_lo_abri = false;
        s_vuelta = NULL;
    }
}

void aviso_apagado_init(void)
{
    lv_timer_create(tick_cb, 1000, NULL);
}
