/*
 * tool_foco.c — El modo foco: elegir cuánto trabajar, y ver cuánto falta.
 *
 * Sin nada corriendo: la rueda, como la del apagado del PC, con escalones que
 * se pueden decir en voz alta (10 a 90 min, 25 por defecto), la pausa que le
 * toca y "Empezar". Corriendo: el borde se vacía como un reloj de arena, azul
 * en el trabajo y verde en la pausa, el tiempo que falta al centro y
 * "Terminar".
 *
 * La cuenta la lleva foco.c, no esta pantalla: se puede cerrar, apagar la
 * pantalla o ir a otra tool y sigue corriendo. La pantalla de reposo dice
 * cuánto falta, y la mascota se concentra.
 */
#include "tool.h"
#include "ui_theme.h"
#include "foco.h"

#include <stdio.h>
#include <string.h>

#define C_TRABAJO  UI_INFO
#define C_PAUSA    UI_OK

static const int MINUTOS[] = { 10, 15, 20, 25, 30, 45, 50, 60, 90 };
#define MINUTOS_N ((int)(sizeof(MINUTOS) / sizeof(MINUTOS[0])))

static int s_elegido = 3;                 /* 25 min */
static lv_obj_t *s_elegir, *s_corriendo;  /* las dos vistas */
static lv_obj_t *s_titulo, *s_dial_lbl, *s_pausa_lbl;
static lv_obj_t *s_anillo, *s_resta, *s_de;
static lv_timer_t *s_timer;
static int s_estado_visto = -1;

static lv_obj_t *etiqueta(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                          const char *txt, lv_coord_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, txt);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}

static lv_obj_t *vista(lv_obj_t *parent)
{
    lv_obj_t *v = lv_obj_create(parent);
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, 240, 240);
    lv_obj_center(v);
    lv_obj_clear_flag(v, LV_OBJ_FLAG_SCROLLABLE);
    return v;
}

static lv_obj_t *boton(lv_obj_t *parent, const char *txt, uint32_t color, lv_event_cb_t cb)
{
    /* 100 px y no una píldora de 120: a esta altura el círculo ya se cierra. */
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, 100, 36);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, 84);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    return b;
}

/* --- Pintar --------------------------------------------------------------- */

static void pintar_eleccion(void)
{
    char t[24];
    snprintf(t, sizeof(t), "%d min", MINUTOS[s_elegido]);
    lv_label_set_text(s_dial_lbl, t);
    snprintf(t, sizeof(t), "pausa %d min", foco_pausa_min(MINUTOS[s_elegido]));
    lv_label_set_text(s_pausa_lbl, t);
}

static void pintar(void)
{
    foco_estado_t e = foco_estado();
    if ((int)e != s_estado_visto) {
        s_estado_visto = e;
        bool corre = e != FOCO_NADA;
        if (corre) {
            lv_obj_add_flag(s_elegir, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_corriendo, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(s_elegir, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_corriendo, LV_OBJ_FLAG_HIDDEN);
        }
        lv_label_set_text(s_titulo, e == FOCO_PAUSA ? "Pausa" : "Foco");
        if (corre) {
            uint32_t c = e == FOCO_TRABAJO ? C_TRABAJO : C_PAUSA;
            lv_obj_set_style_arc_color(s_anillo, lv_color_hex(c), LV_PART_INDICATOR);
            char t[24];
            if (e == FOCO_TRABAJO) snprintf(t, sizeof(t), "de %d min", foco_minutos());
            else snprintf(t, sizeof(t), "de pausa");
            lv_label_set_text(s_de, t);
        }
    }
    if (e == FOCO_NADA) return;

    uint32_t quedan = foco_restante_ms(), total = foco_total_ms();
    if (total) lv_arc_set_value(s_anillo, (int)((uint64_t)quedan * 1000 / total));
    uint32_t seg = (quedan + 999) / 1000;
    char t[12];
    snprintf(t, sizeof(t), "%lu:%02lu", (unsigned long)(seg / 60), (unsigned long)(seg % 60));
    const char *actual = lv_label_get_text(s_resta);
    if (!actual || strcmp(actual, t) != 0) lv_label_set_text(s_resta, t);
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    pintar();
}

/* --- Eventos -------------------------------------------------------------- */

static void dial_cb(lv_event_t *e)
{
    int i = (int)lv_arc_get_value(lv_event_get_target(e));
    if (i < 0) i = 0;
    if (i >= MINUTOS_N) i = MINUTOS_N - 1;
    s_elegido = i;
    pintar_eleccion();
}

static void empezar_cb(lv_event_t *e)
{
    (void)e;
    foco_empezar(MINUTOS[s_elegido]);
    pintar();
}

static void terminar_cb(lv_event_t *e)
{
    (void)e;
    foco_terminar();
    pintar();
}

/* --- Abrir y cerrar ------------------------------------------------------- */

static void foco_open(lv_obj_t *parent)
{
    /* Arranca en lo último que se eligió, o en lo del foco que esté corriendo. */
    for (int i = 0; i < MINUTOS_N; i++) {
        if (MINUTOS[i] == foco_minutos()) s_elegido = i;
    }

    s_titulo = ui_title(parent, "Foco");

    /* --- Elegir cuánto --- */
    s_elegir = vista(parent);
    lv_obj_t *dial = lv_arc_create(s_elegir);
    /* 144 px y bajada: con 150 la perilla, arriba a la izquierda, rozaba el
     * título. */
    lv_obj_set_size(dial, 144, 144);
    lv_obj_align(dial, LV_ALIGN_CENTER, 0, -2);
    /* ADV_HITTEST: sin esto un toque en el centro salta al valor sin querer.
     * Y sin GESTURE_BUBBLE: arrastrarla hacia la derecha llegaba a la pantalla
     * como el gesto de volver. La del apagado no lo necesita porque vive en la
     * capa de arriba, no en la pantalla. */
    lv_obj_add_flag(dial, LV_OBJ_FLAG_ADV_HITTEST);
    lv_obj_clear_flag(dial, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_arc_set_rotation(dial, 135);
    lv_arc_set_bg_angles(dial, 0, 270);
    lv_arc_set_range(dial, 0, MINUTOS_N - 1);
    lv_arc_set_value(dial, s_elegido);
    lv_obj_set_style_arc_width(dial, 10, LV_PART_MAIN);
    lv_obj_set_style_arc_color(dial, lv_color_hex(UI_BTN), LV_PART_MAIN);
    lv_obj_set_style_arc_width(dial, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(dial, lv_color_hex(C_TRABAJO), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(dial, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(dial, 5, LV_PART_KNOB);
    lv_obj_add_event_cb(dial, dial_cb, LV_EVENT_VALUE_CHANGED, NULL);

    s_dial_lbl = etiqueta(s_elegir, &lv_font_montserrat_28, UI_TEXT, "", -10);
    s_pausa_lbl = etiqueta(s_elegir, UI_FONT_TEXT, UI_MUTED, "", 20);
    boton(s_elegir, "Empezar", C_TRABAJO, empezar_cb);
    pintar_eleccion();

    /* --- Corriendo --- */
    s_corriendo = vista(parent);
    s_anillo = lv_arc_create(s_corriendo);
    lv_obj_set_size(s_anillo, 232, 232);
    lv_obj_center(s_anillo);
    lv_obj_remove_style(s_anillo, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_anillo, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(s_anillo, 270);       /* empieza arriba */
    lv_arc_set_bg_angles(s_anillo, 0, 360);
    lv_arc_set_range(s_anillo, 0, 1000);
    lv_obj_set_style_arc_width(s_anillo, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_anillo, lv_color_hex(UI_CARD), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_anillo, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_anillo, true, LV_PART_INDICATOR);

    s_resta = etiqueta(s_corriendo, &lv_font_montserrat_48, UI_TEXT, "", -10);
    s_de = etiqueta(s_corriendo, UI_FONT_TEXT, UI_MUTED, "", 30);
    boton(s_corriendo, "Terminar", UI_BTN, terminar_cb);

    /* El título va encima de las dos vistas. */
    lv_obj_move_foreground(s_titulo);

    s_estado_visto = -1;
    pintar();
    s_timer = lv_timer_create(tick_cb, 250, NULL);
}

static void foco_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    s_elegir = s_corriendo = s_titulo = s_dial_lbl = s_pausa_lbl = NULL;
    s_anillo = s_resta = s_de = NULL;
}

const tool_t tool_foco = {
    .name = "Foco",
    .icon = LV_SYMBOL_EDIT,
    .accent = C_TRABAJO,
    .open = foco_open,
    .close = foco_close,
};
