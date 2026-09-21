/*
 * tool_luces.c — Las luces de la casa.
 *
 * Lista con el estado REAL de cada luz (viene por MQTT, no es fire-and-forget):
 * un toque la prende o apaga, y si la luz se puede regular, el toque en la
 * flecha abre el detalle con brillo, temperatura o color.
 *
 * La lista se redibuja sola cuando cambia algo en la casa —aunque el cambio
 * venga de la voz, del celular o del interruptor de pared— comparando el
 * contador de generación de ha_service.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_notify.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <stdint.h>
#include <stdio.h>

static lv_obj_t *s_list;
static lv_obj_t *s_rows[HA_LUZ_COUNT];
static lv_obj_t *s_dots[HA_LUZ_COUNT];
static lv_obj_t *s_subs[HA_LUZ_COUNT];
static lv_obj_t *s_detalle;            /* overlay del detalle, NULL si cerrado */
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;
static ha_luz_t s_sel;

/* ------------------------------------------------------------------ detalle */

static void detalle_cerrar_cb(lv_event_t *e)
{
    (void)e;
    if (s_detalle) { lv_obj_del(s_detalle); s_detalle = NULL; }
}

static void power_cb(lv_event_t *e)
{
    (void)e;
    ha_luz_toggle(s_sel);
}

static void brillo_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    ha_luz_set_brillo(s_sel, (uint8_t)lv_slider_get_value(sl));
}

static void temp_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    /* El slider va de 0 (fría) a 100 (cálida) para que se entienda; los mireds
     * van al revés, 153 es la más fría y 500 la más cálida. */
    int pct = lv_slider_get_value(sl);
    ha_luz_set_temperatura(s_sel, (uint16_t)(153 + (500 - 153) * pct / 100));
}

/* Colores rápidos para la tira: los tres que se usan de verdad. */
static const struct { const char *txt; uint32_t rgb; } COLORES[] = {
    { "Blanco", 0xFFFFFF },
    { "Cálido", 0xFF9632 },
    { "Azul",   0x3060FF },
};

static void color_cb(lv_event_t *e)
{
    uint32_t c = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    ha_luz_set_rgb(s_sel, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

static void abrir_detalle(ha_luz_t luz)
{
    s_sel = luz;
    ha_luz_state_t st;
    if (!ha_luz_get(luz, &st)) return;

    s_detalle = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_detalle);
    lv_obj_set_size(s_detalle, 240, 240);
    lv_obj_center(s_detalle);
    lv_obj_set_style_bg_color(s_detalle, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(s_detalle, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_detalle, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(s_detalle);
    lv_label_set_text(t, ha_luz_nombre(luz));
    lv_obj_set_style_text_color(t, lv_color_hex(UI_TITLE), 0);
    lv_obj_set_style_text_font(t, UI_FONT_TEXT, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 26);

    /* Botón grande de encendido: es lo que uno busca el 90% de las veces. */
    lv_obj_t *pw = lv_btn_create(s_detalle);
    lv_obj_remove_style_all(pw);
    lv_obj_set_size(pw, 54, 54);
    lv_obj_align(pw, LV_ALIGN_TOP_MID, 0, 50);
    lv_obj_set_style_radius(pw, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(pw, lv_color_hex(st.on ? UI_OK : UI_BTN), 0);
    lv_obj_set_style_bg_opa(pw, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(pw, power_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pwi = lv_label_create(pw);
    lv_label_set_text(pwi, LV_SYMBOL_POWER);
    lv_obj_set_style_text_color(pwi, lv_color_hex(st.on ? UI_BG : UI_TEXT), 0);
    lv_obj_center(pwi);

    int y = 116;

    if (ha_luz_tiene_brillo(luz)) {
        lv_obj_t *l = lv_label_create(s_detalle);
        lv_obj_set_style_text_font(l, UI_FONT_TEXT, 0);
        lv_label_set_text(l, "Brillo");
        lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
        lv_obj_align(l, LV_ALIGN_TOP_LEFT, 30, y - 16);

        lv_obj_t *sl = lv_slider_create(s_detalle);
        lv_obj_set_size(sl, 150, 10);
        lv_obj_align(sl, LV_ALIGN_TOP_MID, 0, y);
        lv_slider_set_range(sl, 1, 255);
        lv_slider_set_value(sl, st.brillo ? st.brillo : 128, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(sl, lv_color_hex(UI_LINE), LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, lv_color_hex(UI_TEXT), LV_PART_KNOB);
        lv_obj_add_event_cb(sl, brillo_cb, LV_EVENT_RELEASED, NULL);
        y += 40;
    }

    if (ha_luz_tiene_temperatura(luz)) {
        lv_obj_t *l = lv_label_create(s_detalle);
        lv_obj_set_style_text_font(l, UI_FONT_TEXT, 0);
        lv_label_set_text(l, "Fría - Cálida");
        lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
        lv_obj_align(l, LV_ALIGN_TOP_LEFT, 30, y - 16);

        lv_obj_t *sl = lv_slider_create(s_detalle);
        lv_obj_set_size(sl, 150, 10);
        lv_obj_align(sl, LV_ALIGN_TOP_MID, 0, y);
        lv_slider_set_range(sl, 0, 100);
        int pct = st.temp_mired ? (st.temp_mired - 153) * 100 / (500 - 153) : 50;
        lv_slider_set_value(sl, pct, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(sl, lv_color_hex(UI_LINE), LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, lv_color_hex(UI_WARN), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, lv_color_hex(UI_TEXT), LV_PART_KNOB);
        lv_obj_add_event_cb(sl, temp_cb, LV_EVENT_RELEASED, NULL);
        y += 40;
    } else if (ha_luz_tiene_color(luz)) {
        lv_obj_t *fila = lv_obj_create(s_detalle);
        lv_obj_remove_style_all(fila);
        lv_obj_set_size(fila, 200, 34);
        lv_obj_align(fila, LV_ALIGN_TOP_MID, 0, y - 6);
        lv_obj_set_flex_flow(fila, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(fila, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(fila, 8, 0);
        for (int i = 0; i < 3; i++) {
            lv_obj_t *b = lv_btn_create(fila);
            lv_obj_remove_style_all(b);
            lv_obj_set_size(b, 32, 32);
            lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(b, lv_color_hex(COLORES[i].rgb), 0);
            lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
            lv_obj_add_event_cb(b, color_cb, LV_EVENT_CLICKED,
                                (void *)(uintptr_t)COLORES[i].rgb);
        }
        y += 40;
    }

    lv_obj_t *volver = ui_pill(s_detalle, "Volver", UI_BTN, detalle_cerrar_cb, NULL);
    lv_obj_align(volver, LV_ALIGN_BOTTOM_MID, 0, -14);
}

/* -------------------------------------------------------------------- lista */

static void fila_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!mqtt_hub_connected()) {
        ui_notify_push("Luces", NOTIFY_WARNING, "Sin conexión MQTT");
        return;
    }
    ha_luz_state_t st;
    ha_luz_get((ha_luz_t)idx, &st);
    if (!st.online) {
        ui_notify_push(ha_luz_nombre(idx), NOTIFY_WARNING, "No disponible");
        return;
    }
    ha_luz_toggle((ha_luz_t)idx);
}

static void detalle_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    abrir_detalle((ha_luz_t)idx);
}

static void pintar(void)
{
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        ha_luz_state_t st;
        if (!ha_luz_get((ha_luz_t)i, &st) || !s_dots[i]) continue;
        uint32_t color = !st.online ? UI_DIM : (st.on ? UI_OK : UI_LINE);
        lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(color), 0);
        if (s_subs[i]) {
            char buf[32];
            if (!st.online)                 snprintf(buf, sizeof(buf), "no disponible");
            else if (!st.on)                snprintf(buf, sizeof(buf), "apagada");
            else if (ha_luz_tiene_brillo(i)) snprintf(buf, sizeof(buf), "%d %%",
                                                     (st.brillo * 100 + 127) / 255);
            else                            snprintf(buf, sizeof(buf), "encendida");
            lv_label_set_text(s_subs[i], buf);
            lv_obj_set_style_text_color(s_subs[i],
                lv_color_hex(st.online ? UI_MUTED : UI_DIM), 0);
        }
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t g = ha_generacion();
    if (g == s_gen_vista) return;      /* nada cambió: no repintar */
    s_gen_vista = g;
    pintar();
}

static void add_fila(int idx)
{
    lv_obj_t *btn = lv_btn_create(s_list);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, 206, 46);
    lv_obj_set_style_radius(btn, 14, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(UI_CARD_PRESS), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, fila_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    s_rows[idx] = btn;

    /* Punto de estado: verde encendida, gris apagada, apagado-oscuro si el
     * puente no la alcanza. Se lee de un vistazo sin leer el texto. */
    lv_obj_t *dot = lv_obj_create(btn);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, 14, 14);
    lv_obj_align(dot, LV_ALIGN_LEFT_MID, 12, 0);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
    s_dots[idx] = dot;

    lv_obj_t *name = lv_label_create(btn);
    lv_label_set_text(name, ha_luz_nombre((ha_luz_t)idx));
    lv_obj_set_style_text_font(name, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(name, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 34, -8);

    lv_obj_t *sub = lv_label_create(btn);
    lv_label_set_text(sub, "...");
    lv_obj_set_style_text_color(sub, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(sub, LV_ALIGN_LEFT_MID, 34, 10);
    s_subs[idx] = sub;

    /* Las regulables llevan flecha: ahí está el detalle. */
    if (ha_luz_tiene_brillo((ha_luz_t)idx)) {
        lv_obj_t *mas = lv_btn_create(btn);
        lv_obj_remove_style_all(mas);
        lv_obj_set_size(mas, 34, 40);
        lv_obj_align(mas, LV_ALIGN_RIGHT_MID, -4, 0);
        lv_obj_set_style_bg_opa(mas, LV_OPA_TRANSP, 0);
        lv_obj_add_event_cb(mas, detalle_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
        lv_obj_t *ic = lv_label_create(mas);
        lv_label_set_text(ic, LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_color(ic, lv_color_hex(UI_TITLE), 0);
        lv_obj_center(ic);
    }
}

static void luces_open(lv_obj_t *parent)
{
    ui_title(parent, "Luces");

    s_list = lv_obj_create(parent);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, 220, 170);
    lv_obj_align(s_list, LV_ALIGN_CENTER, 0, 16);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_list, 8, 0);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);

    for (int i = 0; i < HA_LUZ_COUNT; i++) add_fila(i);

    pintar();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 300, NULL);
}

static void luces_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    if (s_detalle) { lv_obj_del(s_detalle); s_detalle = NULL; }
    s_list = NULL;
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        s_rows[i] = NULL; s_dots[i] = NULL; s_subs[i] = NULL;
    }
}

const tool_t tool_luces = {
    .name = "Luces",
    .icon = LV_SYMBOL_CHARGE,
    .accent = 0xF1C40F,
    .open = luces_open,
    .close = luces_close,
};
