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
 * Cuatro secciones, por lo que tiene el reloj (28-10-2026): Pantalla,
 * Movimiento (el IMU), Conexiones (WiFi, broker y el camino directo a la
 * lampara) y Sistema (memoria, version, reinicio). Lo que se mira en vivo
 * -el movimiento contra el umbral, el mapa de enlaces, la memoria- se dibuja
 * con anillos, como el resto del reloj, y se actualiza solo mientras esta
 * abierto.
 *
 * La tool Red no sale del menu principal: se abre desde aca (marcada hidden en
 * su definicion). El gesto de volver la devuelve a esta pantalla.
 */
#include "tool.h"
#include "mascota.h"
#include "ui_menu.h"
#include "ui_notify.h"
#include "ui_power.h"
#include "ui_rotacion.h"
#include "ui_theme.h"
#include "ha_service.h"
#include "rele_directo.h"
#include "wifi_manager.h"
#include "mqtt_hub.h"
#include "qmi8658.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_image_format.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_psram.h"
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
static lv_timer_t *s_list_timer;     /* los valores de la lista, al dia */
static lv_obj_t *s_page = NULL;      /* subpagina abierta (overlay) */
static lv_timer_t *s_page_timer;     /* la subpagina que se mueve sola */
static bool s_page_inhibe;           /* ...y que se mira sin tocar */
static lv_obj_t *s_val_bright = NULL;
static lv_obj_t *s_val_sleep = NULL;
static lv_obj_t *s_val_sens = NULL;
static lv_obj_t *s_motion_sw = NULL;
static lv_obj_t *s_val_night = NULL;
static lv_obj_t *s_val_rot = NULL;
static lv_obj_t *s_val_estado = NULL;
static lv_obj_t *s_val_red = NULL;
static lv_obj_t *s_val_mem = NULL;
static lv_obj_t *s_val_info = NULL;
static lv_obj_t *s_bright_arc_lbl = NULL;
static lv_obj_t *s_noche_horas = NULL;   /* los rodillos, para atenuarlos */
static lv_obj_t *s_val_masc = NULL;
static bool s_masc_viva;                  /* la subpagina de la mascota la armo */

/* ------------------------------ Utilidades ------------------------------- */

/* Solo si cambio: lo que se refresca cada segundo no tiene que redibujarse
 * cada segundo si dice lo mismo. */
static void label_poner(lv_obj_t *l, const char *txt)
{
    if (l && strcmp(lv_label_get_text(l), txt) != 0) lv_label_set_text(l, txt);
}

static void color_poner(lv_obj_t *o, lv_style_prop_t prop, lv_style_selector_t sel, uint32_t hex)
{
    if (!o) return;
    lv_color_t c = lv_color_hex(hex);
    lv_style_value_t v;
    if (lv_obj_get_local_style_prop(o, prop, &v, sel) == LV_STYLE_RES_FOUND &&
        v.color.full == c.full) return;
    v.color = c;
    lv_obj_set_local_style_prop(o, prop, v, sel);
}

/* "122 kB", y de mil para arriba "1,9 MB": coma decimal, y sin ",0". */
static void fmt_bytes(size_t bytes, char *out, int n)
{
    if (bytes < 1000 * 1024) {
        snprintf(out, n, "%u kB", (unsigned)(bytes / 1024));
        return;
    }
    unsigned d = (unsigned)(((uint64_t)bytes * 10 + 512 * 1024) / (1024 * 1024));
    if (d % 10) snprintf(out, n, "%u,%u MB", d / 10, d % 10);
    else        snprintf(out, n, "%u MB", d / 10);
}

static void fmt_sleep(int s, char *out, int n)
{
    if (s == 0)      snprintf(out, n, "Nunca");
    else if (s < 60) snprintf(out, n, "%d segundos", s);
    else             snprintf(out, n, "%d minuto%s", s / 60, (s / 60) == 1 ? "" : "s");
}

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

/* Hasta donde llega el reloj, de afuera hacia adentro. */
typedef enum { RED_SIN_WIFI, RED_BUSCANDO, RED_SIN_BROKER, RED_CONECTADO } red_t;

static red_t red_estado(void)
{
    if (mqtt_hub_connected()) return RED_CONECTADO;
    if (wifi_manager_is_connected()) return RED_SIN_BROKER;
    return wifi_manager_should_connect() ? RED_BUSCANDO : RED_SIN_WIFI;
}

/* ---------------------------- Textos de valor ---------------------------- */

static void refresh_values(void)
{
    char b[40];
    if (s_val_bright) { snprintf(b, sizeof(b), "%d %%", ui_power_get_brightness()); label_poner(s_val_bright, b); }
    if (s_val_sleep)  { fmt_sleep(ui_power_get_sleep_s(), b, sizeof(b)); label_poner(s_val_sleep, b); }
    if (s_val_sens)   label_poner(s_val_sens, ui_power_sens_name(ui_power_get_sensitivity()));
    /* "grados" y no "°": el valor va en montserrat 14, que no trae el signo. */
    if (s_val_rot) {
        int g = ui_rotacion_get();
        if (g) snprintf(b, sizeof(b), "%d grados", g);
        else   snprintf(b, sizeof(b), "Normal");
        label_poner(s_val_rot, b);
    }

    /* Sin despertar por movimiento, la sensibilidad no aplica. */
    color_poner(s_val_sens, LV_STYLE_TEXT_COLOR, 0,
                ui_power_get_motion_wake() ? UI_MUTED : UI_DIM);

    if (s_val_night) {
        if (ui_power_get_night()) {
            snprintf(b, sizeof(b), "%02d:00 - %02d:00",
                     ui_power_get_night_start(), ui_power_get_night_end());
        } else {
            snprintf(b, sizeof(b), "Apagado");
        }
        label_poner(s_val_night, b);
    }

    if (s_val_estado) {
        static const char *const TXT[] = { "Sin Wi-Fi", "Buscando Wi-Fi", "Sin broker", "Conectado" };
        red_t r = red_estado();
        label_poner(s_val_estado, TXT[r]);
        color_poner(s_val_estado, LV_STYLE_TEXT_COLOR, 0,
                    r == RED_CONECTADO || r == RED_SIN_WIFI ? UI_MUTED : UI_WARN);
    }
    if (s_val_red) {
        char ssid[WIFI_SSID_MAX + 1] = "";
        wifi_manager_get_ssid(ssid, sizeof(ssid));
        label_poner(s_val_red, wifi_manager_is_connected() ? ssid : "Desconectado");
    }
    if (s_val_mem) {
        fmt_bytes(heap_caps_get_free_size(MALLOC_CAP_INTERNAL), b, sizeof(b));
        strncat(b, " libres", sizeof(b) - strlen(b) - 1);
        label_poner(s_val_mem, b);
    }
    if (s_val_masc) label_poner(s_val_masc, mascota_piel_nombre(mascota_piel()));
}

static void list_timer_cb(lv_timer_t *t) { (void)t; refresh_values(); }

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

static void page_close(void)
{
    if (s_page_timer) { lv_timer_del(s_page_timer); s_page_timer = NULL; }
    if (s_page_inhibe) { ui_power_inhibit(false); s_page_inhibe = false; }
    if (s_masc_viva) { mascota_destruir(); s_masc_viva = false; }
    if (s_page) { lv_obj_del(s_page); s_page = NULL; }
    s_bright_arc_lbl = NULL;
    s_noche_horas = NULL;
    refresh_values();
}

static void page_back_cb(lv_event_t *e) { (void)e; page_close(); }

/* Una subpagina que se actualiza sola: el timer se va con ella (page_close).
 * 'inhibir' para las que se miran sin tocar -mover o girar el reloj no es
 * tocarlo, y la pantalla se apagaria en medio-. */
static void page_vivir(lv_timer_cb_t cb, uint32_t periodo_ms, bool inhibir)
{
    s_page_timer = lv_timer_create(cb, periodo_ms, NULL);
    s_page_inhibe = inhibir;
    if (inhibir) ui_power_inhibit(true);
}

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

/* Un anillo de medicion: arco de 270 grados abierto abajo, donde va el boton
 * de volver. Solo se mira; no se toca. */
static lv_obj_t *anillo(lv_obj_t *p, int radio, int ancho, uint32_t color, int maximo)
{
    lv_obj_t *a = lv_arc_create(p);
    lv_obj_set_size(a, 2 * radio, 2 * radio);
    lv_obj_center(a);
    lv_arc_set_rotation(a, 135);
    lv_arc_set_bg_angles(a, 0, 270);
    lv_arc_set_range(a, 0, maximo);
    lv_arc_set_value(a, 0);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, ancho, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, ancho, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(UI_LINE), LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_INDICATOR);
    return a;
}

/* Ubica un objeto sobre un circulo: 'grados' en el marco de la interfaz,
 * medidos en sentido horario desde arriba. */
static void polar(lv_obj_t *o, int radio, float grados)
{
    float a = grados * (float)M_PI / 180.0f;
    lv_obj_align(o, LV_ALIGN_CENTER, (lv_coord_t)lroundf(radio * sinf(a)),
                 (lv_coord_t)lroundf(-radio * cosf(a)));
}

static lv_obj_t *etiqueta(lv_obj_t *p, const lv_font_t *f, uint32_t color, const char *txt)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, txt);
    return l;
}

/* Un renglon de ancho fijo, con "..." si no cabe. Hace falta fijar tambien el
 * alto: con alto automatico LVGL parte el texto en dos lineas en vez de
 * cortarlo. */
static void una_linea(lv_obj_t *l, lv_coord_t ancho, const lv_font_t *f)
{
    lv_obj_set_size(l, ancho, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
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

static lv_obj_t *s_ori_burbuja, *s_ori_num, *s_ori_grado;
static lv_obj_t *s_ori_marca[4], *s_ori_punto[4];
static float s_ori_theta;          /* giro que necesita la interfaz, en grados */
static int64_t s_ori_t_us;
static float s_ori_sesgo, s_ori_suma, s_ori_min, s_ori_max;
static int s_ori_sesgo_n;
static int s_ori_marca_vista, s_ori_num_visto;
static lv_coord_t s_ori_bx, s_ori_by;

static lv_obj_t *ori_punto(lv_obj_t *p, float grados, int d, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, d, d);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    polar(o, ORI_R_ANILLO, grados);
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
        polar(m, ORI_R_MARCA, k * 90 - r0);
        lv_obj_t *l = lv_label_create(m);
        lv_obj_set_style_text_font(l, UI_FONT_TEXT, 0);    /* el signo de grado */
        lv_label_set_text_fmt(l, "%d°", k * 90);
        lv_obj_center(l);
        s_ori_marca[k] = m;
    }

    lv_obj_t *pista = etiqueta(p, &lv_font_montserrat_14, UI_DIM,
                               qmi8658_available() ? "gira el reloj" : "toca una marca");
    lv_obj_align(pista, LV_ALIGN_CENTER, 0, -44);

    s_ori_num = etiqueta(p, &lv_font_montserrat_48, UI_TEXT, "0");
    lv_obj_align(s_ori_num, LV_ALIGN_CENTER, -4, -4);

    s_ori_grado = etiqueta(p, UI_FONT_TEXT, UI_TEXT, "°");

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

    s_ori_t_us = esp_timer_get_time();
    page_vivir(ori_tick_cb, ORI_MUESTRA_MS, true);
}

/* --- Subpagina: modo noche -------------------------------------------------
 *
 * El switch y la franja juntos, con dos rodillos de horas: girar un rodillo es
 * como se elige una hora en un reloj, y dan la vuelta (de 23 a 00), como la
 * franja, que puede cruzar la medianoche. Antes eran dos listas de 24 filas,
 * una por punta. */

static char s_horas[24 * 3];

static void noche_atenuar(void)
{
    if (s_noche_horas) lv_obj_set_style_opa(s_noche_horas,
                                            ui_power_get_night() ? LV_OPA_COVER : LV_OPA_40, 0);
}

static void noche_sw_cb(lv_event_t *e)
{
    ui_power_set_night(lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
    noche_atenuar();
}

static void noche_hora_cb(lv_event_t *e)
{
    int h = (int)lv_roller_get_selected(lv_event_get_target(e));
    if (lv_event_get_user_data(e)) ui_power_set_night_range(h, ui_power_get_night_end());
    else                           ui_power_set_night_range(ui_power_get_night_start(), h);
}

static void noche_rodillo(lv_obj_t *cont, int dx, const char *nombre, int hora, bool inicio)
{
    lv_obj_t *l = etiqueta(cont, &lv_font_montserrat_14, UI_MUTED, nombre);
    lv_obj_align(l, LV_ALIGN_TOP_MID, dx, 0);

    lv_obj_t *r = lv_roller_create(cont);
    lv_roller_set_options(r, s_horas, LV_ROLLER_MODE_INFINITE);
    lv_roller_set_visible_row_count(r, 3);
    lv_obj_set_width(r, 70);
    lv_obj_set_style_text_font(r, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_line_space(r, 4, 0);
    lv_obj_set_style_text_color(r, lv_color_hex(UI_DIM), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(UI_CARD), LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_hex(UI_TEXT), LV_PART_SELECTED);
    lv_obj_set_style_radius(r, 12, LV_PART_SELECTED);
    lv_roller_set_selected(r, (uint16_t)hora, LV_ANIM_OFF);
    lv_obj_align(r, LV_ALIGN_TOP_MID, dx, 20);
    lv_obj_add_event_cb(r, noche_hora_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)inicio);
}

static void page_noche(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_create(NULL);

    if (!s_horas[0]) {
        char *w = s_horas;
        for (int h = 0; h < 24; h++) w += sprintf(w, h ? "\n%02d" : "%02d", h);
    }

    /* Arriba, el switch con su nombre, como una fila de la lista. */
    lv_obj_t *t = etiqueta(p, UI_FONT_TEXT, UI_TEXT, "Modo noche");
    lv_obj_align(t, LV_ALIGN_TOP_MID, -28, 34);
    lv_obj_t *sw = lv_switch_create(p);
    lv_obj_set_size(sw, 44, 24);
    lv_obj_align_to(sw, t, LV_ALIGN_OUT_RIGHT_MID, 12, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(UI_OK), LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (ui_power_get_night()) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, noche_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    s_noche_horas = lv_obj_create(p);
    lv_obj_remove_style_all(s_noche_horas);
    lv_obj_set_size(s_noche_horas, 200, 128);
    lv_obj_align(s_noche_horas, LV_ALIGN_TOP_MID, 0, 62);
    lv_obj_clear_flag(s_noche_horas, LV_OBJ_FLAG_SCROLLABLE);

    noche_rodillo(s_noche_horas, -44, "Empieza", ui_power_get_night_start(), true);
    noche_rodillo(s_noche_horas,  44, "Termina", ui_power_get_night_end(), false);
    lv_obj_t *a = etiqueta(s_noche_horas, &lv_font_montserrat_14, UI_DIM, LV_SYMBOL_RIGHT);
    lv_obj_align(a, LV_ALIGN_TOP_MID, 0, 66);

    noche_atenuar();
}

/* --- Subpagina: sensibilidad, probandola -----------------------------------
 *
 * Elegir "Media" a ciegas no dice nada. Aca el detector de ui_power corre en
 * vivo -la misma cuenta que despierta la pantalla apagada- y el anillo marca
 * cuanto se mueve el reloj contra el umbral de la sensibilidad elegida: el
 * umbral es la marca de arriba. Se golpea el escritorio, se ve si alcanza, y
 * se cambia ahi mismo. */

#define MOV_R        110
#define MOV_ESCALA   200     /* el anillo va hasta 2 umbrales: el umbral queda arriba */
#define MOV_MUESTRA_MS 100   /* como ui_power: la aceleracion se compara entre muestras */
#define MOV_AVISO_MS   900   /* cuanto sigue diciendo "despierta" */

static ui_power_mov_t s_mov;
static lv_obj_t *s_mov_arco, *s_mov_estado;
static lv_obj_t *s_mov_sens[UI_POWER_SENS_COUNT];
static float s_mov_visto;
static uint32_t s_mov_hasta;
static int s_mov_estado_visto;

static void mov_pintar_sens(void)
{
    int sel = (int)ui_power_get_sensitivity();
    for (int i = 0; i < UI_POWER_SENS_COUNT; i++) {
        lv_obj_set_style_bg_color(s_mov_sens[i], lv_color_hex(i == sel ? UI_ACCENT : UI_CARD), 0);
    }
}

static void mov_sens_cb(lv_event_t *e)
{
    ui_power_set_sensitivity((ui_power_sens_t)(intptr_t)lv_event_get_user_data(e));
    mov_pintar_sens();
}

static void mov_tick_cb(lv_timer_t *t)
{
    (void)t;
    float n = ui_power_mov_nivel(&s_mov, ui_power_get_sensitivity());
    /* Sube de golpe y baja de a poco: un golpe al escritorio dura una muestra,
     * y sin esto ni se alcanzaria a ver. */
    s_mov_visto = n > s_mov_visto ? n : s_mov_visto * 0.8f;
    float v = s_mov_visto * 100.0f;
    lv_arc_set_value(s_mov_arco, (int16_t)(v > MOV_ESCALA ? MOV_ESCALA : v));

    uint32_t ahora = lv_tick_get();
    if (n > 1.0f) s_mov_hasta = ahora + MOV_AVISO_MS;
    int despierta = (int32_t)(s_mov_hasta - ahora) > 0;
    if (despierta == s_mov_estado_visto) return;
    s_mov_estado_visto = despierta;
    lv_label_set_text(s_mov_estado, despierta ? "Despierta" : "Quieto");
    lv_obj_set_style_text_color(s_mov_estado, lv_color_hex(despierta ? UI_OK : UI_MUTED), 0);
    lv_obj_set_style_arc_color(s_mov_arco, lv_color_hex(despierta ? UI_OK : UI_ACCENT),
                               LV_PART_INDICATOR);
}

static void page_sens(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_create(NULL);

    s_mov_arco = anillo(p, MOV_R, 10, UI_ACCENT, MOV_ESCALA);

    /* El umbral: una raya que cruza el anillo arriba. */
    lv_obj_t *raya = lv_obj_create(p);
    lv_obj_remove_style_all(raya);
    lv_obj_set_size(raya, 4, 18);
    lv_obj_set_style_radius(raya, 2, 0);
    lv_obj_set_style_bg_color(raya, lv_color_hex(UI_TEXT), 0);
    lv_obj_set_style_bg_opa(raya, LV_OPA_COVER, 0);
    lv_obj_clear_flag(raya, LV_OBJ_FLAG_CLICKABLE);
    polar(raya, MOV_R - 5, 0);

    const char *pista;
    uint32_t pista_color = UI_DIM;
    if (!qmi8658_available())              { pista = "sin sensor";              pista_color = UI_WARN; }
    else if (!ui_power_get_motion_wake())  { pista = "al mover: apagado";       pista_color = UI_WARN; }
    else                                     pista = "mueve el reloj";
    lv_obj_t *l = etiqueta(p, &lv_font_montserrat_14, pista_color, pista);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -48);

    s_mov_estado = etiqueta(p, UI_FONT_TEXT, UI_MUTED, "Quieto");
    lv_obj_align(s_mov_estado, LV_ALIGN_CENTER, 0, -18);

    for (int i = 0; i < UI_POWER_SENS_COUNT; i++) {
        lv_obj_t *b = lv_btn_create(p);
        lv_obj_set_size(b, 54, 32);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_align(b, LV_ALIGN_CENTER, (i - 1) * 58, 22);
        lv_obj_add_event_cb(b, mov_sens_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *bl = etiqueta(b, &lv_font_montserrat_14, UI_TEXT,
                                ui_power_sens_name((ui_power_sens_t)i));
        lv_obj_center(bl);
        s_mov_sens[i] = b;
    }
    mov_pintar_sens();

    ui_power_mov_reset(&s_mov);
    s_mov_visto = 0;
    s_mov_hasta = lv_tick_get();
    s_mov_estado_visto = 0;
    page_vivir(mov_tick_cb, MOV_MUESTRA_MS, true);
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

/* --- Subpagina: estado de las conexiones (un mapa) -------------------------
 *
 * La pregunta que importa cuando algo no anda es DONDE se corto, y eso es un
 * dibujo, no una lista: el reloj y la lampara a los lados del router, el
 * servidor (el broker) arriba, y por debajo, rodeando al router, el camino
 * directo por ESP-NOW. Cada enlace va del color de su estado:
 *
 *   verde  anda          rojo  se corto
 *   ambar  conectando    gris  no se sabe (lo que esta detras de un corte)
 *
 * La lampara llega por dos lados, y el mapa lo muestra: con el router caido
 * el arco de abajo sigue verde. Se toca un nodo y abajo dice su detalle. */

#define MAPA_Y      (-22)   /* fila del reloj, el router y la lampara */
#define MAPA_DX       60    /* del router a cada lado; tambien el radio del arco */
#define MAPA_S_Y    (-80)   /* el servidor */
#define MAPA_NODO     32

enum { N_RELOJ, N_ROUTER, N_SERVIDOR, N_LAMPARA, N_COUNT };

static lv_obj_t *s_mapa_nodo[N_COUNT];
static lv_obj_t *s_mapa_wifi, *s_mapa_broker, *s_mapa_lwifi, *s_mapa_directo;
static lv_obj_t *s_mapa_icono_l, *s_mapa_det;
static int s_mapa_sel;
/* lv_line guarda el puntero: los puntos tienen que sobrevivir a la funcion. */
static lv_point_t s_mapa_pts[3][2];

static void mapa_pintar(void)
{
    bool wifi = wifi_manager_is_connected();
    bool broker = mqtt_hub_connected();
    ha_luz_state_t luz;
    ha_luz_get(HA_LUZ_LAMPARA, &luz);
    rele_directo_resumen_t d;
    rele_directo_resumen(&d);

    color_poner(s_mapa_wifi, LV_STYLE_LINE_COLOR, 0,
                wifi ? UI_OK : wifi_manager_should_connect() ? UI_WARN : UI_ALERT);
    color_poner(s_mapa_broker, LV_STYLE_LINE_COLOR, 0,
                broker ? UI_OK : wifi ? UI_ALERT : UI_DIM);
    /* Si la lampara esta en el WiFi se sabe por el broker: sin el, gris. */
    color_poner(s_mapa_lwifi, LV_STYLE_LINE_COLOR, 0,
                !broker ? UI_DIM : luz.online ? UI_OK : UI_ALERT);
    color_poner(s_mapa_directo, LV_STYLE_ARC_COLOR, LV_PART_MAIN,
                !d.hay_clave ? UI_DIM : d.vivo ? UI_OK : UI_ALERT);

    /* La lampara, del color de su luz si esta prendida y el dato es de fiar. */
    bool prendida = luz.on && ha_luz_alcanzable(HA_LUZ_LAMPARA);
    color_poner(s_mapa_nodo[N_LAMPARA], LV_STYLE_BG_COLOR, 0,
                prendida ? ui_color_luz(HA_LUZ_LAMPARA, &luz) : UI_CARD);
    color_poner(s_mapa_icono_l, LV_STYLE_TEXT_COLOR, 0, prendida ? UI_BG : UI_MUTED);

    /* El detalle cabe en una linea de 200 px (~22 letras): el nodo elegido ya
     * dice de que se habla. */
    char b[40];
    const char *txt = b;
    wifi_ap_record_t ap;
    switch (s_mapa_sel) {
    case N_RELOJ: {
        esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        esp_netif_ip_info_t ip;
        if (nif && esp_netif_get_ip_info(nif, &ip) == ESP_OK && ip.ip.addr) {
            snprintf(b, sizeof(b), "IP " IPSTR, IP2STR(&ip.ip));
        } else {
            txt = "Sin IP";
        }
        break;
    }
    case N_ROUTER:
        if (wifi && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            snprintf(b, sizeof(b), "%d dBm, %s", ap.rssi, calidad_senal(ap.rssi));
        } else {
            txt = wifi_manager_should_connect() ? "Buscando el Wi-Fi" : "Wi-Fi apagado";
        }
        break;
    case N_SERVIDOR:
        txt = broker ? "Broker conectado" : "Broker sin conexión";
        break;
    case N_LAMPARA:
        if (!d.hay_clave) txt = "Sin camino directo";
        else if (d.vivo)  snprintf(b, sizeof(b), "Directo: %d dBm", d.rssi);
        else              txt = "Directo: no contesta";
        break;
    default:
        if (!wifi)            txt = wifi_manager_should_connect() ? "Buscando el Wi-Fi" : "Sin Wi-Fi";
        else if (!broker)     txt = "El broker no contesta";
        else if (!luz.online) txt = d.vivo ? "Lámpara: solo directo" : "La lámpara no contesta";
        else if (d.hay_clave && !d.vivo) txt = "En línea, sin directo";
        else                  txt = "Todo en línea";
        break;
    }
    label_poner(s_mapa_det, txt);
}

static void mapa_tick_cb(lv_timer_t *t) { (void)t; mapa_pintar(); }

static void mapa_elegir(int n)
{
    s_mapa_sel = n;
    for (int i = 0; i < N_COUNT; i++) {
        lv_obj_set_style_outline_width(s_mapa_nodo[i], i == n ? 2 : 0, 0);
    }
    mapa_pintar();
}

/* Tocar el elegido otra vez vuelve al resumen. */
static void mapa_toque_cb(lv_event_t *e)
{
    int n = (int)(intptr_t)lv_event_get_user_data(e);
    mapa_elegir(s_mapa_sel == n ? -1 : n);
}

static lv_obj_t *mapa_linea(lv_obj_t *p, int i, int x1, int y1, int x2, int y2)
{
    /* En coordenadas de la pagina: la linea queda en (0,0) y los puntos van
     * respecto del centro de la pantalla. */
    s_mapa_pts[i][0] = (lv_point_t){ 120 + x1, 120 + y1 };
    s_mapa_pts[i][1] = (lv_point_t){ 120 + x2, 120 + y2 };
    lv_obj_t *l = lv_line_create(p);
    lv_line_set_points(l, s_mapa_pts[i], 2);
    lv_obj_set_style_line_width(l, 4, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(UI_DIM), 0);
    return l;
}

static lv_obj_t *mapa_nodo(lv_obj_t *p, int id, int dx, int dy, const char *icono)
{
    lv_obj_t *n = lv_obj_create(p);
    lv_obj_remove_style_all(n);
    lv_obj_set_size(n, MAPA_NODO, MAPA_NODO);
    lv_obj_align(n, LV_ALIGN_CENTER, dx, dy);
    lv_obj_set_style_radius(n, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(n, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(n, LV_OPA_COVER, 0);
    /* La seleccion es un contorno separado del nodo, como un anillo. */
    lv_obj_set_style_outline_color(n, lv_color_hex(UI_TEXT), 0);
    lv_obj_set_style_outline_pad(n, 3, 0);
    lv_obj_clear_flag(n, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(n, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(n, 10);
    lv_obj_add_event_cb(n, mapa_toque_cb, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    s_mapa_nodo[id] = n;
    if (!icono) return n;

    lv_obj_t *ic = lv_label_create(n);
    lv_label_set_text(ic, icono);
    lv_obj_set_style_text_color(ic, lv_color_hex(UI_TEXT), 0);
    lv_obj_center(ic);
    return ic;
}

static void page_mapa(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_create(NULL);

    /* Primero los enlaces, para que los nodos queden encima de las puntas. */
    s_mapa_directo = lv_arc_create(p);
    lv_obj_set_size(s_mapa_directo, 2 * MAPA_DX, 2 * MAPA_DX);
    lv_obj_align(s_mapa_directo, LV_ALIGN_CENTER, 0, MAPA_Y);
    lv_arc_set_rotation(s_mapa_directo, 0);
    lv_arc_set_bg_angles(s_mapa_directo, 0, 180);     /* la mitad de abajo */
    lv_obj_remove_style(s_mapa_directo, NULL, LV_PART_KNOB);
    lv_obj_remove_style(s_mapa_directo, NULL, LV_PART_INDICATOR);
    lv_obj_clear_flag(s_mapa_directo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(s_mapa_directo, 4, LV_PART_MAIN);

    s_mapa_wifi   = mapa_linea(p, 0, -MAPA_DX, MAPA_Y, 0, MAPA_Y);
    s_mapa_lwifi  = mapa_linea(p, 1, 0, MAPA_Y, MAPA_DX, MAPA_Y);
    s_mapa_broker = mapa_linea(p, 2, 0, MAPA_Y, 0, MAPA_S_Y);

    /* El reloj es un anillo hueco: es lo que es. */
    lv_obj_t *reloj = mapa_nodo(p, N_RELOJ, -MAPA_DX, MAPA_Y, NULL);
    lv_obj_set_style_bg_color(reloj, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_border_width(reloj, 3, 0);
    lv_obj_set_style_border_color(reloj, lv_color_hex(UI_ACCENT), 0);
    lv_obj_t *punto = lv_obj_create(reloj);
    lv_obj_remove_style_all(punto);
    lv_obj_set_size(punto, 10, 10);
    lv_obj_center(punto);
    lv_obj_set_style_radius(punto, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(punto, lv_color_hex(UI_ACCENT), 0);
    lv_obj_set_style_bg_opa(punto, LV_OPA_COVER, 0);
    lv_obj_clear_flag(punto, LV_OBJ_FLAG_CLICKABLE);

    mapa_nodo(p, N_ROUTER, 0, MAPA_Y, LV_SYMBOL_WIFI);
    mapa_nodo(p, N_SERVIDOR, 0, MAPA_S_Y, LV_SYMBOL_DRIVE);
    s_mapa_icono_l = mapa_nodo(p, N_LAMPARA, MAPA_DX, MAPA_Y, LV_SYMBOL_POWER);

    /* Nombre solo a los de los lados: el router y el servidor tienen el icono
     * de siempre, y arriba no hay ancho para un nombre al costado. */
    lv_obj_t *l = etiqueta(p, UI_FONT_TEXT, UI_MUTED, "Reloj");
    lv_obj_align(l, LV_ALIGN_CENTER, -MAPA_DX, MAPA_Y - 30);
    l = etiqueta(p, UI_FONT_TEXT, UI_MUTED, "Lámpara");
    lv_obj_align(l, LV_ALIGN_CENTER, MAPA_DX, MAPA_Y - 30);

    s_mapa_det = etiqueta(p, UI_FONT_TEXT, UI_TEXT, "");
    una_linea(s_mapa_det, 200, UI_FONT_TEXT);
    lv_obj_set_style_text_align(s_mapa_det, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_mapa_det, LV_ALIGN_CENTER, 0, 56);

    mapa_elegir(-1);
    page_vivir(mapa_tick_cb, 1000, false);
}

/* --- Subpagina: memoria (tres anillos) --------------------------------------
 *
 * De afuera hacia adentro: la RAM interna, que es la que escasea (el WiFi, las
 * tareas y LVGL viven ahi); la PSRAM, los 2 MB del chip; y el firmware contra
 * su ranura OTA. Cada anillo se llena con lo USADO; el centro dice lo que
 * queda del elegido, y tocarlo pasa al siguiente. */

enum { M_INTERNA, M_PSRAM, M_FIRMWARE, M_COUNT };

static const struct { const char *nombre; uint32_t color; int radio; } MEM[M_COUNT] = {
    { "RAM libre",   UI_ACCENT, 112 },
    { "PSRAM libre", 0x1ABC9C,   96 },
    { "Firmware",    0x9B59B6,   80 },
};

static lv_obj_t *s_mem_arco[M_COUNT], *s_mem_nombre, *s_mem_valor, *s_mem_sub;
static lv_obj_t *s_mem_punto[M_COUNT];
static int s_mem_sel;
static uint32_t s_fw_bytes, s_fw_ranura;   /* la imagen no cambia: se mide una vez */

static void firmware_medir(void)
{
    if (s_fw_ranura) return;
    const esp_partition_t *run = esp_ota_get_running_partition();
    if (!run) return;
    /* Solo lee los encabezados de los segmentos, sin calcular el hash. */
    esp_partition_pos_t pos = { .offset = run->address, .size = run->size };
    static esp_image_metadata_t md;
    if (esp_image_get_metadata(&pos, &md) == ESP_OK) s_fw_bytes = md.image_len;
    s_fw_ranura = run->size;
}

/* Usado en milesimas, y los textos del centro ('valor' y 'sub', de n cada uno). */
static int mem_dato(int i, char *valor, char *sub, int n)
{
    size_t libre = 0, total = 0;
    switch (i) {
    case M_INTERNA:
        libre = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        total = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
        fmt_bytes(libre, valor, n);
        snprintf(sub, n, "mín %u kB",
                 (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
        break;
    case M_PSRAM:
#if CONFIG_SPIRAM
        if (esp_psram_is_initialized()) {
            char t[16];
            libre = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
            fmt_bytes(libre, valor, n);
            fmt_bytes(total, t, sizeof(t));
            snprintf(sub, n, "de %s", t);
            break;
        }
#endif
        snprintf(valor, n, "--");
        snprintf(sub, n, "no arrancó");
        break;
    default: {
        char t[16];
        libre = s_fw_ranura - s_fw_bytes;   /* para el anillo: usado = imagen */
        total = s_fw_ranura;
        fmt_bytes(s_fw_bytes, valor, n);
        fmt_bytes(s_fw_ranura, t, sizeof(t));
        snprintf(sub, n, "de %s", t);
        break;
    }
    }
    return total ? (int)((uint64_t)(total - libre) * 1000 / total) : 0;
}

static void mem_pintar(void)
{
    char v[24], s[24];
    for (int i = 0; i < M_COUNT; i++) {
        lv_arc_set_value(s_mem_arco[i], (int16_t)mem_dato(i, v, s, sizeof(v)));
        if (i == s_mem_sel) {
            label_poner(s_mem_valor, v);
            label_poner(s_mem_sub, s);
        }
    }
}

static void mem_elegir(int i)
{
    s_mem_sel = i;
    for (int k = 0; k < M_COUNT; k++) {
        lv_obj_set_style_opa(s_mem_arco[k], k == i ? LV_OPA_COVER : LV_OPA_40, 0);
        lv_obj_set_style_bg_color(s_mem_punto[k], lv_color_hex(k == i ? MEM[k].color : UI_LINE), 0);
    }
    lv_label_set_text(s_mem_nombre, MEM[i].nombre);
    lv_obj_set_style_text_color(s_mem_nombre, lv_color_hex(MEM[i].color), 0);
    mem_pintar();
}

static void mem_toque_cb(lv_event_t *e) { (void)e; mem_elegir((s_mem_sel + 1) % M_COUNT); }

static void mem_tick_cb(lv_timer_t *t) { (void)t; mem_pintar(); }

static void page_memoria(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_create(NULL);
    firmware_medir();

    for (int i = 0; i < M_COUNT; i++) s_mem_arco[i] = anillo(p, MEM[i].radio, 10, MEM[i].color, 1000);

    /* Todo el centro es el boton de pasar al siguiente anillo. */
    lv_obj_t *centro = lv_obj_create(p);
    lv_obj_remove_style_all(centro);
    lv_obj_set_size(centro, 130, 130);
    lv_obj_center(centro);
    lv_obj_clear_flag(centro, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(centro, mem_toque_cb, LV_EVENT_CLICKED, NULL);

    s_mem_nombre = etiqueta(centro, UI_FONT_TEXT, UI_TEXT, "");
    lv_obj_align(s_mem_nombre, LV_ALIGN_CENTER, 0, -34);
    s_mem_valor = etiqueta(centro, &lv_font_montserrat_28, UI_TEXT, "");
    lv_obj_align(s_mem_valor, LV_ALIGN_CENTER, 0, -6);
    s_mem_sub = etiqueta(centro, UI_FONT_TEXT, UI_MUTED, "");
    lv_obj_align(s_mem_sub, LV_ALIGN_CENTER, 0, 22);

    /* Tres puntos: cual de los tres anillos se esta leyendo. */
    for (int i = 0; i < M_COUNT; i++) {
        lv_obj_t *d = lv_obj_create(centro);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 6, 6);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(d, LV_ALIGN_CENTER, (i - 1) * 12, 46);
        s_mem_punto[i] = d;
    }

    /* Al cambiar de texto, el label vuelve a centrarse solo (alineado). */
    mem_elegir(M_INTERNA);
    page_vivir(mem_tick_cb, 1000, false);
}

/* --- Subpagina: elegir la mascota -----------------------------------------
 *
 * La mascota de verdad, viva -parpadea, mira, reacciona si se mueve el reloj-
 * y flechas a los costados para pasar a la siguiente. Lo que se ve es lo que
 * queda: no hay "elegir", se guarda al cambiar. Como en el reposo, que no esta
 * a la vista mientras se mira Ajustes, asi que la mascota es una sola. */

static lv_obj_t *s_masc_nombre, *s_masc_vacia, *s_masc_flecha[2];

static void masc_mostrar(void)
{
    int p = mascota_piel();
    if (s_masc_viva) { mascota_destruir(); s_masc_viva = false; }
    if (p) {
        mascota_crear(s_page, -12);
        s_masc_viva = true;
        /* La caja de la mascota es casi tan ancha como la pantalla: las
         * flechas van encima (la caja no toma toques, pero se dibuja). */
        lv_obj_move_foreground(s_masc_flecha[0]);
        lv_obj_move_foreground(s_masc_flecha[1]);
    }
    if (p) lv_obj_add_flag(s_masc_vacia, LV_OBJ_FLAG_HIDDEN);
    else   lv_obj_clear_flag(s_masc_vacia, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_masc_nombre, mascota_piel_nombre(p));
}

static void masc_flecha_cb(lv_event_t *e)
{
    int n = mascota_pieles() + 1;   /* con "Apagada" */
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    mascota_set_piel((mascota_piel() + d + n) % n);
    masc_mostrar();
}

static lv_obj_t *masc_flecha(lv_obj_t *p, int lado)
{
    lv_obj_t *b = lv_btn_create(p);
    lv_obj_set_size(b, 36, 36);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(UI_BTN), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(UI_BTN_PRESS), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_align(b, LV_ALIGN_CENTER, lado * 100, -12);
    lv_obj_add_event_cb(b, masc_flecha_cb, LV_EVENT_CLICKED, (void *)(intptr_t)lado);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, lado < 0 ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT);
    lv_obj_center(l);
    return b;
}

static void page_mascota(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_create(NULL);

    s_masc_vacia = etiqueta(p, UI_FONT_TEXT, UI_DIM, "el reposo con\nla hora grande");
    lv_obj_set_style_text_align(s_masc_vacia, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_masc_vacia, LV_ALIGN_CENTER, 0, -14);

    s_masc_nombre = etiqueta(p, UI_FONT_TEXT, UI_TEXT, "");
    lv_obj_align(s_masc_nombre, LV_ALIGN_CENTER, 0, 62);

    s_masc_flecha[0] = masc_flecha(p, -1);
    s_masc_flecha[1] = masc_flecha(p, 1);
    masc_mostrar();
}

/* --- Subpagina: datos del equipo ----------------------------------------- */

static void info_linea(lv_obj_t *list, const char *nombre, const char *valor)
{
    lv_obj_t *fila = lv_obj_create(list);
    lv_obj_remove_style_all(fila);
    lv_obj_set_size(fila, LV_PCT(100), 26);
    lv_obj_clear_flag(fila, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *l = etiqueta(fila, UI_FONT_TEXT, UI_MUTED, nombre);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *v = etiqueta(fila, UI_FONT_TEXT, UI_TEXT, valor);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
}

/* Por que arranco esta vez, en palabras. Si dice "se colgó" o "falla" sin que
 * nadie lo haya reiniciado, algo anda mal: el rescate de arranque (main.c)
 * vuelve a la imagen anterior a la tercera seguida. */
static const char *motivo_inicio(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  return "al enchufar";
    case ESP_RST_SW:       return "a pedido";
    case ESP_RST_PANIC:    return "falla";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return "se colgó";
    case ESP_RST_BROWNOUT: return "baja tensión";
    case ESP_RST_USB:      return "por USB";
    case ESP_RST_EXT:      return "botón";
    default:               return "otro";
    }
}

static void page_info(lv_event_t *e)
{
    (void)e;
    lv_obj_t *p = page_create("Información");

    /* 192 de ancho: a esa altura el circulo deja ~208, y "Versión" con un
     * "abc1234-dirty" al lado no cabia en los 172 de antes. */
    lv_obj_t *list = lv_obj_create(p);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 192, 118);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 60);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    char buf[48];

    const esp_app_desc_t *app = esp_app_get_description();
    info_linea(list, "Versión", app ? app->version : "?");

    const esp_partition_t *run = esp_ota_get_running_partition();
    info_linea(list, "Ranura", run ? run->label : "?");

    long long min = esp_timer_get_time() / 60000000LL;
    if (min >= 1440)    snprintf(buf, sizeof(buf), "%lld d", min / 1440);
    else if (min >= 60) snprintf(buf, sizeof(buf), "%lld h", min / 60);
    else                snprintf(buf, sizeof(buf), "%lld min", min);
    info_linea(list, "Encendido", buf);

    info_linea(list, "Arrancó", motivo_inicio());

    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (nif && esp_netif_get_ip_info(nif, &ip) == ESP_OK && ip.ip.addr) {
        snprintf(buf, sizeof(buf), IPSTR, IP2STR(&ip.ip));
    } else {
        snprintf(buf, sizeof(buf), "sin red");
    }
    info_linea(list, "IP", buf);

    esp_chip_info_t chip;
    esp_chip_info(&chip);
    snprintf(buf, sizeof(buf), "S3 rev %d.%d", chip.revision / 100, chip.revision % 100);
    info_linea(list, "Chip", buf);

    info_linea(list, "ESP-IDF", app ? app->idf_ver : "?");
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

    lv_obj_t *t = etiqueta(p, UI_FONT_TEXT, UI_TEXT, "Reiniciar el reloj?");
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -48);

    lv_obj_t *sub = etiqueta(p, &lv_font_montserrat_14, UI_MUTED, "Las luces siguen andando");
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
    /* Que un valor largo (un SSID) no se meta debajo del borde. */
    una_linea(v, CARD_W - 52 - 22, &lv_font_montserrat_14);
    lv_obj_align(v, LV_ALIGN_LEFT_MID, 52, 10);
    return v;
}

static lv_obj_t *card_switch(lv_obj_t *card, bool on, lv_event_cb_t cb)
{
    /* 40 de ancho y pegado al borde: con 44, "Al mover" lo tocaba (visto en
     * GET /captura). */
    lv_obj_t *sw = lv_switch_create(card);
    lv_obj_set_size(sw, 40, 22);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -8, 0);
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

    c = card_create(LV_SYMBOL_BELL, 0x6C7BD8, "Modo noche", true, page_noche, NULL);
    s_val_night = card_value(c);

    c = card_create(LV_SYMBOL_IMAGE, 0x9DBE7C, "Mascota", true, page_mascota, NULL);
    s_val_masc = card_value(c);

    header_create("Movimiento");

    /* Fila con switch: el toggle vive en la fila, no abre subpagina. */
    c = card_create(LV_SYMBOL_REFRESH, UI_OK, "Al mover", false, NULL, NULL);
    s_motion_sw = card_switch(c, ui_power_get_motion_wake(), motion_sw_cb);

    c = card_create(LV_SYMBOL_SETTINGS, 0x9B59B6, "Sensibilidad", true, page_sens, NULL);
    s_val_sens = card_value(c);

    header_create("Conexiones");

    c = card_create(LV_SYMBOL_SHUFFLE, 0x2ED9A3, "Estado", true, page_mapa, NULL);
    s_val_estado = card_value(c);

    c = card_create(LV_SYMBOL_WIFI, 0x4AA8FF, "Wi-Fi", true, open_tool_cb, (void *)&tool_wifi);
    s_val_red = card_value(c);

    card_create(LV_SYMBOL_EYE_OPEN, 0x4AA8FF, "Redes", false, open_tool_cb, (void *)&tool_wifiscan);

    header_create("Sistema");

    c = card_create(LV_SYMBOL_SD_CARD, 0x1ABC9C, "Memoria", true, page_memoria, NULL);
    s_val_mem = card_value(c);

    c = card_create(LV_SYMBOL_LIST, UI_TITLE, "Información", true, page_info, NULL);
    s_val_info = card_value(c);
    const esp_app_desc_t *app = esp_app_get_description();
    lv_label_set_text(s_val_info, app ? app->version : "");

    card_create(LV_SYMBOL_POWER, UI_ALERT, "Reiniciar", false, page_reiniciar, NULL);

    refresh_values();
    s_list_timer = lv_timer_create(list_timer_cb, 1000, NULL);

    /* Curvar ya en el primer dibujado, sin esperar a que el usuario desplace. */
    lv_obj_update_layout(s_list);
    lv_event_send(s_list, LV_EVENT_SCROLL, NULL);
}

static void ajustes_close(void)
{
    if (s_list_timer) { lv_timer_del(s_list_timer); s_list_timer = NULL; }
    page_close();
    s_list = NULL;
    s_val_bright = s_val_sleep = s_val_sens = s_motion_sw = NULL;
    s_val_night = s_val_rot = NULL;
    s_val_estado = s_val_red = s_val_mem = s_val_info = s_val_masc = NULL;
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
