/*
 * ui_home.c — Pantalla de reposo. Ver ui_home.h.
 */
#include "ui_home.h"

#include <stdio.h>
#include <time.h>

#include "lvgl.h"

#include "ui_theme.h"
#include "ha_service.h"
#include "wifi_manager.h"
#include "mqtt_hub.h"
#include "ui_notify.h"

static lv_obj_t *s_scr;          /* capa completa; NULL = oculta */
static lv_obj_t *s_hora, *s_fecha, *s_resumen, *s_icono_wifi;
static lv_obj_t *s_anillo[HA_LUZ_COUNT];
static lv_obj_t *s_pista;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;

static void tocar_cb(lv_event_t *e)
{
    (void)e;
    ui_home_hide();
}

/* Mantener apretada la pantalla de reposo apaga todas las luces.
 *
 * Es el gesto de la noche: hasta ahora eran cuatro toques -despertar, menu,
 * Luces, y una por una- para lo que mas se hace al final del dia. Mantener
 * apretado no se dispara por accidente (LVGL pide ~400 ms) y no pide
 * confirmacion a proposito: apagar una luz de mas se deshace con un toque, y
 * un dialogo para eso seria mas caro que el error.
 *
 * Va DIRECTO a cada luz por MQTT y no por la escena "buenas noches" de HA: los
 * puentes son autonomos, asi que esto sigue funcionando con HA caido, que es
 * justo cuando uno no quiere pelear con el reloj.
 */
static void apagar_todo_cb(lv_event_t *e)
{
    (void)e;

    if (!mqtt_hub_connected()) {
        ui_notify_push("Casa", NOTIFY_WARNING, "Sin conexion MQTT");
        return;
    }

    int apagadas = 0;
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        ha_luz_state_t st;
        if (ha_luz_get((ha_luz_t)i, &st) && st.online && st.on) {
            ha_luz_set_on((ha_luz_t)i, false);
            apagadas++;
        }
    }

    if (apagadas > 0) {
        ui_notify_push("Casa", NOTIFY_SUCCESS,
                       apagadas == 1 ? "Luz apagada" : "Luces apagadas");
    } else {
        ui_notify_push("Casa", NOTIFY_INFO, "Ya estaba todo apagado");
    }
}

/* --- El anillo del borde ---------------------------------------------------
 *
 * La pantalla es redonda y el canto no hacia nada: toda la composicion estaba
 * armada como si fuera un rectangulo chico. Cada luz tiene ahi su arco —tenue
 * si esta apagada, de su color si esta encendida— asi el reloj contesta "que
 * quedo prendido" desde el otro lado del escritorio, sin tocarlo y sin leer.
 *
 * Los tres arcos van separados por huecos, con uno centrado arriba: pegados
 * parecen el borde de la pantalla y no tres cosas distintas. En LVGL el cero
 * esta a las 3 y los angulos crecen en el sentido del reloj; un tramo que
 * cruza el 0 se escribe con el principio mayor que el final (276 -> 24).
 */
static const struct { uint16_t desde, hasta; } ARCOS[HA_LUZ_COUNT] = {
    [HA_LUZ_AMPOLLETA] = { 276,  24 },   /* arriba a la derecha */
    [HA_LUZ_PIEZA]     = {  36, 144 },   /* abajo                */
    [HA_LUZ_TIRA]      = { 156, 264 },   /* arriba a la izquierda*/
};

/* Color de una luz encendida: las de color muestran el suyo real, las demas
 * uno fijo que las distingue entre si de un vistazo. */
static uint32_t color_encendida(ha_luz_t luz, const ha_luz_state_t *st)
{
    if (st->modo_color)
        return ((uint32_t)st->r << 16) | ((uint32_t)st->g << 8) | st->b;
    return (luz == HA_LUZ_AMPOLLETA) ? 0xFF9632   /* calido, como la ampolleta */
                                     : 0xBFE0FF;  /* blanco frio               */
}

static void crear_anillo(lv_obj_t *parent)
{
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        lv_obj_t *a = lv_arc_create(parent);
        lv_obj_set_size(a, 232, 232);
        lv_obj_center(a);
        lv_arc_set_bg_angles(a, ARCOS[i].desde, ARCOS[i].hasta);
        /* Un lv_arc trae perilla y es arrastrable: aca es puro adorno, asi que
         * se le saca la perilla y se le quita el click, o se come el toque que
         * cierra la pantalla de reposo. */
        lv_obj_remove_style(a, NULL, LV_PART_KNOB);
        lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_width(a, 6, LV_PART_MAIN);
        lv_obj_set_style_arc_width(a, 0, LV_PART_INDICATOR);  /* solo el fondo */
        lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
        s_anillo[i] = a;
    }
}

static void pintar_anillo(void)
{
    bool bus = mqtt_hub_connected();
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        if (!s_anillo[i]) continue;
        ha_luz_state_t st;
        /* Sin bus o sin el puente, lo que sabemos esta viejo: se apaga el arco
         * en vez de mentir con el ultimo color conocido. */
        uint32_t color = UI_CARD;
        if (bus && ha_luz_get((ha_luz_t)i, &st) && st.online)
            color = st.on ? color_encendida((ha_luz_t)i, &st) : UI_LINE;
        lv_obj_set_style_arc_color(s_anillo[i], lv_color_hex(color), LV_PART_MAIN);
    }
}

static void pintar_hora(void)
{
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);

    char buf[16];
    if (s_hora) {
        snprintf(buf, sizeof(buf), "%02d:%02d", tmv.tm_hour, tmv.tm_min);
        lv_label_set_text(s_hora, buf);
    }
    if (s_fecha) {
        static const char *DIAS[] = { "dom", "lun", "mar", "mié",
                                      "jue", "vie", "sáb" };
        char f[32];
        snprintf(f, sizeof(f), "%s %d", DIAS[tmv.tm_wday % 7], tmv.tm_mday);
        lv_label_set_text(s_fecha, f);
    }
}

static void pintar_casa(void)
{
    pintar_anillo();
    if (!s_resumen) return;
    char buf[64];
    int n = ha_luces_encendidas();

    if (!mqtt_hub_connected()) {
        snprintf(buf, sizeof(buf), "sin conexión");
        lv_obj_set_style_text_color(s_resumen, lv_color_hex(UI_ALERT), 0);
    } else if (n == 0) {
        snprintf(buf, sizeof(buf), "todo apagado");
        lv_obj_set_style_text_color(s_resumen, lv_color_hex(UI_MUTED), 0);
    } else {
        snprintf(buf, sizeof(buf), n == 1 ? "%d luz encendida"
                                          : "%d luces encendidas", n);
        lv_obj_set_style_text_color(s_resumen, lv_color_hex(UI_WARN), 0);
    }
    lv_label_set_text(s_resumen, buf);

    /* La pista del gesto aparece solo cuando hay algo que apagar: un gesto
     * escondido no lo usa nadie, pero un cartel permanente es ruido. */
    if (s_pista) {
        if (n > 0 && mqtt_hub_connected()) lv_obj_clear_flag(s_pista, LV_OBJ_FLAG_HIDDEN);
        else                               lv_obj_add_flag(s_pista, LV_OBJ_FLAG_HIDDEN);
    }

    if (s_icono_wifi) {
        if (wifi_manager_is_connected()) lv_obj_clear_flag(s_icono_wifi, LV_OBJ_FLAG_HIDDEN);
        else                             lv_obj_add_flag(s_icono_wifi, LV_OBJ_FLAG_HIDDEN);
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    pintar_hora();
    uint32_t g = ha_generacion();
    if (g != s_gen_vista) {
        s_gen_vista = g;
        pintar_casa();
    }
}

void ui_home_show(void)
{
    if (s_scr) return;

    s_scr = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_scr);
    lv_obj_set_size(s_scr, 240, 240);
    lv_obj_center(s_scr);
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(UI_SCREEN), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_scr, LV_OBJ_FLAG_CLICKABLE);
    /* SHORT_CLICKED y no CLICKED: LVGL manda CLICKED tambien al soltar un
     * long press, asi que con CLICKED el gesto de apagar todo terminaria
     * ademas abriendo el menu. */
    lv_obj_add_event_cb(s_scr, tocar_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(s_scr, apagar_todo_cb, LV_EVENT_LONG_PRESSED, NULL);

    crear_anillo(s_scr);

    s_icono_wifi = lv_label_create(s_scr);
    lv_label_set_text(s_icono_wifi, LV_SYMBOL_WIFI);
    lv_obj_set_style_text_color(s_icono_wifi, lv_color_hex(UI_TITLE), 0);
    lv_obj_align(s_icono_wifi, LV_ALIGN_TOP_MID, 0, 34);

    s_hora = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_hora, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_hora, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(s_hora, LV_ALIGN_CENTER, 0, -14);

    s_fecha = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_fecha, UI_FONT_TEXT, 0);   /* mie, sab */
    lv_obj_set_style_text_color(s_fecha, lv_color_hex(UI_TITLE), 0);
    lv_obj_align(s_fecha, LV_ALIGN_CENTER, 0, 22);

    s_resumen = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_resumen, UI_FONT_TEXT, 0);  /* sin conexion */
    lv_obj_set_style_text_color(s_resumen, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(s_resumen, LV_ALIGN_CENTER, 0, 56);

    s_pista = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_pista, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_pista, lv_color_hex(UI_DIM), 0);
    lv_label_set_text(s_pista, "manten para apagar");
    lv_obj_align(s_pista, LV_ALIGN_CENTER, 0, 78);
    lv_obj_add_flag(s_pista, LV_OBJ_FLAG_HIDDEN);

    pintar_hora();
    pintar_casa();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 1000, NULL);
}

void ui_home_hide(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    if (s_scr)   { lv_obj_del(s_scr); s_scr = NULL; }
    s_hora = s_fecha = s_resumen = s_icono_wifi = s_pista = NULL;
    for (int i = 0; i < HA_LUZ_COUNT; i++) s_anillo[i] = NULL;
}

bool ui_home_active(void) { return s_scr != NULL; }
