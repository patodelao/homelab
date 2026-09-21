/*
 * tool_ajustes.c — Lo poco que hay que poder tocar sin cable.
 *
 * Brillo de la pantalla, datos de red para diagnosticar, y reinicio. Nada más:
 * la configuración de verdad (qué luces hay, qué hace cada escena) vive en el
 * servidor, no acá, así que este equipo no necesita un menú de opciones largo.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_notify.h"
#include "bsp.h"
#include "wifi_manager.h"
#include "mqtt_hub.h"

#include <stdio.h>
#include <string.h>

#include "esp_netif.h"
#include "esp_system.h"
#include "esp_heap_caps.h"

static lv_obj_t *s_brillo_val;

static void brillo_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    int pct = lv_slider_get_value(sl);
    bsp_backlight_set(pct);
    if (s_brillo_val) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d %%", pct);
        lv_label_set_text(s_brillo_val, buf);
    }
}

static void reiniciar_cb(lv_event_t *e)
{
    (void)e;
    ui_notify_push("HomeDeck", NOTIFY_INFO, "Reiniciando...");
    /* Un respiro para que la notificación alcance a dibujarse. */
    lv_timer_handler();
    esp_restart();
}

/* IP actual en texto, o "sin red". */
static void ip_actual(char *buf, size_t len)
{
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (nif && esp_netif_get_ip_info(nif, &ip) == ESP_OK && ip.ip.addr) {
        snprintf(buf, len, IPSTR, IP2STR(&ip.ip));
    } else {
        snprintf(buf, len, "sin red");
    }
}

static void linea(lv_obj_t *parent, const char *etiqueta, const char *valor, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, etiqueta);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 0, y);

    lv_obj_t *v = lv_label_create(parent);
    lv_obj_set_style_text_font(v, UI_FONT_TEXT, 0);
    lv_label_set_text(v, valor);
    lv_obj_set_style_text_color(v, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(v, LV_ALIGN_TOP_RIGHT, 0, y);
}

static void ajustes_open(lv_obj_t *parent)
{
    ui_title(parent, "Ajustes");

    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_remove_style_all(cont);
    lv_obj_set_size(cont, 196, 170);
    lv_obj_align(cont, LV_ALIGN_CENTER, 0, 16);
    lv_obj_set_scroll_dir(cont, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_OFF);

    /* --- brillo --- */
    lv_obj_t *lb = lv_label_create(cont);
    lv_label_set_text(lb, "Brillo");
    lv_obj_set_style_text_color(lb, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(lb, LV_ALIGN_TOP_LEFT, 0, 0);

    s_brillo_val = lv_label_create(cont);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d %%", bsp_backlight_get());
    lv_label_set_text(s_brillo_val, buf);
    lv_obj_set_style_text_color(s_brillo_val, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(s_brillo_val, LV_ALIGN_TOP_RIGHT, 0, 0);

    lv_obj_t *sl = lv_slider_create(cont);
    lv_obj_set_size(sl, 180, 10);
    lv_obj_align(sl, LV_ALIGN_TOP_MID, 0, 24);
    lv_slider_set_range(sl, 5, 100);
    lv_slider_set_value(sl, bsp_backlight_get(), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(UI_TEXT), LV_PART_KNOB);
    lv_obj_add_event_cb(sl, brillo_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* --- red --- */
    char ssid[33] = "";
    wifi_manager_get_ssid(ssid, sizeof(ssid));
    char ip[24];
    ip_actual(ip, sizeof(ip));
    char heap[16];
    snprintf(heap, sizeof(heap), "%u KB",
             (unsigned)(esp_get_free_heap_size() / 1024));

    linea(cont, "WiFi",   wifi_manager_is_connected() ? ssid : "sin conectar", 52);
    linea(cont, "IP",     ip,   76);
    linea(cont, "Broker", mqtt_hub_connected() ? "conectado" : "sin conexión", 100);
    linea(cont, "Libre",  heap, 124);

    lv_obj_t *btn = ui_pill(cont, "Reiniciar", UI_ALERT, reiniciar_cb, NULL);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, 150);
}

static void ajustes_close(void) { s_brillo_val = NULL; }

const tool_t tool_ajustes = {
    .name = "Ajustes",
    .icon = LV_SYMBOL_SETTINGS,
    .accent = 0x7F8C8D,
    .open = ajustes_open,
    .close = ajustes_close,
};
