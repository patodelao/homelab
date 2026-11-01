/*
 * tool_casa.c — Cómo está la casa ahora, de un vistazo: quién está, qué luces
 * quedaron prendidas y cómo anda el servidor.
 *
 * Es la pantalla a la que uno vuelve para confirmar que todo quedó como debía
 * antes de salir o de dormir. Hasta el 28-10-2026 eran dos, Casa y Servidor,
 * hechas de tablas de texto pensadas para una pantalla cuadrada: el círculo
 * les recortaba las esquinas ("conectado", "Encendido 1 h") y repetían datos
 * (la temperatura del servidor salía en las dos). Ahora es una sola, armada
 * para el círculo, de arriba a abajo:
 *
 *   - si hay alguien (lo publica HA en labo/estado/presencia);
 *   - las luces: un punto por luz, del mismo color que su arco en el reposo
 *     (hueco si no se la alcanza), y cuántas hay prendidas. Un toque abre Luces;
 *   - el servidor: si está en línea y hace cuánto, y tres aros (temperatura,
 *     CPU y disco) que se tiñen con los mismos umbrales que usa el monitor del
 *     servidor para mandar alertas al celular. Los datos son los que el Mac
 *     publica en labo/sensor/macmini, así que se ven aunque HA esté caído.
 *     Tocar un aro abre su historial de 24 h (tool_historial.c);
 *   - el broker, que es por donde llega todo lo anterior.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_menu.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

extern const tool_t tool_luces;
extern void historial_abrir(ha_hist_t que);

#define ARO_D     64      /* diámetro de los aros del servidor */
#define ARO_W      6
#define ARO_Y     30      /* su centro, desde el de la pantalla */
#define ARO_DX    66      /* separación entre aros */

typedef struct {
    lv_obj_t *arco, *valor;
} aro_t;

static lv_obj_t *s_presencia, *s_luces_txt, *s_punto[HA_LUZ_COUNT];
static lv_obj_t *s_servidor, *s_broker_punto, *s_broker;
static aro_t s_temp, s_cpu, s_disco;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;
static int s_broker_vista = -1;

static void texto(lv_obj_t *lbl, const char *txt)
{
    if (!lbl) return;
    const char *actual = lv_label_get_text(lbl);
    if (actual && strcmp(actual, txt) == 0) return;
    lv_label_set_text(lbl, txt);
}

/* Color según umbral: verde normal, ámbar atento, rojo feo. Los mismos
 * números que usa el monitor del servidor para mandar alertas al celular. */
static uint32_t color_umbral(float v, float aviso, float alarma)
{
    if (v >= alarma) return UI_ALERT;
    if (v >= aviso)  return UI_WARN;
    return UI_OK;
}

static void aro_cb(lv_event_t *e)
{
    historial_abrir((ha_hist_t)(intptr_t)lv_event_get_user_data(e));
}

/* Un aro abierto abajo, como un velocímetro: el nombre va en el hueco y el
 * valor al medio. Debajo, una zona que se toca para abrir su historial: el
 * arco no puede ser el que se toca, porque un lv_arc tocable cambia de valor
 * al arrastrarlo. Va antes que el arco, así queda detrás y, apretada, se ve
 * como un fondo que se ilumina. */
static void aro_crear(aro_t *a, lv_obj_t *parent, int dx, const char *nombre, ha_hist_t que)
{
    lv_obj_t *toque = lv_obj_create(parent);
    lv_obj_remove_style_all(toque);
    lv_obj_set_size(toque, ARO_D + 2, ARO_D + 14);
    lv_obj_align(toque, LV_ALIGN_CENTER, dx, ARO_Y + 6);
    lv_obj_set_style_radius(toque, 16, 0);
    lv_obj_set_style_bg_color(toque, lv_color_hex(UI_CARD_PRESS), 0);
    lv_obj_set_style_bg_opa(toque, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(toque, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_clear_flag(toque, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(toque, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(toque, aro_cb, LV_EVENT_CLICKED, (void *)(intptr_t)que);

    a->arco = lv_arc_create(parent);
    lv_obj_set_size(a->arco, ARO_D, ARO_D);
    lv_obj_align(a->arco, LV_ALIGN_CENTER, dx, ARO_Y);
    lv_obj_remove_style(a->arco, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(a->arco, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(a->arco, 135);
    lv_arc_set_bg_angles(a->arco, 0, 270);
    lv_arc_set_range(a->arco, 0, 100);
    lv_arc_set_value(a->arco, 0);
    lv_obj_set_style_arc_width(a->arco, ARO_W, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a->arco, lv_color_hex(UI_CARD), LV_PART_MAIN);
    lv_obj_set_style_arc_width(a->arco, ARO_W, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a->arco, true, LV_PART_INDICATOR);

    a->valor = lv_label_create(parent);
    lv_obj_set_style_text_font(a->valor, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(a->valor, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(a->valor, "--");
    lv_obj_align(a->valor, LV_ALIGN_CENTER, dx, ARO_Y - 3);

    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_label_set_text(l, nombre);
    lv_obj_align(l, LV_ALIGN_CENTER, dx, ARO_Y + ARO_D / 2 - 2);
}

/* 'lleno' de 0 a 100; 'txt' NULL = sin dato. */
static void aro_set(aro_t *a, float lleno, const char *txt, uint32_t color)
{
    if (!a->arco) return;
    int v = txt ? (int)lroundf(fminf(fmaxf(lleno, 0.0f), 100.0f)) : 0;
    if (lv_arc_get_value(a->arco) != v) lv_arc_set_value(a->arco, v);
    lv_obj_set_style_arc_color(a->arco, lv_color_hex(color), LV_PART_INDICATOR);
    texto(a->valor, txt ? txt : "--");
}

static void encendido(char *out, size_t n, uint32_t min)
{
    if (min >= 1440)    snprintf(out, n, "%lu d", (unsigned long)(min / 1440));
    else if (min >= 60) snprintf(out, n, "%lu h", (unsigned long)(min / 60));
    else                snprintf(out, n, "%lu min", (unsigned long)min);
}

static void pintar_broker(void)
{
    int ok = mqtt_hub_connected() ? 1 : 0;
    if (ok == s_broker_vista) return;
    s_broker_vista = ok;
    texto(s_broker, ok ? "broker conectado" : "sin broker");
    lv_obj_set_style_bg_color(s_broker_punto, lv_color_hex(ok ? UI_OK : UI_ALERT), 0);
}

static void pintar(void)
{
    char buf[64];

    bool hay = ha_hay_alguien();
    texto(s_presencia, hay ? "Hay alguien en casa" : "No hay nadie");
    lv_obj_set_style_text_color(s_presencia, lv_color_hex(hay ? UI_OK : UI_MUTED), 0);

    /* Las luces: el punto de cada una y cuántas quedaron prendidas. */
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        ha_luz_state_t st;
        ha_luz_get((ha_luz_t)i, &st);
        bool alcanza = ha_luz_alcanzable((ha_luz_t)i);
        lv_obj_t *p = s_punto[i];
        if (!alcanza) {
            lv_obj_set_style_bg_opa(p, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(p, 2, 0);
        } else {
            lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(p, 0, 0);
            lv_obj_set_style_bg_color(p, lv_color_hex(st.on ? ui_color_luz((ha_luz_t)i, &st)
                                                            : UI_LINE), 0);
        }
    }
    int n = ha_luces_encendidas();
    if (n == 0)      snprintf(buf, sizeof(buf), "luces apagadas");
    else if (n == 1) snprintf(buf, sizeof(buf), "1 encendida");
    else             snprintf(buf, sizeof(buf), "%d encendidas", n);
    texto(s_luces_txt, buf);
    lv_obj_set_style_text_color(s_luces_txt, lv_color_hex(n ? UI_TEXT : UI_MUTED), 0);

    /* El servidor. */
    ha_servidor_t sv;
    ha_servidor_get(&sv);
    if (sv.online) {
        char enc[12];
        encendido(enc, sizeof(enc), sv.encendido_min);
        /* Entre paréntesis y no con un punto medio: font_text_16 no lo trae. */
        snprintf(buf, sizeof(buf), "Servidor #%06lX en línea# (%s)",
                 (unsigned long)UI_OK, enc);
    } else {
        snprintf(buf, sizeof(buf), "Servidor #%06lX sin señal#", (unsigned long)UI_ALERT);
    }
    texto(s_servidor, buf);

    if (sv.online) {
        char t[12];
        snprintf(t, sizeof(t), "%.0f°", (double)sv.temp_c);
        /* De 30 a 90 °C: un Mac mini tranquilo anda por los 40. */
        aro_set(&s_temp, (sv.temp_c - 30.0f) * 100.0f / 60.0f, t,
                color_umbral(sv.temp_c, 70, 80));
        snprintf(t, sizeof(t), "%.0f%%", (double)sv.cpu_pct);
        aro_set(&s_cpu, sv.cpu_pct, t, color_umbral(sv.cpu_pct, 80, 95));
        snprintf(t, sizeof(t), "%.0f%%", (double)sv.disco_pct);
        aro_set(&s_disco, sv.disco_pct, t, color_umbral(sv.disco_pct, 85, 95));
    } else {
        aro_set(&s_temp, 0, NULL, UI_DIM);
        aro_set(&s_cpu, 0, NULL, UI_DIM);
        aro_set(&s_disco, 0, NULL, UI_DIM);
    }

    pintar_broker();
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t g = ha_generacion();
    /* El broker no sube la generación (no es un dato de la casa), así que se
     * mira siempre; el resto solo cuando algo cambió. */
    if (g != s_gen_vista) {
        s_gen_vista = g;
        pintar();
    } else {
        pintar_broker();
    }
}

static void luces_cb(lv_event_t *e)
{
    (void)e;
    ui_menu_open_tool(&tool_luces);
}

static void casa_open(lv_obj_t *parent)
{
    ui_title(parent, "Casa");

    s_presencia = lv_label_create(parent);
    lv_obj_set_style_text_font(s_presencia, UI_FONT_TEXT, 0);
    lv_label_set_text(s_presencia, "");
    lv_obj_align(s_presencia, LV_ALIGN_CENTER, 0, -72);

    /* Las luces, en una píldora que se toca para ir a Luces. 4 puntos y
     * "luces apagadas" suman ~185 px: con 184 el primer punto quedaba cortado.
     * Más de 204 no cabe: a esa altura el círculo deja ~210. */
    lv_obj_t *luces = ui_card(parent, 204, 32, luces_cb, NULL);
    lv_obj_align(luces, LV_ALIGN_CENTER, 0, -42);
    lv_obj_set_flex_flow(luces, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(luces, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(luces, 5, 0);
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        lv_obj_t *p = lv_obj_create(luces);
        lv_obj_remove_style_all(p);
        lv_obj_set_size(p, 10, 10);
        lv_obj_set_style_radius(p, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_color(p, lv_color_hex(UI_DIM), 0);
        lv_obj_clear_flag(p, LV_OBJ_FLAG_CLICKABLE);
        s_punto[i] = p;
    }
    s_luces_txt = lv_label_create(luces);
    lv_obj_set_style_text_font(s_luces_txt, UI_FONT_TEXT, 0);
    lv_obj_set_style_pad_left(s_luces_txt, 3, 0);
    lv_label_set_text(s_luces_txt, "");

    /* El servidor. */
    s_servidor = lv_label_create(parent);
    lv_obj_set_style_text_font(s_servidor, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(s_servidor, lv_color_hex(UI_MUTED), 0);
    lv_label_set_recolor(s_servidor, true);
    lv_label_set_text(s_servidor, "");
    lv_obj_align(s_servidor, LV_ALIGN_CENTER, 0, -12);

    aro_crear(&s_temp,  parent, -ARO_DX, "Temp",  HA_HIST_TEMP);
    aro_crear(&s_cpu,   parent, 0,       "CPU",   HA_HIST_CPU);
    aro_crear(&s_disco, parent, ARO_DX,  "Disco", HA_HIST_DISCO);

    /* El broker: un punto y una palabra. */
    lv_obj_t *fila = lv_obj_create(parent);
    lv_obj_remove_style_all(fila);
    lv_obj_set_size(fila, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(fila, LV_ALIGN_CENTER, 0, 88);
    lv_obj_set_flex_flow(fila, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fila, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(fila, 6, 0);
    lv_obj_clear_flag(fila, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    s_broker_punto = lv_obj_create(fila);
    lv_obj_remove_style_all(s_broker_punto);
    lv_obj_set_size(s_broker_punto, 8, 8);
    lv_obj_set_style_radius(s_broker_punto, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_broker_punto, LV_OPA_COVER, 0);
    s_broker = lv_label_create(fila);
    lv_obj_set_style_text_font(s_broker, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_broker, lv_color_hex(UI_MUTED), 0);
    lv_label_set_text(s_broker, "");

    s_broker_vista = -1;
    pintar();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 500, NULL);
}

static void casa_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    s_presencia = s_luces_txt = s_servidor = s_broker_punto = s_broker = NULL;
    memset(s_punto, 0, sizeof(s_punto));
    memset(&s_temp, 0, sizeof(s_temp));
    memset(&s_cpu, 0, sizeof(s_cpu));
    memset(&s_disco, 0, sizeof(s_disco));
}

const tool_t tool_casa = {
    .name = "Casa",
    .icon = LV_SYMBOL_HOME,
    .accent = 0x2E82C8,
    .open = casa_open,
    .close = casa_close,
};
