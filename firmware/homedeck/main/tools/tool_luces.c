/*
 * tool_luces.c — Las luces de la casa.
 *
 * Una baldosa por luz, en una grilla de 2x2 que repite el lugar de su arco en
 * la pantalla de reposo: la mitad izquierda es el escritorio (tira arriba,
 * lámpara abajo) y la derecha, la ampolleta y el techo. Cada luz queda en el
 * mismo sitio en las dos pantallas.
 *
 * Antes era una lista de filas. Con la cuarta luz ya no cabía en el círculo
 * (había que desplazarla para verla) y el detalle se abría con una flecha de
 * 34 px en el canto de la fila. Ahora:
 *
 *   - un toque prende o apaga;
 *   - mantenerla apretada abre el detalle (brillo, temperatura o color), en
 *     las que se pueden regular.
 *
 * El estado es el REAL, que vuelve por MQTT: la baldosa se tiñe del color de
 * la luz cuando está encendida, aunque el cambio venga de la voz, del celular
 * o del interruptor de pared. Y mientras una orden no tiene eco lo dice
 * —"enviando", y "no llegó" si pasa el plazo— en vez de quedarse igual y dejar
 * la duda de si volver a tocar. Ver ha_luz_orden().
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_notify.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <stdint.h>
#include <stdio.h>

/* Medidas de la grilla. Lo primero que corta el círculo son las esquinas de
 * afuera: con estas quedan a unos 6 px del borde. Y 98 de ancho es lo que pide
 * "encendida" (86 px en la fuente de 16) con aire a los lados. */
#define BALDOSA_W    98
#define BALDOSA_H    66
#define BALDOSA_R    22
#define BALDOSA_GAP   6
#define GRILLA_DY   (-1)     /* centro de la grilla respecto del de la pantalla */

/* Dónde va cada luz, y con qué nombre. El nombre es corto a propósito: "Luz de
 * techo" mide 103 px y no entra. */
static const struct { uint8_t col, fila; const char *nombre; } BALDOSA[HA_LUZ_COUNT] = {
    [HA_LUZ_TIRA]      = { 0, 0, "Tira LED"  },
    [HA_LUZ_AMPOLLETA] = { 1, 0, "Ampolleta" },
    [HA_LUZ_LAMPARA]   = { 0, 1, "Lámpara"   },
    [HA_LUZ_PIEZA]     = { 1, 1, "Techo"     },
};

static lv_obj_t *s_baldosas[HA_LUZ_COUNT];
static lv_obj_t *s_nombres[HA_LUZ_COUNT];
static lv_obj_t *s_estados[HA_LUZ_COUNT];
static ha_orden_t s_orden_vista[HA_LUZ_COUNT];
static bool s_alcance_vista[HA_LUZ_COUNT];
static lv_obj_t *s_detalle;            /* overlay del detalle, NULL si cerrado */
static lv_obj_t *s_det_power, *s_det_power_ic;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;
static ha_luz_t s_sel;

/* ------------------------------------------------------------------ detalle */

/* El botón de encendido del detalle sigue al estado real, y su anillo avisa de
 * la orden en camino igual que el borde de la baldosa. */
static void pintar_detalle(void)
{
    if (!s_det_power) return;
    ha_luz_state_t st;
    ha_luz_get(s_sel, &st);
    lv_obj_set_style_bg_color(s_det_power, lv_color_hex(st.on ? UI_OK : UI_BTN), 0);
    lv_obj_set_style_text_color(s_det_power_ic, lv_color_hex(st.on ? UI_BG : UI_TEXT), 0);

    ha_orden_t orden = ha_luz_orden(s_sel);
    lv_obj_set_style_border_color(s_det_power,
        lv_color_hex(orden == HA_ORDEN_SIN_RESPUESTA ? UI_ALERT : UI_TITLE), 0);
    lv_obj_set_style_border_opa(s_det_power,
        orden == HA_ORDEN_NADA ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
}

static void detalle_cerrar_cb(lv_event_t *e)
{
    (void)e;
    if (s_detalle) { lv_obj_del(s_detalle); s_detalle = NULL; }
    s_det_power = s_det_power_ic = NULL;
}

static void power_cb(lv_event_t *e)
{
    (void)e;
    ha_luz_toggle(s_sel);
    pintar_detalle();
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
    lv_obj_set_style_bg_opa(pw, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pw, 3, 0);
    lv_obj_add_event_cb(pw, power_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *pwi = lv_label_create(pw);
    lv_label_set_text(pwi, LV_SYMBOL_POWER);
    lv_obj_center(pwi);
    s_det_power = pw;
    s_det_power_ic = pwi;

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

    pintar_detalle();
}

/* ------------------------------------------------------------------ grilla */

static void pintar_baldosa(ha_luz_t luz)
{
    lv_obj_t *b = s_baldosas[luz];
    if (!b) return;
    ha_luz_state_t st;
    ha_luz_get(luz, &st);
    ha_orden_t orden = ha_luz_orden(luz);
    bool alcanzable = ha_luz_alcanzable(luz);
    s_orden_vista[luz] = orden;
    s_alcance_vista[luz] = alcanzable;

    lv_color_t fondo = lv_color_hex(UI_CARD);
    lv_color_t borde = fondo;
    lv_opa_t borde_opa = LV_OPA_TRANSP;
    uint32_t nombre = UI_TEXT, linea = UI_MUTED;
    char buf[24];

    if (!alcanzable) {
        /* Sin bus o sin el puente (y la lámpara, tampoco por el camino
         * directo), lo que sabemos está viejo: como el arco del reposo, se
         * apaga en vez de mentir con el último estado conocido. */
        snprintf(buf, sizeof(buf), "sin señal");
        nombre = linea = UI_DIM;
    } else {
        if (st.on) {
            /* Encendida, se tiñe de su color. Mezclado con el de la tarjeta y
             * no puro, para que el texto claro se siga leyendo encima de una
             * luz amarilla; el borde sí va puro. */
            lv_color_t c = lv_color_hex(ui_color_luz(luz, &st));
            fondo = lv_color_mix(c, fondo, LV_OPA_40);
            borde = c;
            borde_opa = LV_OPA_COVER;
            linea = UI_TEXT;
        }
        switch (orden) {
        case HA_ORDEN_ENVIANDO:
            snprintf(buf, sizeof(buf), "enviando");
            borde = lv_color_hex(UI_TITLE);
            borde_opa = LV_OPA_COVER;
            linea = UI_TITLE;
            break;
        case HA_ORDEN_SIN_RESPUESTA:
            snprintf(buf, sizeof(buf), "no llegó");
            borde = lv_color_hex(UI_ALERT);
            borde_opa = LV_OPA_COVER;
            linea = UI_ALERT;
            break;
        default:
            if (!st.on)                       snprintf(buf, sizeof(buf), "apagada");
            else if (ha_luz_tiene_brillo(luz)) snprintf(buf, sizeof(buf), "%d %%",
                                                       (st.brillo * 100 + 127) / 255);
            else                              snprintf(buf, sizeof(buf), "encendida");
            break;
        }
    }

    lv_obj_set_style_bg_color(b, fondo, 0);
    lv_obj_set_style_bg_color(b, lv_color_lighten(fondo, LV_OPA_10), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, borde, 0);
    lv_obj_set_style_border_opa(b, borde_opa, 0);
    lv_obj_set_style_text_color(s_nombres[luz], lv_color_hex(nombre), 0);
    lv_label_set_text(s_estados[luz], buf);
    lv_obj_set_style_text_color(s_estados[luz], lv_color_hex(linea), 0);
}

static void pintar(void)
{
    for (int i = 0; i < HA_LUZ_COUNT; i++) pintar_baldosa((ha_luz_t)i);
}

static void tocar_cb(lv_event_t *e)
{
    ha_luz_t luz = (ha_luz_t)(intptr_t)lv_event_get_user_data(e);
    if (!ha_luz_alcanzable(luz)) {
        if (!mqtt_hub_connected()) ui_notify_push("Luces", NOTIFY_WARNING, "Sin conexión MQTT");
        else                       ui_notify_push(ha_luz_nombre(luz), NOTIFY_WARNING, "No disponible");
        return;
    }
    ha_luz_toggle(luz);
    pintar();      /* el "enviando" sale ya, sin esperar la vuelta del timer */
}

static void mantener_cb(lv_event_t *e)
{
    abrir_detalle((ha_luz_t)(intptr_t)lv_event_get_user_data(e));
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    /* Se repinta si cambió algo en la casa, y también si una orden cambió de
     * fase: el plazo vence justamente porque no llegó nada, así que eso no
     * sube la generación. */
    uint32_t g = ha_generacion();
    bool repintar = (g != s_gen_vista);
    for (int i = 0; i < HA_LUZ_COUNT && !repintar; i++)
        repintar = (ha_luz_orden((ha_luz_t)i) != s_orden_vista[i]) ||
                   (ha_luz_alcanzable((ha_luz_t)i) != s_alcance_vista[i]);
    if (!repintar) return;
    s_gen_vista = g;
    pintar();
    pintar_detalle();
}

static void add_baldosa(lv_obj_t *parent, ha_luz_t luz)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, BALDOSA_W, BALDOSA_H);
    int dx = (BALDOSA[luz].col  ? 1 : -1) * (BALDOSA_W + BALDOSA_GAP) / 2;
    int dy = (BALDOSA[luz].fila ? 1 : -1) * (BALDOSA_H + BALDOSA_GAP) / 2;
    lv_obj_align(b, LV_ALIGN_CENTER, dx, GRILLA_DY + dy);
    lv_obj_set_style_radius(b, BALDOSA_R, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);

    /* En las regulables el toque va en SHORT_CLICKED y no en CLICKED: LVGL
     * manda CLICKED también al soltar un long press, y abrir el detalle
     * terminaría además prendiendo o apagando la luz. En las que solo prenden
     * y apagan no hay detalle, así que mantener apretado también cuenta como
     * toque en vez de no hacer nada. */
    void *ud = (void *)(intptr_t)luz;
    if (ha_luz_tiene_brillo(luz)) {
        lv_obj_add_event_cb(b, tocar_cb, LV_EVENT_SHORT_CLICKED, ud);
        lv_obj_add_event_cb(b, mantener_cb, LV_EVENT_LONG_PRESSED, ud);
    } else {
        lv_obj_add_event_cb(b, tocar_cb, LV_EVENT_CLICKED, ud);
    }
    s_baldosas[luz] = b;

    lv_obj_t *n = lv_label_create(b);
    lv_label_set_text(n, BALDOSA[luz].nombre);
    lv_obj_set_style_text_font(n, UI_FONT_TEXT, 0);
    lv_obj_align(n, LV_ALIGN_CENTER, 0, -10);
    s_nombres[luz] = n;

    lv_obj_t *s = lv_label_create(b);
    lv_label_set_text(s, "...");
    lv_obj_set_style_text_font(s, UI_FONT_TEXT, 0);   /* señal, llegó */
    lv_obj_align(s, LV_ALIGN_CENTER, 0, 12);
    s_estados[luz] = s;
}

static void luces_open(lv_obj_t *parent)
{
    ui_title(parent, "Luces");

    for (int i = 0; i < HA_LUZ_COUNT; i++) add_baldosa(parent, (ha_luz_t)i);

    /* El gesto del detalle no se adivina, así que lo dice una pista, con el
     * mismo tono que la de la pantalla de reposo. */
    lv_obj_t *pista = lv_label_create(parent);
    lv_obj_set_style_text_font(pista, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(pista, lv_color_hex(UI_DIM), 0);
    lv_label_set_text(pista, "manten para ajustar");
    lv_obj_align(pista, LV_ALIGN_CENTER, 0, 83);

    pintar();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 300, NULL);
}

static void luces_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    if (s_detalle) { lv_obj_del(s_detalle); s_detalle = NULL; }
    s_det_power = s_det_power_ic = NULL;
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        s_baldosas[i] = NULL; s_nombres[i] = NULL; s_estados[i] = NULL;
    }
}

const tool_t tool_luces = {
    .name = "Luces",
    .icon = LV_SYMBOL_CHARGE,
    .accent = 0xF1C40F,
    .open = luces_open,
    .close = luces_close,
};
