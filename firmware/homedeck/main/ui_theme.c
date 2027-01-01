/*
 * ui_theme.c — Implementación de las piezas visuales compartidas.
 */
#include "ui_theme.h"

static uint32_t mezclar(uint32_t a, uint32_t b, int parte, int total)
{
    uint32_t out = 0;
    for (int s = 16; s >= 0; s -= 8) {
        int ca = (a >> s) & 0xFF, cb = (b >> s) & 0xFF;
        out |= (uint32_t)(ca + (cb - ca) * parte / total) << s;
    }
    return out;
}

uint32_t ui_color_kelvin(int k)
{
    if (k < 2000) k = 2000;
    if (k > 6500) k = 6500;
    return k < 4000 ? mezclar(0xFF8A2A, 0xFFE6C4, k - 2000, 2000)
                    : mezclar(0xFFE6C4, 0xCFE2FF, k - 4000, 2500);
}

uint32_t ui_color_luz(ha_luz_t luz, const ha_luz_state_t *st)
{
    if (st->modo_color) {
        /* El color dice el tono, no el brillo (que va aparte): se lleva el
         * canal más alto a 255. Si no, un blanco tenue como 85,85,85 se pinta
         * gris y la luz encendida parece apagada. */
        uint32_t m = st->r > st->g ? st->r : st->g;
        if (st->b > m) m = st->b;
        if (m == 0) return 0xFFFFFF;
        return ((st->r * 255 / m) << 16) | ((st->g * 255 / m) << 8) | (st->b * 255 / m);
    }
    switch (luz) {
    case HA_LUZ_LAMPARA:   /* el blanco que tiene, de ambar a azulado */
        return st->temp_mired ? ui_color_kelvin(1000000 / st->temp_mired) : 0xFFD966;
    default:               return 0xBFE0FF;   /* blanco frio               */
    }
}

lv_obj_t *ui_title(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_TITLE), 0);
    lv_label_set_text(l, text);
    /* 18 px desde arriba: más arriba lo recorta el círculo, más abajo se come
     * el espacio del contenido. */
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 18);
    return l;
}

lv_obj_t *ui_card(lv_obj_t *parent, lv_coord_t w, lv_coord_t h,
                  lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, h / 2, 0);   /* píldora */
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    /* Que los gestos lleguen al padre: si no, una lista que ocupa la pantalla
     * se queda con el gesto de volver y la tool no tiene salida. */
    lv_obj_add_flag(card, LV_OBJ_FLAG_EVENT_BUBBLE);

    if (cb) {
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD_PRESS), LV_STATE_PRESSED);
        lv_obj_add_event_cb(card, cb, LV_EVENT_CLICKED, user_data);
    }
    return card;
}

lv_obj_t *ui_pill(lv_obj_t *parent, const char *text, uint32_t color,
                  lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, 120, 38);
    lv_obj_set_style_radius(b, 19, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);

    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, UI_FONT_TEXT, 0);
    /* Sobre un color fuerte el texto va oscuro; sobre uno apagado, claro. */
    bool light_bg = (color == UI_OK) || (color == UI_WARN);
    lv_obj_set_style_text_color(l, lv_color_hex(light_bg ? UI_BG : UI_TEXT), 0);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}
