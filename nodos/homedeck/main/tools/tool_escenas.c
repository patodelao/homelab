/*
 * tool_escenas.c — Las escenas de la casa, a un toque.
 *
 * Son los mismos scripts que se piden por voz ("buenas noches", "modo peli").
 * El HomeDeck no los ejecuta: publica el nombre en labo/escena/set y una
 * automatización de Home Assistant lo traduce a script.turn_on. Así la escena
 * vive en un solo lugar —HA— y no hay que reflashear el reloj para cambiarla.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_notify.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <stdint.h>

typedef struct {
    const char *label;
    const char *escena;   /* nombre del script, sin el "script." */
    const char *icon;
    uint32_t accent;
} escena_t;

static const escena_t ESCENAS[] = {
    { "Buenas noches", "buenas_noches",   LV_SYMBOL_POWER,  0x5B6ABF },
    { "Modo peli",     "modo_peli",       LV_SYMBOL_VIDEO,  0x9B59B6 },
    { "Modo trabajo",  "modo_escritorio", LV_SYMBOL_EDIT,   0x1ABC9C },
};
#define ESCENA_COUNT (sizeof(ESCENAS) / sizeof(ESCENAS[0]))

static void escena_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= (int)ESCENA_COUNT) return;

    if (!mqtt_hub_connected()) {
        ui_notify_push("Escenas", NOTIFY_WARNING, "Sin conexión MQTT");
        return;
    }
    ha_escena(ESCENAS[idx].escena);
    ui_notify_push(ESCENAS[idx].label, NOTIFY_INFO, "Escena enviada");
}

static void add_escena(lv_obj_t *list, int idx)
{
    lv_obj_t *btn = lv_btn_create(list);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, 200, 48);
    lv_obj_set_style_radius(btn, 24, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(UI_CARD_PRESS), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, escena_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);

    lv_obj_t *chip = lv_obj_create(btn);
    lv_obj_remove_style_all(chip);
    lv_obj_set_size(chip, 34, 34);
    lv_obj_align(chip, LV_ALIGN_LEFT_MID, 7, 0);
    lv_obj_set_style_radius(chip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(chip, lv_color_hex(ESCENAS[idx].accent), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_clear_flag(chip, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ic = lv_label_create(chip);
    lv_label_set_text(ic, ESCENAS[idx].icon);
    lv_obj_set_style_text_color(ic, lv_color_hex(UI_BG), 0);
    lv_obj_center(ic);

    lv_obj_t *name = lv_label_create(btn);
    lv_label_set_text(name, ESCENAS[idx].label);
    lv_obj_set_style_text_font(name, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(name, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 50, 0);
}

static void escenas_open(lv_obj_t *parent)
{
    ui_title(parent, "Escenas");

    lv_obj_t *list = lv_obj_create(parent);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 216, 168);
    lv_obj_align(list, LV_ALIGN_CENTER, 0, 16);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 10, 0);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    for (int i = 0; i < (int)ESCENA_COUNT; i++) add_escena(list, i);
}

static void escenas_close(void) { }

const tool_t tool_escenas = {
    .name = "Escenas",
    .icon = LV_SYMBOL_LIST,
    .accent = 0x9B59B6,
    .open = escenas_open,
    .close = escenas_close,
};
