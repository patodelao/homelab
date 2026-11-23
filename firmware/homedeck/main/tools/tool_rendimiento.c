/*
 * tool_rendimiento.c — El monitor de recursos del PC de escritorio: lo del
 * Administrador de tareas, mas los FPS.
 *
 * Lo mide pc_agente.py en el PC y llega por labo/nodo/pc/monitor (ha_service.h,
 * "El monitor de recursos"), una vez por segundo y solo mientras esta pantalla
 * esta abierta: cada HA_PC_MONITOR_PEDIR_MS le avisa al agente que alguien
 * mira. Se abre tocando la ficha de la tool PC, y deslizar a la derecha vuelve
 * ahi; no sale en el menu.
 *
 * Son dos paginas, una debajo de la otra:
 *   1. Los FPS en grande, con la app que los da, y abajo CPU y GPU, cada una
 *      con su arco en el borde (izquierda CPU, derecha GPU). Al pie, cuanto se
 *      jugo hoy y en la semana, si HA lo esta contando.
 *   2. Lo demas del Administrador de tareas: memoria, memoria de video, disco,
 *      red, procesos y cuanto lleva encendido.
 * Cada recurso lleva su color del Administrador de tareas (CPU azul, memoria
 * morada, disco verde, red naranja), para reconocerlo sin leer.
 *
 * Los FPS los cuenta RTSS en el PC. Sin RTSS abierto, o sin un juego al
 * frente, el numero es "--" y la linea de arriba dice por que.
 *
 * Mientras esta abierta la pantalla no se apaga: es para mirarla jugando, sin
 * tocarla.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_power.h"
#include "ha_service.h"
#include "ha_texto.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define C_CPU    0x3BA0E0
#define C_GPU    0x1ABC9C
#define C_RAM    0xB07CE0
#define C_DISCO  0x7CC24A
#define C_RED    0xE08A3C

#define ARCO_D   232      /* los arcos del borde */
#define ARCO_W     8
#define BLOQUE_X  54      /* centro de los bloques CPU y GPU, desde el medio */
#define FILA_W   176      /* filas de la pagina 2: lo que entra en el circulo
                           * a 72 px del centro, donde va la de mas arriba */

/* Lo que tarda en llegar la primera medida: el aviso, la primera muestra y
 * la segunda (los % salen de dos). Pasado esto sin datos, el agente no mide. */
#define ESPERA_PRIMERA_MS 6000

typedef struct {
    lv_obj_t *valor, *barra;
} fila_t;

static lv_obj_t *s_app, *s_fps, *s_fps_pie;
static lv_obj_t *s_arco_cpu, *s_arco_gpu;
static lv_obj_t *s_cpu, *s_cpu_pie, *s_gpu, *s_gpu_pie;
static fila_t s_ram, s_vram, s_disco;
static lv_obj_t *s_red, *s_gpu_nombre, *s_pie2;
static lv_obj_t *s_jugado;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista, s_t_abierta, s_t_pedido;
static bool s_vigente_vista;

/* --- Formatos ------------------------------------------------------------- */

/* Con coma decimal, como se escribe aca. */
static void decimal(char *out, size_t n, float v, int decimales)
{
    snprintf(out, n, "%.*f", decimales, (double)v);
    char *p = strchr(out, '.');
    if (p) *p = ',';
}

static void pct(char *out, size_t n, float v)
{
    if (isnan(v)) snprintf(out, n, "--");
    else          snprintf(out, n, "%d%%", (int)lroundf(v));
}

/* En bits, como el Administrador de tareas: "1,2 Mbps", "40 Kbps". */
static void bits(char *out, size_t n, float bytes_s)
{
    float b = bytes_s * 8.0f;
    char num[12];
    /* El decimal solo bajo 10: "23,0 Mbps" no dice mas que "23 Mbps", y la
     * fila de la red apenas entra con los dos numeros. */
    if (isnan(b))           snprintf(out, n, "--");
    else if (b >= 1e6f)   { decimal(num, sizeof(num), b / 1e6f, b >= 1e7f ? 0 : 1);
                            snprintf(out, n, "%s Mbps", num); }
    else                    snprintf(out, n, "%d Kbps", (int)lroundf(b / 1e3f));
}

static void gb(char *out, size_t n, float usada, float total)
{
    char u[12], t[12];
    if (isnan(usada) || isnan(total)) { snprintf(out, n, "--"); return; }
    decimal(u, sizeof(u), usada, 1);
    decimal(t, sizeof(t), total, total >= 10 ? 0 : 1);
    snprintf(out, n, "%s / %s GB", u, t);
}

static void encendido(char *out, size_t n, int min)
{
    if (min < 0)          snprintf(out, n, "--");
    else if (min >= 1440) snprintf(out, n, "%d d %d h", min / 1440, (min % 1440) / 60);
    else if (min >= 60)   snprintf(out, n, "%d h %d min", min / 60, min % 60);
    else                  snprintf(out, n, "%d min", min);
}

/* --- Piezas --------------------------------------------------------------- */

/* lv_label_set_text redibuja aunque el texto sea el mismo, y esto se repinta
 * una vez por segundo. */
static void texto(lv_obj_t *lbl, const char *txt)
{
    if (!lbl) return;
    const char *actual = lv_label_get_text(lbl);
    if (actual && strcmp(actual, txt) == 0) return;
    lv_label_set_text(lbl, txt);
}

static lv_obj_t *etiqueta(lv_obj_t *parent, const lv_font_t *f, uint32_t color,
                          const char *txt, lv_align_t al, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, txt);
    lv_obj_align(l, al, x, y);
    return l;
}

/* Un arco del borde. El de la CPU crece de abajo hacia arriba por la izquierda;
 * el de la GPU, igual por la derecha (por eso va al reves). */
static lv_obj_t *arco(lv_obj_t *parent, uint16_t desde, uint16_t hasta,
                      uint32_t color, bool al_reves)
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, ARCO_D, ARCO_D);
    lv_obj_center(a);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_bg_angles(a, desde, hasta);
    if (al_reves) lv_arc_set_mode(a, LV_ARC_MODE_REVERSE);
    lv_arc_set_range(a, 0, 100);
    lv_arc_set_value(a, 0);
    lv_obj_set_style_arc_width(a, ARCO_W, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(UI_CARD), LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, ARCO_W, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    return a;
}

/* Una fila de la pagina 2: el nombre a la izquierda, el valor a la derecha y,
 * si lleva, la barra debajo. */
static fila_t fila(lv_obj_t *pag, const char *nombre, uint32_t color, int y, int w,
                   bool con_barra)
{
    fila_t f = { 0 };
    lv_obj_t *c = lv_obj_create(pag);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, w, con_barra ? 30 : 20);
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    etiqueta(c, &lv_font_montserrat_14, color, nombre, LV_ALIGN_TOP_LEFT, 0, 1);
    /* montserrat y no UI_FONT_TEXT: la red lleva flechas, que son iconos. */
    f.valor = etiqueta(c, &lv_font_montserrat_14, UI_TEXT, "--", LV_ALIGN_TOP_RIGHT, 0, 1);

    if (con_barra) {
        f.barra = lv_bar_create(c);
        lv_obj_set_size(f.barra, w, 6);
        lv_obj_align(f.barra, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_bar_set_range(f.barra, 0, 100);
        lv_obj_set_style_bg_color(f.barra, lv_color_hex(UI_CARD), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(f.barra, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(f.barra, lv_color_hex(color), LV_PART_INDICATOR);
    }
    return f;
}

static void fila_set(fila_t *f, const char *txt, float p)
{
    if (f->valor) texto(f->valor, txt);
    if (f->barra) lv_bar_set_value(f->barra, isnan(p) ? 0 : (int32_t)lroundf(p), LV_ANIM_OFF);
}

/* --- Pintar --------------------------------------------------------------- */

static uint32_t color_temp(float c)
{
    if (isnan(c))  return UI_MUTED;
    if (c >= 85.0f) return UI_ALERT;
    if (c >= 75.0f) return UI_WARN;
    return UI_MUTED;
}

static void fps_set(const char *num, uint32_t color)
{
    texto(s_fps, num);
    lv_obj_set_style_text_color(s_fps, lv_color_hex(color), 0);
    /* El "fps" va pegado al numero, que cambia de ancho. */
    lv_obj_align_to(s_fps_pie, s_fps, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -9);
}

/* Las horas de juego no dependen del monitor: las cuenta HA, y se ven aunque
 * el PC este apagado. Sin dato, la linea no esta. */
static void jugado_pintar(void)
{
    int hoy, semana;
    bool hay = ha_juego_tiempo(&hoy, &semana);
    if (hay) {
        char buf[40];
        ha_texto_juego(buf, sizeof(buf), hoy, semana);
        texto(s_jugado, buf);
    }
    /* Como texto(): tocar el flag invalida aunque ya estuviera puesto, y con el
     * PC apagado esto corre cada 250 ms. */
    if (hay == lv_obj_has_flag(s_jugado, LV_OBJ_FLAG_HIDDEN)) {
        if (hay) lv_obj_clear_flag(s_jugado, LV_OBJ_FLAG_HIDDEN);
        else     lv_obj_add_flag(s_jugado, LV_OBJ_FLAG_HIDDEN);
    }
}

static void pintar(void)
{
    ha_pc_monitor_t m;
    bool hay = ha_pc_monitor_get(&m);
    char buf[72];

    jugado_pintar();

    if (!hay) {
        /* Sin datos todo queda en "--" y la linea de arriba cuenta por que:
         * el PC apagado, la primera medida en camino, o un agente que no
         * contesta (uno anterior al monitor, que hay que actualizar). */
        const char *por;
        if (!ha_pc_encendido())                              por = "PC apagado";
        else if (lv_tick_elaps(s_t_abierta) < ESPERA_PRIMERA_MS) por = "midiendo...";
        else                                                 por = "el agente no mide";
        texto(s_app, por);
        lv_obj_set_style_text_color(s_app, lv_color_hex(UI_MUTED), 0);
        fps_set("--", UI_DIM);
        lv_arc_set_value(s_arco_cpu, 0);
        lv_arc_set_value(s_arco_gpu, 0);
        texto(s_cpu, "--");
        texto(s_gpu, "--");
        texto(s_cpu_pie, "");
        texto(s_gpu_pie, "");
        fila_set(&s_ram, "--", NAN);
        fila_set(&s_vram, "--", NAN);
        fila_set(&s_disco, "--", NAN);
        texto(s_red, "--");
        texto(s_gpu_nombre, "");
        texto(s_pie2, "");
        return;
    }

    /* Los FPS y de donde salen. */
    if (m.fps >= 0) {
        snprintf(buf, sizeof(buf), "%d", m.fps);
        fps_set(buf, m.fps < 30 ? UI_ALERT : (m.fps < 50 ? UI_WARN : UI_TEXT));
        texto(s_app, m.app);
        lv_obj_set_style_text_color(s_app, lv_color_hex(UI_TITLE), 0);
    } else {
        fps_set("--", UI_DIM);
        texto(s_app, m.rtss ? "sin juego al frente" : "abre RTSS");
        lv_obj_set_style_text_color(s_app, lv_color_hex(UI_MUTED), 0);
    }

    /* CPU y GPU. */
    lv_arc_set_value(s_arco_cpu, isnan(m.cpu) ? 0 : (int16_t)lroundf(m.cpu));
    lv_arc_set_value(s_arco_gpu, isnan(m.gpu) ? 0 : (int16_t)lroundf(m.gpu));
    pct(buf, sizeof(buf), m.cpu);
    texto(s_cpu, buf);
    pct(buf, sizeof(buf), m.gpu);
    texto(s_gpu, buf);

    if (isnan(m.cpu_mhz)) {
        texto(s_cpu_pie, "");
    } else {
        char ghz[12];
        decimal(ghz, sizeof(ghz), m.cpu_mhz / 1000.0f, 2);
        snprintf(buf, sizeof(buf), "%s GHz", ghz);
        texto(s_cpu_pie, buf);
    }
    if (isnan(m.gpu_temp)) buf[0] = '\0';
    else                   snprintf(buf, sizeof(buf), "%d °C", (int)lroundf(m.gpu_temp));
    texto(s_gpu_pie, buf);
    lv_obj_set_style_text_color(s_gpu_pie, lv_color_hex(color_temp(m.gpu_temp)), 0);

    /* Pagina 2. */
    texto(s_gpu_nombre, m.gpu_nombre);
    gb(buf, sizeof(buf), m.ram_usada, m.ram_total);
    fila_set(&s_ram, buf, m.ram);
    gb(buf, sizeof(buf), m.vram, m.vram_total);
    fila_set(&s_vram, buf, (isnan(m.vram) || isnan(m.vram_total) || m.vram_total <= 0)
                           ? NAN : 100.0f * m.vram / m.vram_total);
    pct(buf, sizeof(buf), m.disco);
    fila_set(&s_disco, buf, m.disco);

    char rx[16], tx[16];
    bits(rx, sizeof(rx), m.red_rx);
    bits(tx, sizeof(tx), m.red_tx);
    snprintf(buf, sizeof(buf), LV_SYMBOL_DOWN "%s  " LV_SYMBOL_UP "%s", rx, tx);
    texto(s_red, buf);

    char enc[20];
    encendido(enc, sizeof(enc), m.encendido_min);
    if (m.procesos >= 0) snprintf(buf, sizeof(buf), "%d procesos\nencendido %s", m.procesos, enc);
    else                 snprintf(buf, sizeof(buf), "encendido %s", enc);
    texto(s_pie2, buf);
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    /* El aviso de que alguien mira. Con la pantalla dormida no se manda: el
     * PC deja de medir solo a los 12 s. */
    if (!ui_power_asleep() && lv_tick_elaps(s_t_pedido) >= HA_PC_MONITOR_PEDIR_MS) {
        s_t_pedido = lv_tick_get();
        ha_pc_monitor_pedir();
    }

    /* Se repinta con cada medida (sube la generacion) y cuando la ultima se
     * pone vieja, que no avisa: es justo que no llego nada. */
    ha_pc_monitor_t m;
    bool vigente = ha_pc_monitor_get(&m);
    uint32_t g = ha_generacion();
    if (g != s_gen_vista || vigente != s_vigente_vista || !vigente) {
        s_gen_vista = g;
        s_vigente_vista = vigente;
        pintar();
    }
}

/* --- Abrir y cerrar ------------------------------------------------------- */

static lv_obj_t *pagina(lv_obj_t *cont, int y)
{
    lv_obj_t *p = lv_obj_create(cont);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, 240, 240);
    lv_obj_set_pos(p, 0, y);
    /* No scrollea ella: el arrastre pasa al contenedor, que es el que pasa de
     * pagina. */
    lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    return p;
}

static void rendimiento_open(lv_obj_t *parent)
{
    /* Las dos paginas en un contenedor que scrollea en vertical y frena en
     * cada una. Un deslizar horizontal no lo mueve, asi que sigue llegando a
     * la pantalla como el gesto de volver. */
    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_remove_style_all(cont);
    lv_obj_set_size(cont, 240, 240);
    lv_obj_center(cont);
    lv_obj_set_scroll_dir(cont, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(cont, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(cont, LV_OBJ_FLAG_SCROLL_ONE);

    /* --- Pagina 1: FPS, CPU y GPU --- */
    lv_obj_t *p1 = pagina(cont, 0);
    ui_title(p1, "Rendimiento");
    s_arco_cpu = arco(p1, 145, 215, C_CPU, false);
    s_arco_gpu = arco(p1, 325, 35, C_GPU, true);

    s_app = etiqueta(p1, UI_FONT_TEXT, UI_MUTED, "", LV_ALIGN_CENTER, 0, -70);
    lv_obj_set_width(s_app, 160);
    lv_label_set_long_mode(s_app, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_app, LV_TEXT_ALIGN_CENTER, 0);

    s_fps = etiqueta(p1, &lv_font_montserrat_48, UI_DIM, "--", LV_ALIGN_CENTER, -8, -34);
    s_fps_pie = etiqueta(p1, &lv_font_montserrat_14, UI_MUTED, "fps", LV_ALIGN_CENTER, 0, 0);

    etiqueta(p1, &lv_font_montserrat_14, C_CPU, "CPU", LV_ALIGN_CENTER, -BLOQUE_X, 4);
    s_cpu = etiqueta(p1, &lv_font_montserrat_28, UI_TEXT, "--", LV_ALIGN_CENTER, -BLOQUE_X, 27);
    s_cpu_pie = etiqueta(p1, &lv_font_montserrat_14, UI_MUTED, "", LV_ALIGN_CENTER, -BLOQUE_X, 50);
    etiqueta(p1, &lv_font_montserrat_14, C_GPU, "GPU", LV_ALIGN_CENTER, BLOQUE_X, 4);
    s_gpu = etiqueta(p1, &lv_font_montserrat_28, UI_TEXT, "--", LV_ALIGN_CENTER, BLOQUE_X, 27);
    s_gpu_pie = etiqueta(p1, UI_FONT_TEXT, UI_MUTED, "", LV_ALIGN_CENTER, BLOQUE_X, 50);

    /* Lo jugado, entre los pies de CPU y GPU (hasta y=179) y la flecha (desde
     * y=212): centrada en y=190, es la unica franja libre de la pagina. Ahi el
     * circulo mide 182 px en el borde de abajo del texto, y por eso va en
     * montserrat_14 -mas angosta que UI_FONT_TEXT, y la que tiene el "•"- y
     * con "sem." en vez de "semana": el caso mas largo ("Hoy 45 min • sem.
     * 50 min", 180 px) entra justo. El ancho fijo con puntos es por si llega
     * algo que no se espera: se corta, pero no se sale del circulo. */
    s_jugado = etiqueta(p1, &lv_font_montserrat_14, UI_MUTED, "", LV_ALIGN_CENTER, 0, 70);
    lv_obj_set_width(s_jugado, 184);
    lv_label_set_long_mode(s_jugado, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_jugado, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(s_jugado, LV_OBJ_FLAG_HIDDEN);

    /* La pista de que hay una pagina mas. */
    etiqueta(p1, &lv_font_montserrat_14, UI_DIM, LV_SYMBOL_DOWN, LV_ALIGN_BOTTOM_MID, 0, -12);

    /* --- Pagina 2: memoria, disco y red --- */
    lv_obj_t *p2 = pagina(cont, 240);
    s_gpu_nombre = etiqueta(p2, &lv_font_montserrat_14, UI_MUTED, "", LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_set_width(s_gpu_nombre, 150);
    lv_label_set_long_mode(s_gpu_nombre, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_gpu_nombre, LV_TEXT_ALIGN_CENTER, 0);

    /* La de la red es mas ancha (lleva dos numeros) y entra porque esta mas
     * cerca del medio, donde el circulo es mas ancho. */
    s_ram   = fila(p2, "Memoria", C_RAM,   46, FILA_W, true);
    s_vram  = fila(p2, "Video",   C_GPU,   82, FILA_W, true);
    s_disco = fila(p2, "Disco",   C_DISCO, 118, FILA_W, true);
    fila_t red = fila(p2, "Red",  C_RED,   154, 200, false);
    s_red = red.valor;

    s_pie2 = etiqueta(p2, &lv_font_montserrat_14, UI_MUTED, "", LV_ALIGN_TOP_MID, 0, 180);
    lv_obj_set_style_text_align(s_pie2, LV_TEXT_ALIGN_CENTER, 0);

    s_t_abierta = lv_tick_get();
    s_t_pedido = s_t_abierta;
    ha_pc_monitor_pedir();
    ui_power_inhibit(true);

    s_vigente_vista = false;
    s_gen_vista = ha_generacion();
    pintar();
    s_timer = lv_timer_create(tick_cb, 250, NULL);
}

static void rendimiento_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    ui_power_inhibit(false);
    s_app = s_fps = s_fps_pie = s_arco_cpu = s_arco_gpu = NULL;
    s_cpu = s_cpu_pie = s_gpu = s_gpu_pie = s_red = s_gpu_nombre = s_pie2 = NULL;
    s_jugado = NULL;
    memset(&s_ram, 0, sizeof(s_ram));
    memset(&s_vram, 0, sizeof(s_vram));
    memset(&s_disco, 0, sizeof(s_disco));
}

const tool_t tool_rendimiento = {
    .name = "Rendimiento",
    .icon = LV_SYMBOL_IMAGE,
    .accent = C_CPU,
    .open = rendimiento_open,
    .close = rendimiento_close,
    .hidden = true,      /* se abre desde la ficha de PC */
};
