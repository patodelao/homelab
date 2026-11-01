/*
 * modo_juego.c — Cuando el PC tiene un juego al frente, el HomeDeck se vuelve
 * su monitor: abre Rendimiento solo y guarda para después los avisos que no
 * son críticos. Al terminar el juego, vuelve al reposo.
 *
 * El juego lo publica pc_agente.py en labo/nodo/pc/juego (ha_pc_jugando()), y
 * ya trae el margen: cuenta tras 6 s al frente y termina tras 20 s sin juego,
 * así que un Alt-Tab no abre ni cierra nada. La tira LED la maneja HA con el
 * mismo dato (automatización pc_modo_juego).
 *
 * No le quita la pantalla a nadie: Rendimiento se abre solo si el reloj
 * estaba en reposo, en el menú o con la pantalla apagada; si estabas usando
 * otra tool, queda donde estabas. Y al terminar, Rendimiento se cierra solo si
 * lo abrió el modo juego y sigue abierto: si saliste de ahí a mano, no se toca
 * nada. Cerrarlo de verdad importa: abierto mantiene la pantalla encendida y
 * le sigue pidiendo datos al PC.
 */
#include "modo_juego.h"

#include "ha_service.h"
#include "tool.h"
#include "ui_home.h"
#include "ui_menu.h"
#include "ui_notify.h"
#include "ui_power.h"

#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "juego";

extern const tool_t tool_rendimiento;

static bool s_jugando;
static bool s_lo_abri;      /* Rendimiento lo abrió el modo juego */

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    char app[32];
    bool jugando = ha_pc_jugando(app, sizeof(app));
    if (jugando == s_jugando) return;
    s_jugando = jugando;
    ui_notify_set_juego(jugando);

    const tool_t *actual = ui_menu_tool_actual();
    if (jugando) {
        ESP_LOGI(TAG, "empieza: %s", app);
        if (actual == &tool_rendimiento) return;           /* ya estaba ahí */
        if (actual && !ui_power_asleep()) return;          /* estás usando otra cosa */
        if (ui_home_active()) ui_home_hide();
        ui_menu_open_tool(&tool_rendimiento);
        ui_power_wake();
        s_lo_abri = true;
    } else {
        ESP_LOGI(TAG, "termina");
        if (s_lo_abri && actual == &tool_rendimiento) {
            ui_menu_cerrar_tool();
            ui_home_show();
        }
        s_lo_abri = false;
    }
}

void modo_juego_init(void)
{
    lv_timer_create(tick_cb, 1000, NULL);
}
