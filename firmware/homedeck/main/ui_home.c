/*
 * ui_home.c — Pantalla de reposo. Ver ui_home.h.
 */
#include "ui_home.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "lvgl.h"

#include "ui_theme.h"
#include "foco.h"
#include "ha_service.h"
#include "mascota.h"
#include "wifi_manager.h"
#include "mqtt_hub.h"
#include "ui_notify.h"

static lv_obj_t *s_scr;          /* capa completa; NULL = oculta */
static lv_obj_t *s_hora, *s_fecha, *s_resumen, *s_icono_wifi;
static lv_obj_t *s_anillo[HA_LUZ_COUNT];
static lv_obj_t *s_pista;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;
static int s_foco_visto;      /* estado y minutos del foco que muestra la línea */
static bool s_con_mascota;

/* Cada luz, si estaba prendida la ultima vez que se pinto el anillo: para que
 * la mascota mire la que se prende. */
static bool s_luz_on[HA_LUZ_COUNT];
static bool s_luces_vistas;

/* El dedo: donde apoyo, si ya se movio, y cuanto recorrio desde la ultima
 * caricia. */
static lv_point_t s_apoyo, s_ultimo;
static bool s_movio;
static int s_recorrido;

#define MOVER_PX     12   /* mas que esto ya no es un toque */
#define CARICIA_PX   50   /* recorrido que cuenta como una caricia */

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
static void apagar_todo(void)
{
    /* Sin broker igual se recorre: la lámpara puede estar al alcance por el
     * camino directo. */
    int apagadas = 0;
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        ha_luz_state_t st;
        if (ha_luz_alcanzable((ha_luz_t)i) && ha_luz_get((ha_luz_t)i, &st) && st.on) {
            ha_luz_set_on((ha_luz_t)i, false);
            apagadas++;
        }
    }

    if (apagadas == 0 && !mqtt_hub_connected()) {
        ui_notify_push("Casa", NOTIFY_WARNING, "Sin conexion MQTT");
    } else if (apagadas > 0) {
        ui_notify_push("Casa", NOTIFY_SUCCESS,
                       apagadas == 1 ? "Luz apagada" : "Luces apagadas");
        mascota_buenas_noches();
    } else {
        ui_notify_push("Casa", NOTIFY_INFO, "Ya estaba todo apagado");
    }
}

/* Tres gestos sobre la misma pantalla, que se distinguen por si el dedo se
 * movio:
 *   - toque (quieto, corto): vuelve al menu,
 *   - mantener (quieto, ~400 ms): apaga todo,
 *   - dedo que se mueve: una caricia a la mascota; ni menu ni apagar.
 * Antes un arrastre abria el menu, y uno lento apagaba todas las luces: LVGL
 * manda el long press aunque el dedo se mueva, si el objeto no hace scroll. */
static void dedo_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t p = { 0, 0 };
    if (indev) lv_indev_get_point(indev, &p);

    switch (code) {
    case LV_EVENT_PRESSED:
        s_apoyo = s_ultimo = p;
        s_movio = false;
        s_recorrido = 0;
        break;
    case LV_EVENT_PRESSING:
        if (abs(p.x - s_apoyo.x) + abs(p.y - s_apoyo.y) > MOVER_PX) s_movio = true;
        s_recorrido += abs(p.x - s_ultimo.x) + abs(p.y - s_ultimo.y);
        s_ultimo = p;
        if (s_movio && s_recorrido > CARICIA_PX) {
            s_recorrido = 0;
            if (s_con_mascota) mascota_caricia();
        }
        break;
    /* SHORT_CLICKED y no CLICKED: LVGL manda CLICKED tambien al soltar un
     * long press, asi que con CLICKED el gesto de apagar todo terminaria
     * ademas abriendo el menu. */
    case LV_EVENT_SHORT_CLICKED:
        if (!s_movio) ui_home_hide();
        break;
    case LV_EVENT_LONG_PRESSED:
        if (!s_movio) apagar_todo();
        break;
    default:
        break;
    }
}

/* --- El anillo del borde ---------------------------------------------------
 *
 * La pantalla es redonda y el canto no hacia nada: toda la composicion estaba
 * armada como si fuera un rectangulo chico. Cada luz tiene ahi su arco —tenue
 * si esta apagada, de su color si esta encendida— asi el reloj contesta "que
 * quedo prendido" desde el otro lado del escritorio, sin tocarlo y sin leer.
 *
 * Los cuatro arcos van separados por huecos en las 12, 3, 6 y 9: pegados
 * parecen el borde de la pantalla y no cuatro cosas distintas. Van por lugar,
 * no por orden de la lista: la mitad IZQUIERDA es el escritorio (tira arriba,
 * lampara abajo), asi "dejé algo prendido en el escritorio" se contesta
 * mirando un solo lado. En LVGL el cero esta a las 3 y los angulos crecen en
 * el sentido del reloj.
 */
static const struct { uint16_t desde, hasta; } ARCOS[HA_LUZ_COUNT] = {
    [HA_LUZ_AMPOLLETA] = { 276, 354 },   /* arriba a la derecha   */
    [HA_LUZ_PIEZA]     = {   6,  84 },   /* abajo a la derecha    */
    [HA_LUZ_LAMPARA]   = {  96, 174 },   /* abajo a la izquierda  */
    [HA_LUZ_TIRA]      = { 186, 264 },   /* arriba a la izquierda */
};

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
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        if (!s_anillo[i]) continue;
        ha_luz_state_t st;
        /* Sin bus o sin el puente, lo que sabemos esta viejo: se apaga el arco
         * en vez de mentir con el ultimo color conocido. La lampara se salva
         * si contesta por el camino directo. */
        uint32_t color = UI_CARD;
        bool on = false;
        if (ha_luz_alcanzable((ha_luz_t)i) && ha_luz_get((ha_luz_t)i, &st)) {
            on = st.on;
            color = on ? ui_color_luz((ha_luz_t)i, &st) : UI_LINE;
        }
        lv_obj_set_style_arc_color(s_anillo[i], lv_color_hex(color), LV_PART_MAIN);

        /* Se prendio una: la mascota mira su arco. */
        if (s_con_mascota && s_luces_vistas && on && !s_luz_on[i]) {
            mascota_mirar((ARCOS[i].desde + ARCOS[i].hasta) / 2);
        }
        s_luz_on[i] = on;
    }
    s_luces_vistas = true;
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

    foco_estado_t foco = foco_estado();
    if (foco != FOCO_NADA) {
        /* El modo foco manda sobre las luces: es lo que importa mientras dura.
         * Minutos redondeados para arriba: "1 min" hasta el final. */
        int min = (int)((foco_restante_ms() + 59999) / 60000);
        snprintf(buf, sizeof(buf), "%s %d min", foco == FOCO_TRABAJO ? "foco" : "pausa", min);
        lv_obj_set_style_text_color(s_resumen, lv_color_hex(foco == FOCO_TRABAJO ? UI_INFO : UI_OK), 0);
    } else if (!mqtt_hub_connected()) {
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
        /* n cuenta solo las que se alcanzan, asi que vale tambien sin broker. */
        if (n > 0) lv_obj_clear_flag(s_pista, LV_OBJ_FLAG_HIDDEN);
        else       lv_obj_add_flag(s_pista, LV_OBJ_FLAG_HIDDEN);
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
    /* El foco no sube la generación de la casa: se mira aparte, y se repinta
     * cuando cambia el minuto que se muestra o cuando empieza o termina. */
    int foco = foco_estado() * 1000 + (int)((foco_restante_ms() + 59999) / 60000);
    if (g != s_gen_vista || foco != s_foco_visto) {
        s_gen_vista = g;
        s_foco_visto = foco;
        pintar_casa();
    }
}

static lv_obj_t *etiqueta(const lv_font_t *f, uint32_t color, lv_coord_t y)
{
    lv_obj_t *l = lv_label_create(s_scr);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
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
    lv_obj_add_event_cb(s_scr, dedo_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_scr, dedo_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_scr, dedo_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(s_scr, dedo_cb, LV_EVENT_LONG_PRESSED, NULL);

    crear_anillo(s_scr);
    s_luces_vistas = false;
    s_con_mascota = mascota_activa();

    if (s_con_mascota) {
        /* La cara al centro y la hora arriba, mas chica. El icono del WiFi no
         * hace falta: sin red, la cara lo dice ("?"). */
        s_icono_wifi = NULL;
        s_fecha = etiqueta(UI_FONT_TEXT, UI_TITLE, -101);   /* mie, sab */
        s_hora = etiqueta(&lv_font_montserrat_28, UI_TEXT, -78);
        mascota_crear(s_scr, -6);
        s_resumen = etiqueta(UI_FONT_TEXT, UI_MUTED, 54);   /* sin conexion */
    } else {
        s_icono_wifi = lv_label_create(s_scr);
        lv_label_set_text(s_icono_wifi, LV_SYMBOL_WIFI);
        lv_obj_set_style_text_color(s_icono_wifi, lv_color_hex(UI_TITLE), 0);
        lv_obj_align(s_icono_wifi, LV_ALIGN_TOP_MID, 0, 34);

        s_hora = etiqueta(&lv_font_montserrat_48, UI_TEXT, -14);
        s_fecha = etiqueta(UI_FONT_TEXT, UI_TITLE, 22);
        s_resumen = etiqueta(UI_FONT_TEXT, UI_MUTED, 56);
    }

    /* Con la mascota, la pista va donde el circulo todavia es ancho: mas
     * abajo, "manten para apagar" se monta en el anillo. */
    s_pista = etiqueta(&lv_font_montserrat_14, UI_DIM, s_con_mascota ? 72 : 78);
    lv_label_set_text(s_pista, "manten para apagar");
    lv_obj_add_flag(s_pista, LV_OBJ_FLAG_HIDDEN);

    pintar_hora();
    pintar_casa();
    s_gen_vista = ha_generacion();
    s_timer = lv_timer_create(tick_cb, 1000, NULL);
}

void ui_home_hide(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    mascota_destruir();
    if (s_scr)   { lv_obj_del(s_scr); s_scr = NULL; }
    s_hora = s_fecha = s_resumen = s_icono_wifi = s_pista = NULL;
    for (int i = 0; i < HA_LUZ_COUNT; i++) s_anillo[i] = NULL;
}

bool ui_home_active(void) { return s_scr != NULL; }
