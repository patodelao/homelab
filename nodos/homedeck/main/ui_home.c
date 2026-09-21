/*
 * ui_home.c — Pantalla de reposo. Ver ui_home.h.
 */
#include "ui_home.h"

#include <stdio.h>
#include <time.h>

#include "lvgl.h"

#include "ui_theme.h"
#include "ha_service.h"
#include "wifi_manager.h"
#include "mqtt_hub.h"

static lv_obj_t *s_scr;          /* capa completa; NULL = oculta */
static lv_obj_t *s_hora, *s_fecha, *s_resumen, *s_icono_wifi;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;

static void tocar_cb(lv_event_t *e)
{
    (void)e;
    ui_home_hide();
}

static void pintar_hora(void)
{
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);

    char buf[16];
    if (s_hora) {
        snprintf(buf, sizeof(buf), "%02d:%02d", tmv.tm_hour, tmv.tm_min);
        lv_label_set_text(s_hora, buf);
    }
    if (s_fecha) {
        static const char *DIAS[] = { "dom", "lun", "mar", "mié",
                                      "jue", "vie", "sáb" };
        char f[32];
        snprintf(f, sizeof(f), "%s %d", DIAS[tmv.tm_wday % 7], tmv.tm_mday);
        lv_label_set_text(s_fecha, f);
    }
}

static void pintar_casa(void)
{
    if (!s_resumen) return;
    char buf[64];
    int n = ha_luces_encendidas();

    if (!mqtt_hub_connected()) {
        snprintf(buf, sizeof(buf), "sin conexión");
        lv_obj_set_style_text_color(s_resumen, lv_color_hex(UI_ALERT), 0);
    } else if (n == 0) {
        snprintf(buf, sizeof(buf), "todo apagado");
        lv_obj_set_style_text_color(s_resumen, lv_color_hex(UI_MUTED), 0);
    } else {
        snprintf(buf, sizeof(buf), n == 1 ? "%d luz encendida"
                                          : "%d luces encendidas", n);
        lv_obj_set_style_text_color(s_resumen, lv_color_hex(UI_WARN), 0);
    }
    lv_label_set_text(s_resumen, buf);

    if (s_icono_wifi) {
        if (wifi_manager_is_connected()) lv_obj_clear_flag(s_icono_wifi, LV_OBJ_FLAG_HIDDEN);
        else                             lv_obj_add_flag(s_icono_wifi, LV_OBJ_FLAG_HIDDEN);
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    pintar_hora();
    uint32_t g = ha_generacion();
    if (g != s_gen_vista) {
        s_gen_vista = g;
        pintar_casa();
    }
}

void ui_home_show(void)
{
    if (s_scr) return;

    s_scr = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_scr);
    lv_obj_set_size(s_scr, 240, 240);
    lv_obj_center(s_scr);
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(UI_SCREEN), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_scr, tocar_cb, LV_EVENT_CLICKED, NULL);

    s_icono_wifi = lv_label_create(s_scr);
    lv_label_set_text(s_icono_wifi, LV_SYMBOL_WIFI);
    lv_obj_set_style_text_color(s_icono_wifi, lv_color_hex(UI_TITLE), 0);
    lv_obj_align(s_icono_wifi, LV_ALIGN_TOP_MID, 0, 34);

    s_hora = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_hora, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_hora, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(s_hora, LV_ALIGN_CENTER, 0, -14);

    s_fecha = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_fecha, UI_FONT_TEXT, 0);   /* mie, sab */
    lv_obj_set_style_text_color(s_fecha, lv_color_hex(UI_TITLE), 0);
    lv_obj_align(s_fecha, LV_ALIGN_CENTER, 0, 22);

    s_resumen = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_resumen, UI_FONT_TEXT, 0);  /* sin conexion */
    lv_obj_set_style_text_color(s_resumen, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(s_resumen, LV_ALIGN_CENTER, 0, 56);

    pintar_hora();
    pintar_casa();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 1000, NULL);
}

void ui_home_hide(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    if (s_scr)   { lv_obj_del(s_scr); s_scr = NULL; }
    s_hora = s_fecha = s_resumen = s_icono_wifi = NULL;
}

bool ui_home_active(void) { return s_scr != NULL; }
