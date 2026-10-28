/*
 * tool_ajustes.c - La configuracion del reloj.
 *
 * Antes esto era un slider de brillo y cuatro lineas de diagnostico, mientras
 * ui_power ya sabia hacer seis cosas mas -apagado por inactividad, despertar
 * al mover y su sensibilidad, modo noche con franja horaria- que no tenian
 * ninguna forma de tocarse. Las opciones existian y eran inalcanzables.
 *
 * La interfaz esta portada de la tool Config del minitool, que ya estaba
 * pensada para una pantalla redonda:
 *
 *   - Filas tipo pildora con el icono en un chip de color, el nombre del
 *     ajuste y su valor debajo en gris. Objetivos tactiles grandes.
 *   - Lista CURVADA: cada fila se corre horizontalmente siguiendo el borde y
 *     se atenua al alejarse del centro. En una pantalla redonda una lista
 *     recta desperdicia las esquinas y se corta fea.
 *   - Snap al centro: el scroll siempre deja una fila centrada, la que esta
 *     en foco.
 *   - Los booleanos son switches de verdad, no texto que dice si o no.
 *   - Lo que tiene varias opciones abre una SUBPAGINA con la lista y un check
 *     en la elegida, en vez de ciclar a ciegas con cada toque. El brillo abre
 *     un arco a pantalla completa, que es el control natural de un display
 *     redondo.
 *
 * La tool Red no sale del menu principal: se abre desde aca (marcada hidden en
 * su definicion). El gesto de volver la devuelve a esta pantalla.
 */
#include "tool.h"
#include "ui_menu.h"
#include "ui_notify.h"
#include "ui_power.h"
#include "ui_rotacion.h"
#include "ui_theme.h"
#include "wifi_manager.h"
#include "mqtt_hub.h"
#include "qmi8658.h"

#include <math.h>
#include <stdio.h>

#include "esp_app_desc.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"

/* Tools que esta pantalla agrupa (definidas en sus propios .c). */
extern const tool_t tool_wifi;
extern const tool_t tool_wifiscan;

/* Geometria */
#define SCREEN_R     120    /* radio de la pantalla, para curvar la lista */
#define CARD_W       178
#define CARD_H        54
#define LIST_PAD     ((240 - CARD_H) / 2)   /* deja centrar la 1a y la ultima */

/* Tiempos ofrecidos para apagar la pantalla, en segundos (0 = nunca). */
static const int SLEEP_OPTS[] = { 15, 30, 45, 60, 120, 300, 0 };
#define SLEEP_OPTS_N ((int)(sizeof(SLEEP_OPTS) / sizeof(SLEEP_OPTS[0])))

static lv_obj_t *s_list = NULL;
static lv_obj_t *s_page = NULL;      /* subpagina abierta (overlay) */
static lv_obj_t *s_val_bright = NULL;
static lv_obj_t *s_val_sleep = NULL;
static lv_obj_t *s_val_sens = NULL;
static lv_obj_t *s_motion_sw = NULL;
static lv_obj_t *s_val_night = NULL;
static lv_obj_t *s_night_sw = NULL;
static lv_obj_t *s_val_rot = NULL;
static lv_obj_t *s_bright_arc_lbl = NULL;

/* ---------------------------- Textos de valor ---------------------------- */

static void fmt_sleep(int s, char *out, int n)
{
    if (s == 0)      snprintf(out, n, "Nunca");
    else if (s < 60) snprintf(out, n, "%d segundos", s);
    else             snprintf(out, n, "%d minuto%s", s / 60, (s / 60) == 1 ? "" : "s");
}

static void refresh_values(void)
{
    char b[24];
    if (s_val_bright) lv_label_set_text_fmt(s_val_bright, "%d %%", ui_power_get_brightness());
    if (s_val_sleep)  { fmt_sleep(ui_power_get_sleep_s(), b, sizeof(b)); lv_label_set_text(s_val_sleep, b); }
    if (s_val_sens)   lv_label_set_text(s_val_sens, ui_power_sens_name(ui_power_get_sensitivity()));
    /* "grados" y no "°": el valor va en montserrat 14, que no trae el signo. */
    if (s_val_rot) {
        int g = ui_rotacion_get();
        if (g) lv_label_set_text_fmt(s_val_rot, "%d grados", g);
        else   lv_label_set_text(s_val_rot, "Normal");
    }

    if (s_val_sens) {
        /* Sin despertar por movimiento, la sensibilidad no aplica. */
        bool on = ui_power_get_motion_wake();
        lv_obj_set_style_text_color(s_val_sens, lv_color_hex(on ? UI_MUTED : UI_DIM), 0);
    }

    if (s_val_night) {
        lv_label_set_text_fmt(s_val_night, "%02d:00 - %02d:00",
                              ui_power_get_night_start(), ui_power_get_night_end());
        bool on = ui_power_get_night();
        lv_obj_set_style_text_color(s_val_night, lv_color_hex(on ? UI_MUTED : UI_DIM), 0);
    }
}

/* ------------------------------ Lista curvada ---------------------------- */

/*
 * Curvado: cada fila se corre en X siguiendo la circunferencia
 * (x = R - raiz(R^2 - dy^2)) y se atenua segun se aleja del centro vertical.
 * Es lo que hace que la lista abrace el borde redondo en vez de quedar
 * cortada en las esquinas.
 */
static void list_scroll_cb(lv_event_t *e)
{
    lv_obj_t *cont = lv_event_get_target(e);
    lv_area_t ca;
    lv_obj_get_coords(cont, &ca);
    lv_coord_t center_y = (ca.y1 + ca.y2) / 2;

    uint32_t n = lv_obj_get_child_cnt(cont);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *child = lv_obj_get_child(cont, i);
        lv_area_t a;
        lv_obj_get_coords(child, &a);
        lv_coord_t child_y = (a.y1 + a.y2) / 2;

        int dy = child_y - center_y;
        if (dy < 0) dy = -dy;
        if (dy > SCREEN_R) dy = SCREEN_R;

        /* Sangria siguiendo el circulo, a media escala para que no exagere. */
        int inset = SCREEN_R - (int)sqrtf((float)(SCREEN_R * SCREEN_R - dy * dy));
        lv_obj_set_style_translate_x(child, inset / 2, 0);

        /* Lo que se aleja del foco se apaga. */
        int opa = 255 - (dy * 170) / SCREEN_R;
        if (opa < 60) opa = 60;
        lv_obj_set_style_opa(child, (lv_opa_t)opa, 0);
    }
}

/* ------------------------------ Subpaginas ------------------------------- */

static void ori_soltar(void);

static void page_close(void)
{
    ori_soltar();      /* si la abierta era la orientacion, su timer se va */
    if (s_page) { lv_obj_del(s_page); s_page = NULL; }
    s_bright_arc_lbl = NULL;
    refresh_values();
}

static void page_back_cb(lv_event_t *e) { (void)e; page_close(); }

/*
 * Overlay a pantalla completa, con el boton de volver ABAJO AL CENTRO.
 *
 * En una pantalla redonda las esquinas no existen: un boton arriba a la
 * izquierda queda medio cortado por el circulo y es incomodo de acertar.
 * Abajo al centro es la zona mas ancha y accesible, y no compite con el
 * contenido.
 *
 * 'title' puede ser NULL cuando la pagina se explica sola (el brillo es un
 * arco enorme con el porcentaje en el medio: un encabezado ahi solo chocaria
 * con el borde del arco).
 */
/* El overlay a secas, sin titulo ni volver: para la pagina que necesita el
 * borde entero (la orientacion), y la base de todas las demas. */
static lv_obj_t *page_base(void)
{
    if (s_page) page_close();

    s_page = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_page);
    lv_obj_set_size(s_page, 240, 240);
    lv_obj_center(s_page);
    lv_obj_set_style_bg_color(s_page, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(s_page, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_page, LV_OBJ_FLAG_SCROLLABLE);
    return s_page;
}

static lv_obj_t *page_create(const char *title)
{
    page_base();

    if (title) {
        lv_obj_t *t = lv_label_create(s_page);
        lv_obj_set_style_text_font(t, UI_FONT_TEXT, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(UI_TITLE), 0);
        lv_label_set_text(t, title);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 34);
    }

    lv_obj_t *back = lv_btn_create(s_page);
    lv_obj_set_size(back, 76, 38);
    lv_obj_align(back, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_set_style_radius(back, 19, 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(UI_BTN), 0);
    lv_obj_set_style_bg_color(back, lv_color_hex(UI_BTN_PRESS), LV_STATE_PRESSED);
    lv_obj_add_event_cb(back, page_back_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, LV_SYMBOL_LEFT);
    lv_obj_center(bl);

    return s_page;
}

/* --- Subpagina: brillo (arco, el control natural de una pantalla redonda) - */

static void bright_arc_cb(lv_event_t *e)
{
    lv_obj_t *arc = lv_event_get_target(e);
    int v = (int)lv_arc_get_value(arc);
    /* ui_power_set_brightness y NO bsp_backlight_set: ui_power es quien guarda
     * el valor y quien lo repone al despertar la pantalla. Tocando el
     * backlight directo -como hacia esta tool antes- el brillo elegido se
     * perdia en el siguiente apagado. */
    ui_power_set_brightness(v);
    if (s_bright_arc_lbl) lv_label_set_text_fmt(s_bright_arc_lbl, "%d%%", v);
}

static void page_brightness(lv_event_t *e)
{
    (void)e;
    /* Sin titulo: el arco con el porcentaje gigante se explica solo. */
    lv_obj_t *p = page_create(NULL);

    lv_obj_t *arc = lv_arc_create(p);
    lv_obj_set_size(arc, 150, 150);
    lv_obj_align(arc, LV_ALIGN_CENTER, 0, -14);
    /* ADV_HITTEST: el arco solo responde al toque sobre su propia linea. Sin
     * esto se queda con todo su rectangulo y un toque en el centro pegaria un
     * salto al valor sin querer. */
    lv_obj_add_flag(arc, LV_OBJ_FLAG_ADV_HITTEST);
    lv_arc_set_rotation(arc, 135);
    lv_arc_set_bg_angles(arc, 0, 270);
    lv_arc_set_range(arc, 10, 100);
    lv_arc_set_value(arc, ui_power_get_brightness());
    lv_obj_set_style_arc_width(arc, 12, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(UI_BTN), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 12, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0xF1C40F), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(arc, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(arc, 6, LV_PART_KNOB);
    /* VALUE_CHANGED se emite mientras se arrastra: el brillo sigue al dedo. */
    lv_obj_add_event_cb(arc, bright_arc_cb, LV_EVENT_VALUE_CHANGED, NULL);

    s_bright_arc_lbl = lv_label_create(p);
    lv_obj_set_style_text_font(s_bright_arc_lbl, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_bright_arc_lbl, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text_fmt(s_bright_arc_lbl, "%d%%", ui_power_get_brightness());
    lv_obj_align(s_bright_arc_lbl, LV_ALIGN_CENTER, 0, -14);
}

/* --- Subpagina: orientacion (el giroscopio) -------------------------------
 *
 * Se gira el reloj y la burbuja del anillo sigue apuntando hacia arriba, como
 * la aguja de una brujula: la marca que le queda debajo es el giro que
 * necesita la interfaz para quedar derecha. "Fijar" lo aplica, redondeado a la
 * marca mas cercana. Las marcas tambien se pueden tocar.
 *
 * Giroscopio y no gravedad: el reloj vive acostado en el escritorio, y
 * acostado la gravedad cae derecho a traves de la pantalla y no dice hacia que
 * lado mira. La velocidad de giro alrededor del eje de la pantalla si lo dice,
 * este parado o acostado: se integra mientras la pagina esta abierta,
 * partiendo del giro que ya tiene la interfaz.
 *
 * Las marcas van fijas al VIDRIO (sin girar: 0 arriba, 90 a la derecha) y se
 * dibujan restando el giro puesto. Por eso la marca de arriba es siempre la
 * que esta puesta, y al girar el reloj la que sube a lo mas alto es la nueva.
 */

#define ORI_R_ANILLO   108     /* radio del anillo, de los puntos y de la burbuja */
#define ORI_R_MARCA     84     /* radio de las etiquetas 0/90/180/270 */
#define ORI_MUESTRA_MS  20     /* 50 Hz: la burbuja se mueve suave */
#define ORI_ZONA_MUERTA 1.5f   /* dps: menos que esto es ruido del sensor, no giro */
#define ORI_SESGO_N     16     /* muestras para medir el sesgo al abrir (~0,3 s) */

/* El eje Z del QMI8658 apunta HACIA ADENTRO de la pantalla: acostado boca
 * arriba el acelerometro marca az = -1 g (medido por GET /imu el 27-10-2026).
 * Por la regla de la mano derecha, entonces, gz > 0 es un giro horario visto
 * de frente. Si la burbuja acompañara al giro en vez de quedarse arriba, es
 * este signo. */
#define ORI_SIGNO_GZ    1.0f

static lv_timer_t *s_ori_timer;
static lv_obj_t *s_ori_burbuja, *s_ori_num, *s_ori_grado;
static lv_obj_t *s_ori_marca[4], *s_ori_punto[4];
static float s_ori_theta;          /* giro que necesita la interfaz, en grados */
static int64_t s_ori_t_us;
static float s_ori_sesgo, s_ori_suma, s_ori_min, s_ori_max;
static int s_ori_sesgo_n;
static int s_ori_marca_vista, s_ori_num_visto;
static lv_coord_t s_ori_bx, s_ori_by;

static void ori_soltar(void)
{
    if (!s_ori_timer) return;
    lv_timer_del(s_ori_timer);
    s_ori_timer = NULL;
    ui_power_inhibit(false);           /* en par con el de page_orientacion */
    s_ori_burbuja = s_ori_num = s_ori_grado = NULL;
    for (int k = 0; k < 4; k++) s_ori_marca[k] = s_ori_punto[k] = NULL;
}

/* Ubica un objeto sobre un circulo: 'grados' en el marco de la interfaz,
 * medidos en sentido horario desde arriba. */
static void ori_polar(lv_obj_t *o, int radio, float grados)
{
    float a = grados * (float)M_PI / 180.0f;
    lv_obj_align(o, LV_ALIGN_CENTER, (lv_coord_t)lroundf(radio * sinf(a)),
                 (lv_coord_t)lroundf(-radio * cosf(a)));
}

static lv_obj_t *ori_punto(lv_obj_t *p, float grados, int d, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, d, d);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    ori_polar(o, ORI_R_ANILLO, grados);
    return o;
}

static int ori_marca_de(float theta)
{
    return ((int)lroundf(theta) + 45) / 90 % 4;
}

/* Corre a 50 Hz, asi que solo toca lo que cambio: mover la burbuja o
 * reescribir el numero invalida su area aunque quede igual. */
static void ori_pintar(void)
{
    if (!s_ori_burbuja) return;
    s_ori_theta = fmodf(s_ori_theta, 360.0f);
    if (s_ori_theta < 0) s_ori_theta += 360.0f;

    float a = (s_ori_theta - ui_rotacion_get()) * (float)M_PI / 180.0f;
    lv_coord_t bx = (lv_coord_t)lroundf(ORI_R_ANILLO * sinf(a));
    lv_coord_t by = (lv_coord_t)lroundf(-ORI_R_ANILLO * cosf(a));
    if (bx != s_ori_bx || by != s_ori_by) {
        s_ori_bx = bx;
        s_ori_by = by;
        lv_obj_align(s_ori_burbuja, LV_ALIGN_CENTER, bx, by);
    }

    int num = (int)lroundf(s_ori_theta) % 360;
    if (num != s_ori_num_visto) {
        s_ori_num_visto = num;
        lv_label_set_text_fmt(s_ori_num, "%d", num);
        /* El signo va aparte, en la fuente de 16: la montserrat de 48 no lo
         * trae. Se vuelve a pegar al numero cada vez que este cambia de ancho. */
        lv_obj_update_layout(s_ori_num);
        lv_obj_align_to(s_ori_grado, s_ori_num, LV_ALIGN_OUT_RIGHT_TOP, 2, 6);
    }

    int marca = ori_marca_de(s_ori_theta);
    if (marca != s_ori_marca_vista) {
        s_ori_marca_vista = marca;
        for (int k = 0; k < 4; k++) {
            lv_obj_t *l = lv_obj_get_child(s_ori_marca[k], 0);
            lv_obj_set_style_text_color(l, lv_color_hex(k == marca ? UI_TEXT : UI_MUTED), 0);
            lv_obj_set_style_bg_color(s_ori_punto[k],
                lv_color_hex(k == marca ? UI_WARN : UI_MUTED), 0);
        }
    }
}

static void ori_tick_cb(lv_timer_t *t)
{
    (void)t;
    int64_t ahora = esp_timer_get_time();
    float dt = (float)(ahora - s_ori_t_us) / 1e6f;
    s_ori_t_us = ahora;
    if (dt > 0.2f) dt = 0.2f;          /* un tiron de LVGL no es un giro */

    float gx, gy, gz;
    if (!qmi8658_available() || qmi8658_read_gyro(&gx, &gy, &gz) != ESP_OK) return;

    if (s_ori_sesgo_n < ORI_SESGO_N) {
        /* Primero el sesgo: con el reloj quieto, el giroscopio no marca cero
         * sino unos pocos dps, y eso integrado hace caminar la burbuja sola.
         * Recien se toma si las muestras estuvieron parejas: si el reloj ya
         * venia girando, se usa cero y que lo cubra la zona muerta. */
        if (s_ori_sesgo_n == 0) s_ori_min = s_ori_max = gz;
        if (gz < s_ori_min) s_ori_min = gz;
        if (gz > s_ori_max) s_ori_max = gz;
        s_ori_suma += gz;
        if (++s_ori_sesgo_n == ORI_SESGO_N && s_ori_max - s_ori_min < 3.0f) {
            s_ori_sesgo = s_ori_suma / ORI_SESGO_N;
        }
        return;
    }

    /* El reloj gira en un sentido y la interfaz tiene que girar en el otro
     * para quedar derecha: de ahi la resta. */
    float w = gz - s_ori_sesgo;
    if (fabsf(w) > ORI_ZONA_MUERTA) {
        s_ori_theta -= ORI_SIGNO_GZ * w * dt;
        ori_pintar();
    }
}

static void ori_marca_cb(lv_event_t *e)
{
    s_ori_theta = (float)((int)(intptr_t)lv_event_get_user_data(e) * 90);
    ori_pintar();
}

static void ori_fijar_cb(lv_event_t *e)
{
    (void)e;
    int g = ori_marca_de(s_ori_theta) * 90;
    page_close();
    ui_rotacion_set(g);
    refresh_values();
}

static lv_obj_t *ori_boton(lv_obj_t *p, const char *txt, uint32_t color, int w,
                           int dx, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_btn_create(p);
    lv_obj_set_size(b, w, 38);
    lv_obj_align(b, LV_ALIGN_CENTER, dx, 46);
    lv_obj_set_style_radius(b, 19, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    return l;
}

static void page_orientacion(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_base();
    int r0 = ui_rotacion_get();

    lv_obj_t *anillo = lv_arc_create(p);
    lv_obj_set_size(anillo, 2 * ORI_R_ANILLO + 4, 2 * ORI_R_ANILLO + 4);
    lv_obj_center(anillo);
    lv_arc_set_bg_angles(anillo, 0, 360);
    lv_obj_remove_style(anillo, NULL, LV_PART_KNOB);
    lv_obj_remove_style(anillo, NULL, LV_PART_INDICATOR);
    lv_obj_clear_flag(anillo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(anillo, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(anillo, lv_color_hex(UI_LINE), LV_PART_MAIN);

    /* Un punto cada 30°, mas grandes en las cuatro marcas, y la etiqueta de
     * cada marca hacia adentro. Todo en angulos del vidrio menos el giro
     * puesto (ver arriba). */
    for (int i = 0; i < 12; i++) {
        if (i % 3) ori_punto(p, i * 30 - r0, 6, UI_LINE);
    }
    for (int k = 0; k < 4; k++) {
        s_ori_punto[k] = ori_punto(p, k * 90 - r0, 12, UI_MUTED);

        lv_obj_t *m = lv_obj_create(p);
        lv_obj_remove_style_all(m);
        lv_obj_set_size(m, 56, 36);       /* blanco comodo para el dedo */
        lv_obj_clear_flag(m, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(m, ori_marca_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        ori_polar(m, ORI_R_MARCA, k * 90 - r0);
        lv_obj_t *l = lv_label_create(m);
        lv_obj_set_style_text_font(l, UI_FONT_TEXT, 0);    /* el signo de grado */
        lv_label_set_text_fmt(l, "%d°", k * 90);
        lv_obj_center(l);
        s_ori_marca[k] = m;
    }

    lv_obj_t *pista = lv_label_create(p);
    lv_obj_set_style_text_font(pista, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(pista, lv_color_hex(UI_DIM), 0);
    lv_label_set_text(pista, qmi8658_available() ? "gira el reloj" : "toca una marca");
    lv_obj_align(pista, LV_ALIGN_CENTER, 0, -44);

    s_ori_num = lv_label_create(p);
    lv_obj_set_style_text_font(s_ori_num, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_ori_num, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(s_ori_num, "0");
    lv_obj_align(s_ori_num, LV_ALIGN_CENTER, -4, -4);

    s_ori_grado = lv_label_create(p);
    lv_obj_set_style_text_font(s_ori_grado, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(s_ori_grado, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(s_ori_grado, "°");

    /* Volver y Fijar al centro y no abajo, como en las otras paginas: abajo
     * esta la marca de 180°. */
    ori_boton(p, LV_SYMBOL_LEFT, UI_BTN, 60, -38, page_back_cb);
    lv_obj_t *fl = ori_boton(p, "Fijar", UI_ACCENT, 76, 34, ori_fijar_cb);
    lv_obj_set_style_text_font(fl, UI_FONT_TEXT, 0);

    /* La burbuja va ultima, para quedar encima del anillo. El borde del color
     * del fondo la despega de la linea. */
    s_ori_burbuja = lv_obj_create(p);
    lv_obj_remove_style_all(s_ori_burbuja);
    lv_obj_set_size(s_ori_burbuja, 20, 20);
    lv_obj_set_style_radius(s_ori_burbuja, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ori_burbuja, lv_color_hex(UI_WARN), 0);
    lv_obj_set_style_bg_opa(s_ori_burbuja, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_ori_burbuja, 3, 0);
    lv_obj_set_style_border_color(s_ori_burbuja, lv_color_hex(UI_BG), 0);
    lv_obj_clear_flag(s_ori_burbuja, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_ori_theta = (float)r0;
    s_ori_sesgo = s_ori_suma = 0;
    s_ori_sesgo_n = 0;
    s_ori_marca_vista = s_ori_num_visto = -1;
    s_ori_bx = s_ori_by = LV_COORD_MIN;
    ori_pintar();

    /* Girar el reloj no es tocarlo: sin esto la pantalla se apagaria en medio
     * de la vuelta. */
    ui_power_inhibit(true);
    s_ori_t_us = esp_timer_get_time();
    s_ori_timer = lv_timer_create(ori_tick_cb, ORI_MUESTRA_MS, NULL);
}

/* --- Subpaginas de opciones (una lista con check en la elegida) ----------- */

typedef void (*opt_apply_t)(int index);

static opt_apply_t s_opt_apply = NULL;

static void opt_click_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_opt_apply) s_opt_apply(idx);
    page_close();
}

static void page_options(const char *title, const char **labels, int n,
                         int selected, opt_apply_t apply)
{
    lv_obj_t *p = page_create(title);
    s_opt_apply = apply;

    /* Entre el titulo y el boton de volver, sin taparlo. */
    lv_obj_t *list = lv_obj_create(p);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 192, 124);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 58);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    for (int i = 0; i < n; i++) {
        lv_obj_t *btn = lv_btn_create(list);
        lv_obj_set_size(btn, LV_PCT(100), 40);
        lv_obj_set_style_radius(btn, 20, 0);
        lv_obj_set_style_bg_color(btn, lv_color_hex(i == selected ? 0x2A4356 : UI_CARD), 0);
        lv_obj_add_event_cb(btn, opt_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *lbl = lv_label_create(btn);
        lv_obj_set_style_text_font(lbl, UI_FONT_TEXT, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(UI_TEXT), 0);
        lv_label_set_text(lbl, labels[i]);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 14, 0);

        if (i == selected) {
            lv_obj_t *ok = lv_label_create(btn);
            lv_label_set_text(ok, LV_SYMBOL_OK);
            lv_obj_set_style_text_color(ok, lv_color_hex(UI_OK), 0);
            lv_obj_align(ok, LV_ALIGN_RIGHT_MID, -12, 0);
        }
    }
}

static void apply_sleep(int idx)
{
    if (idx >= 0 && idx < SLEEP_OPTS_N) ui_power_set_sleep_s(SLEEP_OPTS[idx]);
}

static void page_sleep(lv_event_t *e)
{
    (void)e;
    static char bufs[SLEEP_OPTS_N][24];
    const char *labels[SLEEP_OPTS_N];
    int sel = 0;
    for (int i = 0; i < SLEEP_OPTS_N; i++) {
        fmt_sleep(SLEEP_OPTS[i], bufs[i], sizeof(bufs[i]));
        labels[i] = bufs[i];
        if (SLEEP_OPTS[i] == ui_power_get_sleep_s()) sel = i;
    }
    page_options("Apagar pantalla", labels, SLEEP_OPTS_N, sel, apply_sleep);
}

/* --- Subpaginas de la franja nocturna (hora de inicio y de fin) ----------- */

static char s_hour_bufs[24][8];

static void apply_night_start(int idx)
{
    ui_power_set_night_range(idx, ui_power_get_night_end());
}

static void apply_night_end(int idx)
{
    ui_power_set_night_range(ui_power_get_night_start(), idx);
}

static void page_night_hours(bool start)
{
    const char *labels[24];
    for (int i = 0; i < 24; i++) {
        snprintf(s_hour_bufs[i], sizeof(s_hour_bufs[i]), "%02d:00", i);
        labels[i] = s_hour_bufs[i];
    }
    page_options(start ? "Empieza" : "Termina", labels, 24,
                 start ? ui_power_get_night_start() : ui_power_get_night_end(),
                 start ? apply_night_start : apply_night_end);
}

static void page_night_start_cb(lv_event_t *e) { (void)e; page_night_hours(true); }
static void page_night_end_cb(lv_event_t *e)   { (void)e; page_night_hours(false); }

static void apply_sens(int idx) { ui_power_set_sensitivity((ui_power_sens_t)idx); }

static void page_sens(lv_event_t *e)
{
    (void)e;
    const char *labels[UI_POWER_SENS_COUNT];
    for (int i = 0; i < UI_POWER_SENS_COUNT; i++) labels[i] = ui_power_sens_name((ui_power_sens_t)i);
    page_options("Sensibilidad", labels, UI_POWER_SENS_COUNT,
                 (int)ui_power_get_sensitivity(), apply_sens);
}

/* --- Subpagina: datos del equipo ----------------------------------------- */

/* Calidad del enlace en palabras. El dBm se lo lee quien ya sabe; la palabra
 * la entiende cualquiera, y es lo que uno quiere saber cuando el reloj anda
 * raro: si es la senal o es otra cosa. */
static const char *calidad_senal(int rssi)
{
    if (rssi >= -55) return "excelente";
    if (rssi >= -67) return "buena";
    if (rssi >= -75) return "justa";
    return "pobre";
}

static void info_linea(lv_obj_t *list, const char *etiqueta, const char *valor)
{
    lv_obj_t *fila = lv_obj_create(list);
    lv_obj_remove_style_all(fila);
    lv_obj_set_size(fila, LV_PCT(100), 26);
    lv_obj_clear_flag(fila, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *l = lv_label_create(fila);
    lv_label_set_text(l, etiqueta);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *v = lv_label_create(fila);
    lv_obj_set_style_text_font(v, UI_FONT_TEXT, 0);
    lv_label_set_text(v, valor);
    lv_obj_set_style_text_color(v, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
}

static void page_info(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_create("Equipo");

    lv_obj_t *list = lv_obj_create(p);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 172, 118);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 60);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    char buf[48];

    const esp_app_desc_t *app = esp_app_get_description();
    info_linea(list, "Version", app ? app->version : "?");

    const esp_partition_t *run = esp_ota_get_running_partition();
    info_linea(list, "Ranura", run ? run->label : "?");

    long long min = esp_timer_get_time() / 60000000LL;
    if (min >= 1440)    snprintf(buf, sizeof(buf), "%lld d", min / 1440);
    else if (min >= 60) snprintf(buf, sizeof(buf), "%lld h", min / 60);
    else                snprintf(buf, sizeof(buf), "%lld min", min);
    info_linea(list, "Encendido", buf);

    char ssid[33] = "";
    wifi_manager_get_ssid(ssid, sizeof(ssid));
    info_linea(list, "Red", wifi_manager_is_connected() ? ssid : "sin conectar");

    wifi_ap_record_t ap;
    if (wifi_manager_is_connected() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        snprintf(buf, sizeof(buf), "%d dBm", ap.rssi);
        info_linea(list, "Senal", buf);
        info_linea(list, "Calidad", calidad_senal(ap.rssi));
    }

    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (nif && esp_netif_get_ip_info(nif, &ip) == ESP_OK && ip.ip.addr) {
        snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ip.ip));
    } else {
        snprintf(buf, sizeof(buf), "sin red");
    }
    info_linea(list, "IP", buf);

    info_linea(list, "Broker", mqtt_hub_connected() ? "conectado" : "sin conexion");

    snprintf(buf, sizeof(buf), "%u KB", (unsigned)(esp_get_free_heap_size() / 1024));
    info_linea(list, "Libre", buf);
}

/* --- Subpagina: reiniciar (con confirmacion) ------------------------------ */

static void reiniciar_si_cb(lv_event_t *e)
{
    (void)e;
    ui_notify_push("HomeDeck", NOTIFY_INFO, "Reiniciando...");
    /* Un respiro para que la notificacion alcance a dibujarse. */
    lv_timer_handler();
    esp_restart();
}

static void reiniciar_no_cb(lv_event_t *e) { (void)e; page_close(); }

/* Con confirmacion, y no directo como antes: en una lista que se recorre con
 * el dedo, un toque de mas no puede costar un reinicio. */
static void page_reiniciar(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_create(NULL);

    lv_obj_t *t = lv_label_create(p);
    lv_obj_set_style_text_font(t, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(t, "Reiniciar el reloj?");
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -48);

    lv_obj_t *sub = lv_label_create(p);
    lv_obj_set_style_text_font(sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(UI_MUTED), 0);
    lv_label_set_text(sub, "Las luces siguen andando");
    lv_obj_align(sub, LV_ALIGN_CENTER, 0, -26);

    lv_obj_t *si = ui_pill(p, "Si, reiniciar", UI_ALERT, reiniciar_si_cb, NULL);
    lv_obj_align(si, LV_ALIGN_CENTER, 0, 10);

    lv_obj_t *no = ui_pill(p, "No", UI_BTN, reiniciar_no_cb, NULL);
    lv_obj_align(no, LV_ALIGN_CENTER, 0, 56);
}

/* -------------------------------- Callbacks ------------------------------ */

static void motion_sw_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    ui_power_set_motion_wake(lv_obj_has_state(sw, LV_STATE_CHECKED));
    refresh_values();
}

static void night_sw_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    ui_power_set_night(lv_obj_has_state(sw, LV_STATE_CHECKED));
    refresh_values();
}

static void open_tool_cb(lv_event_t *e)
{
    ui_menu_open_tool((const tool_t *)lv_event_get_user_data(e));
}

/* ------------------------------ Construccion ----------------------------- */

/* Fila: chip circular con el icono, titulo y (opcional) valor debajo. */
static lv_obj_t *card_create(const char *icon, uint32_t chip_color,
                             const char *title, bool with_value,
                             lv_event_cb_t cb, void *ud)
{
    lv_obj_t *card = lv_obj_create(s_list);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, CARD_W, CARD_H);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, CARD_H / 2, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(card, LV_OBJ_FLAG_EVENT_BUBBLE);   /* deja pasar los gestos */
    if (cb) {
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(card, cb, LV_EVENT_CLICKED, ud);
        lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD_PRESS), LV_STATE_PRESSED);
    }

    lv_obj_t *chip = lv_obj_create(card);
    lv_obj_remove_style_all(chip);
    lv_obj_set_size(chip, 36, 36);
    lv_obj_align(chip, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_set_style_bg_color(chip, lv_color_hex(chip_color), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(chip, LV_RADIUS_CIRCLE, 0);
    lv_obj_clear_flag(chip, LV_OBJ_FLAG_SCROLLABLE);

    /* El icono se queda con la fuente por defecto: los LV_SYMBOL viven en los
     * montserrat y no en UI_FONT_TEXT, que solo trae letras y acentos. */
    lv_obj_t *ic = lv_label_create(chip);
    lv_label_set_text(ic, icon);
    lv_obj_set_style_text_color(ic, lv_color_hex(UI_BG), 0);
    lv_obj_center(ic);

    lv_obj_t *t = lv_label_create(card);
    lv_obj_set_style_text_font(t, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(t, title);
    /* Con valor, el titulo sube para dejarle lugar debajo. */
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 52, with_value ? -9 : 0);

    return card;
}

/* Anade el label de valor a una fila creada con with_value. */
static lv_obj_t *card_value(lv_obj_t *card)
{
    lv_obj_t *v = lv_label_create(card);
    lv_obj_set_style_text_font(v, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(v, lv_color_hex(UI_MUTED), 0);
    lv_label_set_text(v, "");
    lv_obj_align(v, LV_ALIGN_LEFT_MID, 52, 10);
    return v;
}

static lv_obj_t *card_switch(lv_obj_t *card, bool on, lv_event_cb_t cb)
{
    lv_obj_t *sw = lv_switch_create(card);
    lv_obj_set_size(sw, 44, 24);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -10, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_OK), LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return sw;
}

static void header_create(const char *text)
{
    lv_obj_t *h = lv_label_create(s_list);
    lv_obj_set_style_text_font(h, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(h, lv_color_hex(UI_DIM), 0);
    lv_obj_set_style_pad_left(h, 18, 0);
    lv_obj_set_style_pad_top(h, 8, 0);
    lv_label_set_text(h, text);
}

static void ajustes_open(lv_obj_t *parent)
{
    s_list = lv_obj_create(parent);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, 240, 240);
    lv_obj_center(s_list);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_list, 8, 0);
    /* Relleno arriba y abajo para que la primera y la ultima fila puedan
     * quedar centradas, como en cualquier lista de reloj. */
    lv_obj_set_style_pad_top(s_list, LIST_PAD, 0);
    lv_obj_set_style_pad_bottom(s_list, LIST_PAD, 0);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_snap_y(s_list, LV_SCROLL_SNAP_CENTER);
    lv_obj_add_event_cb(s_list, list_scroll_cb, LV_EVENT_SCROLL, NULL);
    /* La lista ocupa toda la pantalla, asi que sin esto se quedaria con todos
     * los gestos y no habria forma de salir de Ajustes: el gesto de volver al
     * menu lo atiende ui_menu en la pantalla, que es el padre. */
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_EVENT_BUBBLE);

    header_create("Pantalla");

    lv_obj_t *c = card_create(LV_SYMBOL_EYE_OPEN, 0xF1C40F, "Brillo", true, page_brightness, NULL);
    s_val_bright = card_value(c);

    c = card_create(LV_SYMBOL_POWER, UI_INFO, "Apagar", true, page_sleep, NULL);
    s_val_sleep = card_value(c);

    c = card_create(LV_SYMBOL_LOOP, 0x1ABC9C, "Orientación", true, page_orientacion, NULL);
    s_val_rot = card_value(c);

    /* Fila con switch: el toggle vive en la fila, no abre subpagina. */
    c = card_create(LV_SYMBOL_REFRESH, UI_OK, "Al mover", false, NULL, NULL);
    s_motion_sw = card_switch(c, ui_power_get_motion_wake(), motion_sw_cb);

    c = card_create(LV_SYMBOL_SETTINGS, 0x9B59B6, "Sensibilidad", true, page_sens, NULL);
    s_val_sens = card_value(c);

    header_create("Modo noche");

    c = card_create(LV_SYMBOL_BELL, 0x34495E, "No molestar", false, NULL, NULL);
    s_night_sw = card_switch(c, ui_power_get_night(), night_sw_cb);

    c = card_create(LV_SYMBOL_PLAY, 0x34495E, "Empieza", true, page_night_start_cb, NULL);
    s_val_night = card_value(c);   /* muestra la franja completa */

    card_create(LV_SYMBOL_STOP, 0x34495E, "Termina", false, page_night_end_cb, NULL);

    header_create("Red");
    card_create(LV_SYMBOL_WIFI,     0x4AA8FF, "Wi-Fi", false, open_tool_cb, (void *)&tool_wifi);
    card_create(LV_SYMBOL_EYE_OPEN, 0x2ED9A3, "Redes", false, open_tool_cb, (void *)&tool_wifiscan);

    header_create("Equipo");
    card_create(LV_SYMBOL_LIST,  UI_TITLE, "Informacion", false, page_info, NULL);
    card_create(LV_SYMBOL_POWER, UI_ALERT, "Reiniciar",   false, page_reiniciar, NULL);

    refresh_values();

    /* Curvar ya en el primer dibujado, sin esperar a que el usuario desplace. */
    lv_obj_update_layout(s_list);
    lv_event_send(s_list, LV_EVENT_SCROLL, NULL);
}

static void ajustes_close(void)
{
    page_close();
    s_list = NULL;
    s_val_bright = s_val_sleep = s_val_sens = s_motion_sw = NULL;
    s_val_night = s_night_sw = s_val_rot = NULL;
    s_bright_arc_lbl = NULL;
    s_opt_apply = NULL;
}

const tool_t tool_ajustes = {
    .name = "Ajustes",
    .icon = LV_SYMBOL_SETTINGS,
    .accent = 0x95A5A6,
    .open = ajustes_open,
    .close = ajustes_close,
};
