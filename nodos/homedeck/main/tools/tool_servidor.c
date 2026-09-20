/*
 * tool_servidor.c — Salud del Mac mini que corre todo.
 *
 * Los datos son los que el propio servidor publica en labo/sensor/macmini
 * (el mismo servicio que alimenta la vista "Sistema" de Home Assistant), así
 * que esta pantalla no depende de que HA esté arriba: si el broker vive, acá
 * se ve. De hecho es la forma más rápida de saber si HA se cayó o si el que se
 * cayó es el servidor entero.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ha_service.h"

#include <stdio.h>

static lv_obj_t *s_estado, *s_temp, *s_cpu, *s_disco, *s_uptime;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;

static lv_obj_t *dato(lv_obj_t *parent, const char *etiqueta, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, etiqueta);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 10, y);

    lv_obj_t *v = lv_label_create(parent);
    lv_label_set_text(v, "--");
    lv_obj_set_style_text_font(v, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(v, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(v, LV_ALIGN_TOP_RIGHT, -10, y - 2);
    return v;
}

/* Color según umbral: verde normal, ámbar atento, rojo feo. Los mismos
 * números que usa el monitor del servidor para mandar alertas al celular. */
static uint32_t color_umbral(float v, float aviso, float alarma)
{
    if (v >= alarma) return UI_ALERT;
    if (v >= aviso)  return UI_WARN;
    return UI_OK;
}

static void pintar(void)
{
    ha_servidor_t sv;
    ha_servidor_get(&sv);
    char buf[48];

    if (s_estado) {
        lv_label_set_text(s_estado, sv.online ? "en línea" : "sin señal");
        lv_obj_set_style_text_color(s_estado,
            lv_color_hex(sv.online ? UI_OK : UI_ALERT), 0);
    }
    if (s_temp) {
        snprintf(buf, sizeof(buf), "%.1f °C", (double)sv.temp_c);
        lv_label_set_text(s_temp, buf);
        lv_obj_set_style_text_color(s_temp,
            lv_color_hex(color_umbral(sv.temp_c, 70, 80)), 0);
    }
    if (s_cpu) {
        snprintf(buf, sizeof(buf), "%.0f %%", (double)sv.cpu_pct);
        lv_label_set_text(s_cpu, buf);
        lv_obj_set_style_text_color(s_cpu,
            lv_color_hex(color_umbral(sv.cpu_pct, 80, 95)), 0);
    }
    if (s_disco) {
        snprintf(buf, sizeof(buf), "%.0f %%", (double)sv.disco_pct);
        lv_label_set_text(s_disco, buf);
        lv_obj_set_style_text_color(s_disco,
            lv_color_hex(color_umbral(sv.disco_pct, 85, 95)), 0);
    }
    if (s_uptime) {
        uint32_t m = sv.encendido_min;
        if (m >= 1440)    snprintf(buf, sizeof(buf), "%lu d", (unsigned long)(m / 1440));
        else if (m >= 60) snprintf(buf, sizeof(buf), "%lu h", (unsigned long)(m / 60));
        else              snprintf(buf, sizeof(buf), "%lu min", (unsigned long)m);
        lv_label_set_text(s_uptime, buf);
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t g = ha_generacion();
    if (g == s_gen_vista) return;
    s_gen_vista = g;
    pintar();
}

static void servidor_open(lv_obj_t *parent)
{
    ui_title(parent, "Servidor");

    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 204, 164);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 14);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    s_estado = dato(card, "Estado",    12);
    s_temp   = dato(card, "Temp CPU",  44);
    s_cpu    = dato(card, "CPU",       76);
    s_disco  = dato(card, "Disco",     108);
    s_uptime = dato(card, "Encendido", 140);

    pintar();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 500, NULL);
}

static void servidor_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    s_estado = s_temp = s_cpu = s_disco = s_uptime = NULL;
}

const tool_t tool_servidor = {
    .name = "Servidor",
    .icon = LV_SYMBOL_DRIVE,
    .accent = 0x1ABC9C,
    .open = servidor_open,
    .close = servidor_close,
};
