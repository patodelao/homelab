/*
 * tool_luces.c — Las luces de la casa.
 *
 * Una baldosa por luz, en una grilla que repite el lugar de su arco en la
 * pantalla de reposo: la mitad izquierda es el escritorio (tira arriba, lámpara
 * abajo) y la derecha, entera, el techo. Cada luz queda en el mismo sitio en
 * las dos pantallas.
 *
 * Antes era una lista de filas. Con la cuarta luz ya no cabía en el círculo
 * (había que desplazarla para verla) y el detalle se abría con una flecha de
 * 34 px en el canto de la fila. Ahora:
 *
 *   - un toque prende o apaga;
 *   - mantenerla apretada abre el mando (brillo, blanco y color), en las que
 *     se pueden regular.
 *
 * El estado es el REAL, que vuelve por MQTT: la baldosa se tiñe del color de
 * la luz cuando está encendida, aunque el cambio venga del celular
 * o del interruptor de pared. Y mientras una orden no tiene eco lo dice
 * —"enviando", y "no llegó" si pasa el plazo— en vez de quedarse igual y dejar
 * la duda de si volver a tocar. Ver ha_luz_orden().
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_notify.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
static const struct { uint8_t col, fila, alto; const char *nombre; } BALDOSA[HA_LUZ_COUNT] = {
    [HA_LUZ_TIRA]      = { 0, 0, 1, "Tira LED"  },
    [HA_LUZ_LAMPARA]   = { 0, 1, 1, "Lámpara"   },
    [HA_LUZ_PIEZA]     = { 1, 0, 2, "Techo"     },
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

/* ------------------------------------------------------------------- mando
 *
 * El detalle de una luz regulable: un anillo que se arrastra y, adentro, el
 * valor. Las pestañas eligen qué mueve el anillo (brillo, blanco en kelvin,
 * tono, saturación) y cada una trae sus valores de siempre a un toque. Solo
 * aparecen las que la luz sabe hacer.
 *
 * Mientras se arrastra salen órdenes cada ENVIO_MS como mucho: la luz sigue al
 * dedo sin llenar de órdenes a un puente que tarda décimas en cada una. Al
 * soltar va siempre el valor final. Y los estados que llegan no mueven la
 * perilla mientras hay un dedo encima ni hasta ASENTAR_MS después: el eco de
 * una orden vieja la haría saltar. */

typedef enum { M_BRILLO = 0, M_BLANCO, M_TONO, M_SAT, M_COUNT } modo_t;

#define ANILLO_R      113    /* radio de afuera */
#define ANILLO_W       14
#define ANILLO_DESDE  135    /* abajo a la izquierda; el hueco queda abajo */
#define ANILLO_GRADOS 270
#define TRAMO           6    /* grados por tramo de color */
#define PERILLA_R      11
#define AGARRE_R       86    /* de aquí hacia afuera, el dedo toma el anillo */
#define ENVIO_MS      300
#define ASENTAR_MS   1200
#define PRESETS         4

static const struct { const char *nombre; int16_t min, max, paso; int16_t preset[PRESETS]; }
MODOS[M_COUNT] = {
    [M_BRILLO] = { "Brillo",        1,  100,  1, {    5,   25,   50,  100 } },
    [M_BLANCO] = { "Blanco",     2000, 6500, 50, { 2200, 2700, 4000, 6500 } },
    [M_TONO]   = { "Color",         0,  359,  1, {    0,   30,  120,  225 } },
    [M_SAT]    = { "Saturación",    0,  100,  1, {    0,   35,   70,  100 } },
};

static modo_t s_modo;
static int s_valor[M_COUNT];
static bool s_arrastrando, s_falta_enviar;
static uint32_t s_t_envio;             /* lv_tick de la última orden; 0 = ninguna */
static lv_obj_t *s_det_valor, *s_det_sub;
static lv_obj_t *s_tabs[M_COUNT], *s_presets[PRESETS], *s_presets_txt[PRESETS];

static bool modo_sirve(modo_t m)
{
    switch (m) {
    case M_BRILLO: return ha_luz_tiene_brillo(s_sel);
    case M_BLANCO: return ha_luz_tiene_temperatura(s_sel);
    default:       return ha_luz_tiene_color(s_sel);
    }
}

/* Tono 0..359 y saturación 0..100, a brillo pleno: el brillo viaja aparte.
 * No se usa lv_color_hsv_to_rgb para mandar porque devuelve 16 bits. */
static uint32_t rgb_de(int h, int s)
{
    int x = 255 * (60 - abs(h % 120 - 60)) / 60;
    int r = 0, g = 0, b = 0;
    switch (h / 60) {
    case 0:  r = 255; g = x;   break;
    case 1:  r = x;   g = 255; break;
    case 2:  g = 255; b = x;   break;
    case 3:  g = x;   b = 255; break;
    case 4:  r = x;   b = 255; break;
    default: r = 255; b = x;   break;
    }
    r = 255 - (255 - r) * s / 100;
    g = 255 - (255 - g) * s / 100;
    b = 255 - (255 - b) * s / 100;
    return (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

/* El color que representa un valor en el anillo y en los preajustes. */
static uint32_t color_de(modo_t m, int v)
{
    switch (m) {
    case M_BLANCO: return ui_color_kelvin(v);
    case M_TONO:   return rgb_de(v, 100);
    case M_SAT:    return rgb_de(s_valor[M_TONO], v);
    default:       return UI_BTN;
    }
}

static int grados_de(int v)
{
    return (v - MODOS[s_modo].min) * ANILLO_GRADOS / (MODOS[s_modo].max - MODOS[s_modo].min);
}

static void centro(lv_point_t *c)
{
    lv_area_t a;
    lv_obj_get_coords(s_detalle, &a);
    c->x = (a.x1 + a.x2 + 1) / 2;
    c->y = (a.y1 + a.y2 + 1) / 2;
}

static void perilla_en(int grados, lv_point_t *p)
{
    float rad = (float)(ANILLO_DESDE + grados) * (float)M_PI / 180.0f;
    float r = ANILLO_R - ANILLO_W / 2.0f;
    centro(p);
    p->x += (lv_coord_t)lroundf(r * cosf(rad));
    p->y += (lv_coord_t)lroundf(r * sinf(rad));
}

static void anillo_dibujar_cb(lv_event_t *e)
{
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    lv_point_t c, p;
    centro(&c);
    int g = grados_de(s_valor[s_modo]);

    ha_luz_state_t st;
    ha_luz_get(s_sel, &st);
    uint32_t lleno = ui_color_luz(s_sel, &st);

    lv_draw_arc_dsc_t arco;
    lv_draw_arc_dsc_init(&arco);
    arco.width = ANILLO_W;
    for (int a = 0; a < ANILLO_GRADOS; a += TRAMO) {
        uint32_t col;
        if (s_modo == M_BRILLO) {
            col = a < g ? lleno : UI_LINE;
        } else {
            int medio = a + TRAMO / 2;
            col = color_de(s_modo, MODOS[s_modo].min +
                           (MODOS[s_modo].max - MODOS[s_modo].min) * medio / ANILLO_GRADOS);
        }
        arco.color = lv_color_hex(col);
        int desde = (ANILLO_DESDE + a) % 360;
        /* Un grado de más, que tapa el siguiente: justos, se ve la costura. */
        int hasta = (ANILLO_DESDE + a + TRAMO + (a + TRAMO < ANILLO_GRADOS)) % 360;
        lv_draw_arc(ctx, &arco, &c, ANILLO_R, desde, hasta);
    }

    perilla_en(g, &p);
    lv_draw_rect_dsc_t perilla;
    lv_draw_rect_dsc_init(&perilla);
    perilla.radius = LV_RADIUS_CIRCLE;
    perilla.bg_color = lv_color_hex(s_modo == M_BRILLO ? UI_TEXT
                                                       : color_de(s_modo, s_valor[s_modo]));
    perilla.border_color = lv_color_white();
    perilla.border_width = 3;
    lv_area_t caja = { p.x - PERILLA_R, p.y - PERILLA_R, p.x + PERILLA_R, p.y + PERILLA_R };
    lv_draw_rect(ctx, &perilla, &caja);
}

static void texto_si_cambia(lv_obj_t *l, const char *txt)
{
    if (strcmp(lv_label_get_text(l), txt) != 0) lv_label_set_text(l, txt);
}

/* El valor grande, el renglón de abajo y el botón de encendido. El renglón
 * dice el modo, salvo que haya algo más importante: una orden sin eco. */
static void pintar_detalle(void)
{
    if (!s_detalle) return;
    ha_luz_state_t st;
    ha_luz_get(s_sel, &st);
    bool alcanzable = ha_luz_alcanzable(s_sel);
    ha_orden_t orden = ha_luz_orden(s_sel);

    char buf[16];
    int v = s_valor[s_modo];
    switch (s_modo) {
    case M_BLANCO: snprintf(buf, sizeof(buf), "%d K", v); break;
    case M_TONO:   snprintf(buf, sizeof(buf), "%d°", v);  break;
    default:       snprintf(buf, sizeof(buf), "%d %%", v); break;
    }
    texto_si_cambia(s_det_valor, buf);
    lv_obj_set_style_text_color(s_det_valor,
        lv_color_hex(alcanzable && st.on ? UI_TEXT : UI_DIM), 0);

    const char *sub = MODOS[s_modo].nombre;
    uint32_t col = UI_MUTED;
    if (!alcanzable)                          { sub = "sin señal"; col = UI_ALERT; }
    else if (orden == HA_ORDEN_SIN_RESPUESTA) { sub = "no llegó";  col = UI_ALERT; }
    else if (!st.on)                          { sub = "apagada"; }
    texto_si_cambia(s_det_sub, sub);
    lv_obj_set_style_text_color(s_det_sub, lv_color_hex(col), 0);

    lv_obj_set_style_bg_color(s_det_power, lv_color_hex(st.on ? UI_OK : UI_BTN), 0);
    lv_obj_set_style_text_color(s_det_power_ic, lv_color_hex(st.on ? UI_BG : UI_TEXT), 0);
}

/* Trae los valores del estado real. false si no toca: hay un dedo en el anillo
 * o una orden recién mandada. */
static bool sincronizar(void)
{
    if (s_arrastrando || (s_t_envio && lv_tick_elaps(s_t_envio) < ASENTAR_MS)) return false;
    s_t_envio = 0;
    ha_luz_state_t st;
    if (!ha_luz_get(s_sel, &st)) return false;

    if (st.brillo) s_valor[M_BRILLO] = LV_MAX(1, (st.brillo * 100 + 127) / 255);
    if (st.temp_mired) {
        int k = (1000000 / st.temp_mired + 25) / 50 * 50;
        s_valor[M_BLANCO] = LV_CLAMP(2000, k, 6500);
    }
    if (st.modo_color) {
        lv_color_hsv_t hsv = lv_color_rgb_to_hsv(st.r, st.g, st.b);
        if (hsv.s) s_valor[M_TONO] = hsv.h % 360;   /* un blanco no tiene tono */
        s_valor[M_SAT] = hsv.s;
    }
    return true;
}

static void enviar(void)
{
    switch (s_modo) {
    case M_BRILLO:
        ha_luz_set_brillo(s_sel, (uint8_t)((s_valor[M_BRILLO] * 255 + 50) / 100));
        break;
    case M_BLANCO:
        ha_luz_set_temperatura(s_sel, (uint16_t)(1000000 / s_valor[M_BLANCO]));
        break;
    default: {
        uint32_t c = rgb_de(s_valor[M_TONO], s_valor[M_SAT]);
        ha_luz_set_rgb(s_sel, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
        break;
    }
    }
    s_t_envio = lv_tick_get();
    if (!s_t_envio) s_t_envio = 1;
    s_falta_enviar = false;
}

/* Cambia el valor del modo actual y repinta solo el pedazo de anillo que va de
 * la perilla vieja a la nueva. */
static void poner_valor(int v)
{
    v = LV_CLAMP(MODOS[s_modo].min, v, MODOS[s_modo].max);
    /* Elegir un tono con la saturación en cero no cambiaría nada a la vista. */
    if (s_modo == M_TONO && s_valor[M_SAT] < 20) s_valor[M_SAT] = 100;
    int antes = grados_de(s_valor[s_modo]), ahora = grados_de(v);
    if (v == s_valor[s_modo]) return;
    s_valor[s_modo] = v;
    s_falta_enviar = true;

    if (abs(ahora - antes) > 30) {
        lv_obj_invalidate(s_detalle);
    } else {
        lv_point_t a, b;
        perilla_en(antes, &a);
        perilla_en(ahora, &b);
        int m = PERILLA_R + TRAMO * 2 + 2;    /* hasta el borde del tramo de al lado */
        lv_area_t z = { LV_MIN(a.x, b.x) - m, LV_MIN(a.y, b.y) - m,
                        LV_MAX(a.x, b.x) + m, LV_MAX(a.y, b.y) + m };
        lv_obj_invalidate_area(s_detalle, &z);
    }
    pintar_detalle();
}

static void anillo_tocar_cb(lv_event_t *e)
{
    lv_event_code_t ev = lv_event_get_code(e);
    if (ev == LV_EVENT_RELEASED || ev == LV_EVENT_PRESS_LOST) {
        if (s_arrastrando && s_falta_enviar) enviar();
        s_arrastrando = false;
        return;
    }
    lv_indev_t *in = lv_indev_get_act();
    if (!in) return;
    lv_point_t p, c;
    lv_indev_get_point(in, &p);
    centro(&c);
    float dx = p.x - c.x, dy = p.y - c.y;

    if (ev == LV_EVENT_PRESSED) {
        float r2 = dx * dx + dy * dy;
        s_arrastrando = r2 >= AGARRE_R * AGARRE_R;
    }
    if (!s_arrastrando) return;

    float g = atan2f(dy, dx) * 180.0f / (float)M_PI - ANILLO_DESDE;
    while (g < 0) g += 360.0f;
    if (g > ANILLO_GRADOS) {
        /* En el hueco de abajo: apoyar ahí no es tomar el anillo, y
         * arrastrando se queda en la punta en la que estaba. */
        if (ev == LV_EVENT_PRESSED) { s_arrastrando = false; return; }
        g = grados_de(s_valor[s_modo]) > ANILLO_GRADOS / 2 ? ANILLO_GRADOS : 0;
    } else if (ev == LV_EVENT_PRESSING &&
               fabsf(g - grados_de(s_valor[s_modo])) > ANILLO_GRADOS * 0.6f) {
        return;      /* cruzó el hueco: no saltar de un extremo al otro */
    }
    int paso = MODOS[s_modo].paso;
    int v = MODOS[s_modo].min +
            (int)lroundf(g * (MODOS[s_modo].max - MODOS[s_modo].min) / ANILLO_GRADOS);
    poner_valor((v + paso / 2) / paso * paso);
    if (s_falta_enviar && (!s_t_envio || lv_tick_elaps(s_t_envio) >= ENVIO_MS)) enviar();
}

static void elegir_modo(modo_t m)
{
    s_modo = m;
    for (int i = 0; i < M_COUNT; i++)
        if (s_tabs[i]) lv_obj_set_style_border_opa(s_tabs[i],
                                                   i == (int)m ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    for (int i = 0; i < PRESETS; i++) {
        char buf[8] = "";
        int v = MODOS[m].preset[i];
        if (m == M_BRILLO) snprintf(buf, sizeof(buf), "%d", v);
        lv_label_set_text(s_presets_txt[i], buf);
        lv_obj_set_style_bg_color(s_presets[i], lv_color_hex(color_de(m, v)), 0);
    }
    lv_obj_invalidate(s_detalle);
    pintar_detalle();
}

static void tab_cb(lv_event_t *e)
{
    elegir_modo((modo_t)(intptr_t)lv_event_get_user_data(e));
}

static void preset_cb(lv_event_t *e)
{
    poner_valor(MODOS[s_modo].preset[(intptr_t)lv_event_get_user_data(e)]);
    enviar();        /* también si ya marcaba eso: la luz pudo estar en otro modo */
    pintar_detalle();
}

static void olvidar_detalle(void)
{
    s_detalle = NULL;
    s_det_power = s_det_power_ic = s_det_valor = s_det_sub = NULL;
    for (int i = 0; i < M_COUNT; i++) s_tabs[i] = NULL;
    for (int i = 0; i < PRESETS; i++) s_presets[i] = s_presets_txt[i] = NULL;
    s_arrastrando = s_falta_enviar = false;
    s_t_envio = 0;
}

static void detalle_cerrar_cb(lv_event_t *e)
{
    (void)e;
    /* Async: el que llama es un hijo del que se borra. */
    if (s_detalle) lv_obj_del_async(s_detalle);
    olvidar_detalle();
}

static void power_cb(lv_event_t *e)
{
    (void)e;
    ha_luz_toggle(s_sel);
    pintar_detalle();
}

static lv_obj_t *redondo(int lado, int x, int y, lv_event_cb_t cb, intptr_t ud)
{
    lv_obj_t *b = lv_btn_create(s_detalle);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, lado, lado);
    lv_obj_align(b, LV_ALIGN_TOP_MID, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(UI_BTN), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)ud);
    return b;
}

static lv_obj_t *icono(lv_obj_t *b, const char *txt)
{
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    return l;
}

static void abrir_detalle(ha_luz_t luz)
{
    if (s_detalle) return;
    s_sel = luz;
    s_valor[M_BRILLO] = 50;
    s_valor[M_BLANCO] = 4000;
    s_valor[M_TONO] = 30;
    s_valor[M_SAT] = 100;
    sincronizar();

    s_detalle = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_detalle);
    lv_obj_set_size(s_detalle, 240, 240);
    lv_obj_center(s_detalle);
    lv_obj_set_style_bg_color(s_detalle, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(s_detalle, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_detalle, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_detalle, anillo_dibujar_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(s_detalle, anillo_tocar_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_detalle, anillo_tocar_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_detalle, anillo_tocar_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_detalle, anillo_tocar_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_update_layout(s_detalle);

    lv_obj_t *t = lv_label_create(s_detalle);
    lv_label_set_text(t, ha_luz_nombre(luz));
    lv_obj_set_style_text_color(t, lv_color_hex(UI_TITLE), 0);
    lv_obj_set_style_text_font(t, UI_FONT_TEXT, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 28);

    s_det_valor = lv_label_create(s_detalle);
    lv_obj_set_style_text_font(s_det_valor, &lv_font_montserrat_28, 0);
    lv_label_set_text(s_det_valor, "");
    lv_obj_align(s_det_valor, LV_ALIGN_TOP_MID, 0, 46);

    s_det_sub = lv_label_create(s_detalle);
    lv_obj_set_style_text_font(s_det_sub, UI_FONT_TEXT, 0);
    lv_label_set_text(s_det_sub, "");
    lv_obj_align(s_det_sub, LV_ALIGN_TOP_MID, 0, 78);

    for (int i = 0; i < PRESETS; i++) {
        s_presets[i] = redondo(32, (2 * i - (PRESETS - 1)) * 19, 102, preset_cb, i);
        s_presets_txt[i] = icono(s_presets[i], "");
    }

    /* Las pestañas: cada una se ve como lo que regula. */
    int n = 0, k = 0;
    for (int m = 0; m < M_COUNT; m++) n += modo_sirve((modo_t)m);
    for (int m = 0; m < M_COUNT; m++) {
        if (!modo_sirve((modo_t)m)) continue;
        lv_obj_t *b = redondo(32, (2 * k++ - (n - 1)) * 19, 142, tab_cb, m);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_style_border_color(b, lv_color_white(), 0);
        if (m == M_BRILLO) icono(b, LV_SYMBOL_CHARGE);
        if (m == M_SAT)    icono(b, LV_SYMBOL_TINT);
        if (m == M_BLANCO || m == M_TONO) {
            bool blanco = m == M_BLANCO;
            lv_obj_set_style_bg_color(b, lv_color_hex(blanco ? 0xFF8A2A : 0xFF3040), 0);
            lv_obj_set_style_bg_grad_color(b, lv_color_hex(blanco ? 0xCFE2FF : 0x3060FF), 0);
            lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_HOR, 0);
        }
        s_tabs[m] = b;
    }

    s_det_power = redondo(36, -23, 184, power_cb, 0);
    s_det_power_ic = icono(s_det_power, LV_SYMBOL_POWER);
    icono(redondo(36, 23, 184, detalle_cerrar_cb, 0), LV_SYMBOL_LEFT);

    elegir_modo(M_BRILLO);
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
        /* Sin bus o sin el puente, lo que sabemos está viejo: como el arco del reposo, se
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
    /* Las órdenes propias se asientan sin que suba la generación. */
    if (s_detalle && s_t_envio && sincronizar()) {
        lv_obj_invalidate(s_detalle);
        pintar_detalle();
    }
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
    if (s_detalle && sincronizar()) lv_obj_invalidate(s_detalle);
    pintar_detalle();
}

static void add_baldosa(lv_obj_t *parent, ha_luz_t luz)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    bool doble = BALDOSA[luz].alto == 2;     /* ocupa las dos filas */
    lv_obj_set_size(b, BALDOSA_W, doble ? 2 * BALDOSA_H + BALDOSA_GAP : BALDOSA_H);
    int dx = (BALDOSA[luz].col  ? 1 : -1) * (BALDOSA_W + BALDOSA_GAP) / 2;
    int dy = doble ? 0 : (BALDOSA[luz].fila ? 1 : -1) * (BALDOSA_H + BALDOSA_GAP) / 2;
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
    if (s_detalle) lv_obj_del(s_detalle);
    olvidar_detalle();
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
