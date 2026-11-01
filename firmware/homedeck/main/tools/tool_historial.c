/*
 * tool_historial.c — Las últimas 24 h del servidor: temperatura, CPU y disco.
 *
 * Se abre tocando un aro en Casa, en el dato de ese aro; deslizar arriba o
 * abajo pasa a los otros dos, y a la derecha vuelve a Casa. No sale en el menú.
 *
 * Los datos los arma el monitor del servidor desde el registro de sensores y
 * llegan retenidos por labo/historial/macmini/<dato> cada 10 min (ha_service.h,
 * "historial del servidor"): 144 tramos de 10 min, cada uno el promedio de sus
 * lecturas. El mínimo y el máximo de abajo son de las lecturas, para que un
 * pico no se pierda en el promedio.
 *
 * La curva va del color del peor momento del día, con los mismos umbrales que
 * los aros de Casa y que las alertas del monitor: verde si todo el día anduvo
 * bien, ámbar o rojo si en algún momento no.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_menu.h"
#include "ha_service.h"

#include <stdio.h>
#include <string.h>

#define GRAF_W    184
#define GRAF_H     92
#define GRAF_Y      6     /* centro del gráfico, desde el de la pantalla */
#define RANGO_MIN  10     /* el eje abarca al menos esto: una curva casi plana se ve plana */

typedef struct {
    const char *nombre, *unidad;
    float aviso, alarma;  /* los mismos que Casa y el monitor del servidor */
    bool piso_cero;       /* un % no baja de 0; la temperatura se encuadra sola */
} metrica_t;

static const metrica_t METRICAS[HA_HIST_COUNT] = {
    [HA_HIST_TEMP]  = {"Temperatura", "°", 70, 80, false},
    [HA_HIST_CPU]   = {"CPU",         "%", 80, 95, true},
    [HA_HIST_DISCO] = {"Disco",       "%", 85, 95, true},
};

typedef struct {
    lv_obj_t *graf, *ahora, *extremos, *vacio;
    lv_chart_series_t *serie;
    uint32_t hasta_visto;     /* el historial que está dibujado; 0 = ninguno */
} pagina_t;

static pagina_t s_pag[HA_HIST_COUNT];
static ha_hist_t s_inicial = HA_HIST_TEMP;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;

extern const tool_t tool_historial;

void historial_abrir(ha_hist_t que)
{
    s_inicial = (que < HA_HIST_COUNT) ? que : HA_HIST_TEMP;
    ui_menu_open_tool(&tool_historial);
}

static uint32_t color_umbral(float v, const metrica_t *m)
{
    if (v >= m->alarma) return UI_ALERT;
    if (v >= m->aviso)  return UI_WARN;
    return UI_OK;
}

static lv_obj_t *etiqueta(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                          const char *txt, lv_coord_t x, lv_coord_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, txt);
    lv_obj_align(l, LV_ALIGN_CENTER, x, y);
    return l;
}

/* --- Pintar --------------------------------------------------------------- */

/* El valor de ahora es el en vivo, el mismo del aro de Casa: el historial
 * llega cada 10 min y su último tramo puede estar vacío. */
static void pintar_ahora(ha_hist_t q)
{
    pagina_t *p = &s_pag[q];
    const metrica_t *m = &METRICAS[q];
    ha_servidor_t sv;
    ha_servidor_get(&sv);
    float v = (q == HA_HIST_TEMP) ? sv.temp_c : (q == HA_HIST_CPU) ? sv.cpu_pct : sv.disco_pct;
    char buf[24];
    if (sv.online) snprintf(buf, sizeof(buf), "ahora %.0f%s", (double)v, m->unidad);
    else           snprintf(buf, sizeof(buf), "servidor sin señal");
    lv_label_set_text(p->ahora, buf);
    lv_obj_set_style_text_color(p->ahora, lv_color_hex(sv.online ? color_umbral(v, m) : UI_DIM), 0);
}

static void pintar_curva(ha_hist_t q)
{
    pagina_t *p = &s_pag[q];
    const metrica_t *m = &METRICAS[q];
    ha_historial_t h;
    if (!ha_historial_get(q, &h)) {
        lv_obj_add_flag(p->graf, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(p->vacio, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(p->extremos, "");
        return;
    }
    if (h.hasta == p->hasta_visto) return;
    p->hasta_visto = h.hasta;
    lv_obj_clear_flag(p->graf, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(p->vacio, LV_OBJ_FLAG_HIDDEN);

    /* El eje se encuadra en los tramos, con un margen arriba y abajo. */
    int lo = INT16_MAX, hi = INT16_MIN;
    for (int i = 0; i < HA_HIST_TRAMOS; i++) {
        if (h.v[i] == HA_HIST_SIN_DATO) continue;
        if (h.v[i] < lo) lo = h.v[i];
        if (h.v[i] > hi) hi = h.v[i];
    }
    if (lo > hi) { lo = 0; hi = RANGO_MIN; }
    lo -= 2;
    hi += 2;
    if (hi - lo < RANGO_MIN) {
        int falta = RANGO_MIN - (hi - lo);
        lo -= falta / 2;
        hi += falta - falta / 2;
    }
    if (m->piso_cero && lo < 0) { hi -= lo; lo = 0; }
    lv_chart_set_range(p->graf, LV_CHART_AXIS_PRIMARY_Y, lo, hi);

    for (int i = 0; i < HA_HIST_TRAMOS; i++) {
        lv_chart_set_value_by_id(p->graf, p->serie, i,
                                 h.v[i] == HA_HIST_SIN_DATO ? LV_CHART_POINT_NONE : h.v[i]);
    }
    uint32_t color = (h.max != HA_HIST_SIN_DATO) ? color_umbral(h.max, m) : UI_OK;
    lv_chart_set_series_color(p->graf, p->serie, lv_color_hex(color));
    lv_chart_refresh(p->graf);

    char buf[40];
    if (h.min != HA_HIST_SIN_DATO && h.max != HA_HIST_SIN_DATO) {
        snprintf(buf, sizeof(buf), "mín %d%s   máx %d%s", h.min, m->unidad, h.max, m->unidad);
    } else {
        buf[0] = '\0';
    }
    lv_label_set_text(p->extremos, buf);
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t g = ha_generacion();
    if (g == s_gen_vista) return;
    s_gen_vista = g;
    for (int q = 0; q < HA_HIST_COUNT; q++) {
        pintar_ahora((ha_hist_t)q);
        pintar_curva((ha_hist_t)q);
    }
}

/* --- Abrir y cerrar ------------------------------------------------------- */

static void pagina_crear(lv_obj_t *cont, ha_hist_t q)
{
    pagina_t *p = &s_pag[q];
    const metrica_t *m = &METRICAS[q];

    lv_obj_t *pag = lv_obj_create(cont);
    lv_obj_remove_style_all(pag);
    lv_obj_set_size(pag, 240, 240);
    lv_obj_set_pos(pag, 0, q * 240);
    /* No scrollea ella: el arrastre pasa al contenedor, que pasa de página. */
    lv_obj_clear_flag(pag, LV_OBJ_FLAG_SCROLLABLE);

    ui_title(pag, m->nombre);
    p->ahora = etiqueta(pag, UI_FONT_TEXT, UI_TEXT, "", 0, -62);

    p->graf = lv_chart_create(pag);
    lv_obj_set_size(p->graf, GRAF_W, GRAF_H);
    lv_obj_align(p->graf, LV_ALIGN_CENTER, 0, GRAF_Y);
    lv_chart_set_type(p->graf, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(p->graf, HA_HIST_TRAMOS);
    /* Un marco con una cruz al medio: la raya vertical es la de -12 h. LVGL
     * pone la última raya justo un píxel afuera del contenido; con 1 px de
     * margen se ven las cuatro del marco, y no solo la de arriba y la de la
     * izquierda. */
    lv_chart_set_div_line_count(p->graf, 3, 3);
    lv_obj_set_style_bg_opa(p->graf, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(p->graf, 0, 0);
    lv_obj_set_style_pad_all(p->graf, 1, 0);
    lv_obj_set_style_line_color(p->graf, lv_color_hex(UI_LINE), LV_PART_MAIN);
    lv_obj_set_style_line_width(p->graf, 2, LV_PART_ITEMS);
    lv_obj_set_style_size(p->graf, 0, LV_PART_INDICATOR);     /* sin puntos */
    lv_obj_clear_flag(p->graf, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    p->serie = lv_chart_add_series(p->graf, lv_color_hex(UI_OK), LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_all_value(p->graf, p->serie, LV_CHART_POINT_NONE);

    p->vacio = etiqueta(pag, UI_FONT_TEXT, UI_DIM, "todavía no llega", 0, GRAF_Y);
    lv_obj_add_flag(p->vacio, LV_OBJ_FLAG_HIDDEN);

    /* El eje del tiempo: los extremos y la raya del medio. */
    etiqueta(pag, &lv_font_montserrat_14, UI_DIM, "-24 h", -GRAF_W / 2 + 18, 64);
    etiqueta(pag, &lv_font_montserrat_14, UI_DIM, "-12 h", 0, 64);
    etiqueta(pag, &lv_font_montserrat_14, UI_DIM, "ahora", GRAF_W / 2 - 20, 64);

    p->extremos = etiqueta(pag, UI_FONT_TEXT, UI_MUTED, "", 0, 86);

    /* Tres puntos en el borde derecho: en qué página se está. */
    for (int i = 0; i < HA_HIST_COUNT; i++) {
        lv_obj_t *d = lv_obj_create(pag);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 6, 6);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(i == (int)q ? UI_TEXT : UI_LINE), 0);
        lv_obj_align(d, LV_ALIGN_RIGHT_MID, -8, (i - 1) * 12);
    }

    p->hasta_visto = 0;
}

static void historial_open(lv_obj_t *parent)
{
    /* Las tres páginas en un contenedor que scrollea en vertical y frena en
     * cada una, como Rendimiento. Un deslizar horizontal no lo mueve, así que
     * sigue llegando a la pantalla como el gesto de volver. */
    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_remove_style_all(cont);
    lv_obj_set_size(cont, 240, 240);
    lv_obj_center(cont);
    lv_obj_set_scroll_dir(cont, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(cont, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(cont, LV_OBJ_FLAG_SCROLL_ONE);

    for (int q = 0; q < HA_HIST_COUNT; q++) pagina_crear(cont, (ha_hist_t)q);
    lv_obj_update_layout(cont);
    lv_obj_scroll_to_y(cont, s_inicial * 240, LV_ANIM_OFF);

    s_gen_vista = ha_generacion() - 1;      /* que el primer tick pinte */
    tick_cb(NULL);
    s_timer = lv_timer_create(tick_cb, 500, NULL);
}

static void historial_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    memset(s_pag, 0, sizeof(s_pag));
    s_inicial = HA_HIST_TEMP;
}

const tool_t tool_historial = {
    .name = "Historial",
    .icon = LV_SYMBOL_LIST,
    .accent = 0x2E82C8,
    .open = historial_open,
    .close = historial_close,
    .hidden = true,      /* se abre tocando un aro en Casa */
};
