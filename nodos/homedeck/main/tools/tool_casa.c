/*
 * tool_casa.c — Cómo está la casa ahora, de un vistazo.
 *
 * Un resumen y nada más: si hay alguien, cuántas luces están encendidas, y si
 * el servidor está vivo. Es la pantalla a la que uno vuelve para confirmar que
 * todo quedó como debía antes de salir o de dormir.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <stdio.h>

static lv_obj_t *s_presencia, *s_luces, *s_servidor, *s_broker;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;

/* Fila "etiqueta ....... valor", que es todo lo que necesita un resumen. */
static lv_obj_t *fila(lv_obj_t *parent, const char *etiqueta, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, etiqueta);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 8, y);

    lv_obj_t *v = lv_label_create(parent);
    lv_label_set_text(v, "...");
    lv_obj_set_style_text_font(v, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(v, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(v, LV_ALIGN_TOP_RIGHT, -8, y - 2);
    return v;
}

static void pintar(void)
{
    char buf[48];

    if (s_presencia) {
        bool hay = ha_hay_alguien();
        lv_label_set_text(s_presencia, hay ? "Sí" : "No");
        lv_obj_set_style_text_color(s_presencia,
            lv_color_hex(hay ? UI_OK : UI_MUTED), 0);
    }

    if (s_luces) {
        int n = ha_luces_encendidas();
        if (n == 0)      snprintf(buf, sizeof(buf), "todas apagadas");
        else if (n == 1) snprintf(buf, sizeof(buf), "1 encendida");
        else             snprintf(buf, sizeof(buf), "%d encendidas", n);
        lv_label_set_text(s_luces, buf);
        lv_obj_set_style_text_color(s_luces,
            lv_color_hex(n ? UI_WARN : UI_MUTED), 0);
    }

    if (s_servidor) {
        ha_servidor_t sv;
        ha_servidor_get(&sv);
        if (sv.online) {
            snprintf(buf, sizeof(buf), "%.0f °C", (double)sv.temp_c);
            lv_obj_set_style_text_color(s_servidor, lv_color_hex(UI_OK), 0);
        } else {
            snprintf(buf, sizeof(buf), "sin señal");
            lv_obj_set_style_text_color(s_servidor, lv_color_hex(UI_ALERT), 0);
        }
        lv_label_set_text(s_servidor, buf);
    }

    if (s_broker) {
        bool ok = mqtt_hub_connected();
        lv_label_set_text(s_broker, ok ? "conectado" : "sin conexión");
        lv_obj_set_style_text_color(s_broker,
            lv_color_hex(ok ? UI_OK : UI_ALERT), 0);
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t g = ha_generacion();
    /* El broker no sube la generación (no es un dato de la casa), así que esa
     * fila se repinta siempre; el resto solo cuando algo cambió. */
    if (g != s_gen_vista) {
        s_gen_vista = g;
        pintar();
    } else if (s_broker) {
        bool ok = mqtt_hub_connected();
        lv_label_set_text(s_broker, ok ? "conectado" : "sin conexión");
        lv_obj_set_style_text_color(s_broker,
            lv_color_hex(ok ? UI_OK : UI_ALERT), 0);
    }
}

static void casa_open(lv_obj_t *parent)
{
    ui_title(parent, "Casa");

    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 200, 150);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 16);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    s_presencia = fila(card, "Hay alguien", 16);
    s_luces     = fila(card, "Luces",       50);
    s_servidor  = fila(card, "Servidor",    84);
    s_broker    = fila(card, "Broker",      118);

    pintar();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 500, NULL);
}

static void casa_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    s_presencia = s_luces = s_servidor = s_broker = NULL;
}

const tool_t tool_casa = {
    .name = "Casa",
    .icon = LV_SYMBOL_HOME,
    .accent = 0x2E82C8,
    .open = casa_open,
    .close = casa_close,
};
