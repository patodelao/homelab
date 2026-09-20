/*
 * tool_pc.c — Apagar el PC de escritorio desde el reloj.
 *
 * El estado no es un ping: el PC corre pc_agente.py, que publica su presencia
 * con Last Will. Tras "Apagar", Windows deja la placa de red respondiendo pings
 * un buen rato, asi que un ping mentiria varios minutos; el Last Will avisa en
 * segundos.
 *
 * El apagado pide confirmacion y ademas sale con 20 s de gracia del lado del
 * PC. Dos frenos para lo mismo: esto es una pantalla tactil que vive sobre el
 * escritorio, y un roce no puede costarte lo que estabas haciendo. Mientras
 * corre la cuenta regresiva aparece "Cancelar", que aborta el apagado.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_notify.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <stdio.h>

static lv_obj_t *s_estado, *s_boton_apagar, *s_boton_cancelar, *s_confirm;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;

static void pintar(void)
{
    bool on = ha_pc_encendido();

    if (s_estado) {
        lv_label_set_text(s_estado, on ? "encendido" : "apagado");
        lv_obj_set_style_text_color(s_estado,
            lv_color_hex(on ? UI_OK : UI_MUTED), 0);
    }
    /* Sin PC encendido no hay nada que apagar: el boton se va. */
    if (s_boton_apagar) {
        if (on) lv_obj_clear_flag(s_boton_apagar, LV_OBJ_FLAG_HIDDEN);
        else    lv_obj_add_flag(s_boton_apagar, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_boton_cancelar && !on) {
        lv_obj_add_flag(s_boton_cancelar, LV_OBJ_FLAG_HIDDEN);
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

/* ------------------------------------------------------------ confirmacion */

static void cerrar_confirm(void)
{
    if (s_confirm) { lv_obj_del(s_confirm); s_confirm = NULL; }
}

static void no_cb(lv_event_t *e) { (void)e; cerrar_confirm(); }

static void si_cb(lv_event_t *e)
{
    (void)e;
    cerrar_confirm();
    if (!mqtt_hub_connected()) {
        ui_notify_push("PC", NOTIFY_WARNING, "Sin conexión MQTT");
        return;
    }
    ha_pc_comando("apagar");
    ui_notify_push("PC", NOTIFY_WARNING, "Apagando en 20 s");
    if (s_boton_cancelar) lv_obj_clear_flag(s_boton_cancelar, LV_OBJ_FLAG_HIDDEN);
}

static void apagar_cb(lv_event_t *e)
{
    (void)e;
    if (s_confirm) return;

    s_confirm = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_confirm);
    lv_obj_set_size(s_confirm, 240, 240);
    lv_obj_center(s_confirm);
    lv_obj_set_style_bg_color(s_confirm, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(s_confirm, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_confirm, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(s_confirm);
    lv_label_set_text(t, "¿Apagar el PC?");
    lv_obj_set_style_text_font(t, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -34);

    lv_obj_t *s = lv_label_create(s_confirm);
    lv_label_set_text(s, "se apaga en 20 segundos");
    lv_obj_set_style_text_color(s, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(s, LV_ALIGN_CENTER, 0, -10);

    lv_obj_t *si = ui_pill(s_confirm, "Sí, apagar", UI_ALERT, si_cb, NULL);
    lv_obj_align(si, LV_ALIGN_CENTER, 0, 30);

    lv_obj_t *no = ui_pill(s_confirm, "No", UI_BTN, no_cb, NULL);
    lv_obj_align(no, LV_ALIGN_CENTER, 0, 76);
}

static void cancelar_cb(lv_event_t *e)
{
    (void)e;
    ha_pc_comando("cancelar");
    ui_notify_push("PC", NOTIFY_INFO, "Apagado cancelado");
    if (s_boton_cancelar) lv_obj_add_flag(s_boton_cancelar, LV_OBJ_FLAG_HIDDEN);
}

/* ------------------------------------------------------------------ pantalla */

static void pc_open(lv_obj_t *parent)
{
    ui_title(parent, "PC");

    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 190, 60);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, -40);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *l = lv_label_create(card);
    lv_label_set_text(l, "PC escritorio");
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 10);

    s_estado = lv_label_create(card);
    lv_label_set_text(s_estado, "...");
    lv_obj_set_style_text_font(s_estado, &lv_font_montserrat_16, 0);
    lv_obj_align(s_estado, LV_ALIGN_BOTTOM_MID, 0, -10);

    s_boton_apagar = ui_pill(parent, "Apagar PC", UI_ALERT, apagar_cb, NULL);
    lv_obj_align(s_boton_apagar, LV_ALIGN_CENTER, 0, 26);

    s_boton_cancelar = ui_pill(parent, "Cancelar apagado", UI_BTN, cancelar_cb, NULL);
    lv_obj_align(s_boton_cancelar, LV_ALIGN_CENTER, 0, 72);
    lv_obj_add_flag(s_boton_cancelar, LV_OBJ_FLAG_HIDDEN);   /* solo tras pedirlo */

    pintar();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 400, NULL);
}

static void pc_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    cerrar_confirm();
    s_estado = s_boton_apagar = s_boton_cancelar = NULL;
}

const tool_t tool_pc = {
    .name = "PC",
    .icon = LV_SYMBOL_POWER,
    .accent = 0xE74C3C,
    .open = pc_open,
    .close = pc_close,
};
