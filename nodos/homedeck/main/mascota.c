/*
 * mascota.c — Ver mascota.h.
 *
 * Una cara son partes que cambian de golpe -la forma de los ojos, la boca, las
 * cejas, el rubor, una gota, un cartelito- y tres cosas que cambian de a poco:
 * el tamaño de los ojos, cuánto están abiertos y hacia dónde miran. Lo de a
 * poco se acerca a su objetivo un tramo en cada cuadro, y de ahí sale que
 * parpadee, mire y se sorprenda sin saltos.
 *
 * Los gestos van en dos capas:
 *   - el ÁNIMO, de fondo, que sale de la casa y de la hora (se recalcula cada
 *     segundo), y
 *   - el MOMENTO, una reacción de unos segundos que tapa al ánimo: se
 *     sorprende, se marea, se pone feliz. Un momento puede encadenar otro
 *     (sorpresa -> contenta es el "hola").
 *
 * Con la pantalla apagada no hace nada: nadie la ve. Al encenderse, saluda.
 */
#include "mascota.h"

#include <math.h>
#include <string.h>
#include <time.h>

#include "esp_random.h"
#include "nvs.h"

#include "ha_service.h"
#include "mqtt_hub.h"
#include "qmi8658.h"
#include "ui_notify.h"
#include "ui_power.h"
#include "ui_rotacion.h"
#include "wifi_manager.h"

#define TICK_MS        33     /* ~30 cuadros por segundo mientras se la ve */

/* Colores propios: la cara no es un estado, así que no sale de ui_theme. */
#define C_OJO          0xF2F6FF
#define C_PUPILA       0x0E1726
#define C_RUBOR        0xFF7A9A
#define C_GOTA         0x7FC8FF

/* Geometría, respecto del centro de la cara */
#define CARA_W         170
#define CARA_H         116
#define OJO_X           32
#define OJO_Y          -8
#define BOCA_Y          28
#define MIRADA_MAX      9.0f  /* px que se corren las pupilas, como mucho */

/* Sensores */
#define SACUDIDA_MAREA  2.0f  /* suma de saltos de |a| (g) que la marea */
#define GIRO_MAREA    250.0f  /* dps por encima del reposo que la marean */
#define QUIETA_MS     20000   /* quieta este rato, levantarla es un "hola" */

typedef enum {
    F_NEUTRA, F_CONTENTA, F_FELIZ, F_SORPRESA, F_MAREADA, F_SUENO,
    F_DORMIDA, F_PREOCUPADA, F_PERDIDA, F_ALERTA, F_CURIOSA, F_N
} gesto_id_t;

typedef enum { OJO_ABIERTO, OJO_FELIZ /* ^ ^ */, OJO_CERRADO /* u u */ } ojo_t;
typedef enum { BOCA_NADA, BOCA_SONRISA, BOCA_GRANDE, BOCA_PLANA, BOCA_TRISTE, BOCA_O } boca_t;

typedef struct {
    uint8_t w, h;          /* el ojo abierto */
    uint8_t pupila;        /* diámetro */
    int8_t mx, my;         /* hacia dónde mira si nada la distrae */
    ojo_t ojo;
    boca_t boca;
    bool cejas;            /* levantadas hacia adentro: preocupada */
    bool rubor, gota;
    const char *cartel;    /* "z", "?", "!" o NULL */
} gesto_t;

static const gesto_t GESTO[F_N] = {
    /*                 w   h  pup  mx  my  ojo          boca          cejas  rubor  gota   cartel */
    [F_NEUTRA]     = { 30, 38, 14,  0,  0, OJO_ABIERTO, BOCA_SONRISA, false, false, false, NULL },
    [F_CONTENTA]   = { 31, 39, 14,  0, -1, OJO_ABIERTO, BOCA_GRANDE,  false, false, false, NULL },
    [F_FELIZ]      = { 30, 38, 14,  0,  0, OJO_FELIZ,   BOCA_GRANDE,  false, true,  false, NULL },
    [F_SORPRESA]   = { 36, 46, 10,  0, -2, OJO_ABIERTO, BOCA_O,       false, false, false, NULL },
    [F_MAREADA]    = { 32, 38, 12,  0,  0, OJO_ABIERTO, BOCA_PLANA,   false, false, false, NULL },
    [F_SUENO]      = { 30, 12, 12,  0,  3, OJO_ABIERTO, BOCA_PLANA,   false, false, false, NULL },
    [F_DORMIDA]    = { 30, 38, 14,  0,  0, OJO_CERRADO, BOCA_NADA,    false, false, false, "z" },
    [F_PREOCUPADA] = { 30, 34, 13,  0, -2, OJO_ABIERTO, BOCA_PLANA,   true,  false, true,  NULL },
    [F_PERDIDA]    = { 28, 32, 13,  0,  4, OJO_ABIERTO, BOCA_TRISTE,  true,  false, false, "?" },
    [F_ALERTA]     = { 36, 46, 10,  0, -6, OJO_ABIERTO, BOCA_O,       true,  false, false, "!" },
    [F_CURIOSA]    = { 32, 40, 14,  0, -8, OJO_ABIERTO, BOCA_SONRISA, false, false, false, NULL },
};

/* --- Las partes ----------------------------------------------------------- */

static lv_obj_t *s_cara;
static lv_obj_t *s_ojo[2], *s_pupila[2], *s_arco[2];
static lv_obj_t *s_boca, *s_boca_o, *s_boca_plana;
static lv_obj_t *s_ceja[2], *s_rubor[2], *s_gota, *s_cartel;
static lv_point_t s_ceja_pts[2][2];   /* lv_line guarda el puntero */
static lv_timer_t *s_timer;
static lv_coord_t s_dy;

/* --- El estado ------------------------------------------------------------ */

static gesto_id_t s_animo = F_NEUTRA;
static gesto_id_t s_momento = F_N;    /* F_N: ninguno */
static uint32_t s_momento_hasta;
static gesto_id_t s_luego = F_N;      /* el que sigue al momento */
static uint32_t s_luego_ms;
static gesto_id_t s_dibujado = F_N;   /* de qué gesto son las partes puestas */
static uint32_t s_animo_t;

/* Lo de a poco: lo que se ve ahora, y lo último que se mandó a dibujar. */
static float s_w, s_h, s_px[2], s_py[2];
static lv_coord_t s_vw, s_vh, s_vpx[2], s_vpy[2], s_vresp;
static bool s_vpupila;

static uint32_t s_parpadeo_t, s_parpadeo_hasta;
static uint32_t s_vistazo_prox, s_vistazo_hasta;
static float s_vistazo_x, s_vistazo_y;
static uint32_t s_mira_hasta;
static float s_mira_x, s_mira_y;
static float s_ang_mareo;
static uint32_t s_z_t;
static int s_z_paso;

/* Lo que siente */
static float s_incl_x, s_incl_y;      /* hacia dónde se la inclinó, en px de mirada */
static float s_g0x, s_g0y;            /* la inclinación de referencia, que se adapta */
static float s_mag_prev, s_sacudida, s_giro, s_giro_base;
static bool s_sentir_ok;
static uint32_t s_quieta_desde;
static bool s_pantalla_dormida;
static uint32_t s_avisos_vistos;

static bool s_activa = true, s_activa_leida;

/* --- Utilidades ----------------------------------------------------------- */

static uint32_t ahora(void) { return lv_tick_get(); }
static bool falta(uint32_t t) { return (int32_t)(t - ahora()) > 0; }
static uint32_t azar(uint32_t a, uint32_t b) { return a + esp_random() % (b - a + 1); }
static float azarf(float a, float b) { return a + (b - a) * (float)(esp_random() % 1001) / 1000.0f; }

static void mostrar(lv_obj_t *o, bool si)
{
    if (si) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void momento(gesto_id_t g, uint32_t dura, gesto_id_t luego, uint32_t luego_dura)
{
    s_momento = g;
    s_momento_hasta = ahora() + dura;
    s_luego = luego;
    s_luego_ms = luego_dura;
}

static gesto_id_t gesto_actual(void)
{
    if (s_momento != F_N && !falta(s_momento_hasta)) {
        s_momento = s_luego;
        s_momento_hasta = ahora() + s_luego_ms;
        s_luego = F_N;
    }
    return s_momento != F_N ? s_momento : s_animo;
}

/* Hola: a veces se sorprende y se alegra, a veces sonríe con los ojos. */
static void hola(void)
{
    if (esp_random() & 1) momento(F_SORPRESA, 600, F_CONTENTA, 1800);
    else                  momento(F_FELIZ, 1400, F_N, 0);
}

/* El sensor no está alineado con la pantalla. Medido el 28-10-2026 (con la
 * interfaz a 180°, una bolita de prueba caía bien con el sensor girado 270°
 * respecto de la interfaz): respecto del VIDRIO está girado 90°. La interfaz
 * se dibuja girada 'g' sobre el vidrio (ui_rotacion), así que en la interfaz
 * queda girado 90 - g. Los giros van en el sentido del reloj, con y hacia
 * abajo, como en pantalla. */
static void a_interfaz(float x, float y, float *ox, float *oy)
{
    switch (((90 - ui_rotacion_get()) / 90) & 3) {
    case 0:  *ox = x;  *oy = y;  break;
    case 1:  *ox = -y; *oy = x;  break;
    case 2:  *ox = -x; *oy = -y; break;
    default: *ox = y;  *oy = -x; break;
    }
}

/* --- El ánimo: la casa y la hora ----------------------------------------- */

static gesto_id_t calcular_animo(void)
{
    if (!wifi_manager_is_connected() || !mqtt_hub_connected()) return F_PERDIDA;

    /* El servidor caliente la hace sudar: los mismos 70 °C con que el monitor
     * avisa al celular. */
    ha_servidor_t sv;
    if (ha_servidor_get(&sv) && sv.online && sv.temp_c >= 70.0f) return F_PREOCUPADA;

    bool noche = false;
    time_t t = time(NULL);
    if (t > 1600000000) {
        struct tm tm;
        localtime_r(&t, &tm);
        noche = tm.tm_hour >= 23 || tm.tm_hour < 7;
    }
    int luces = ha_luces_encendidas();
    if (ui_power_quiet_now() || (noche && luces == 0)) return F_DORMIDA;
    if (noche || !ha_hay_alguien()) return F_SUENO;
    return luces > 0 ? F_CONTENTA : F_NEUTRA;
}

/* --- Lo que siente: avisos y el IMU --------------------------------------- */

static void avisos(void)
{
    notify_level_t nivel;
    uint32_t n = ui_notify_mostradas(&nivel);
    if (n == s_avisos_vistos) return;
    s_avisos_vistos = n;
    /* Los avisos aparecen arriba: los mira (F_CURIOSA mira hacia arriba). */
    switch (nivel) {
    case NOTIFY_ALERT:   momento(F_ALERTA, 3000, F_PREOCUPADA, 2000); break;
    case NOTIFY_WARNING: momento(F_PREOCUPADA, 2500, F_N, 0); break;
    case NOTIFY_SUCCESS: momento(F_CURIOSA, 1000, F_FELIZ, 1200); break;
    default:             momento(F_CURIOSA, 2500, F_N, 0); break;
    }
}

static void sentir(void)
{
    float ax, ay, az, gx, gy, gz;
    if (!qmi8658_available() || qmi8658_read_accel(&ax, &ay, &az) != ESP_OK) return;
    float rot = 0;
    if (qmi8658_read_gyro(&gx, &gy, &gz) == ESP_OK) rot = fabsf(gx) + fabsf(gy) + fabsf(gz);
    float mag = sqrtf(ax * ax + ay * ay + az * az);

    if (!s_sentir_ok) {
        s_g0x = ax;
        s_g0y = ay;
        s_mag_prev = mag;
        s_giro_base = rot;
        s_quieta_desde = ahora();
        s_sentir_ok = true;
    }

    /* Inclinarla: mira hacia donde cae, contra una referencia que la sigue en
     * ~3 s. Así sirve acostada en la mesa o parada en la mano, y después de
     * inclinarla vuelve sola al centro. El acelerómetro mide la reacción
     * (hacia arriba): "cae" es al revés. 0,3 g de inclinación = mirada al
     * máximo. */
    s_g0x += 0.011f * (ax - s_g0x);
    s_g0y += 0.011f * (ay - s_g0y);
    float ux, uy;
    a_interfaz(-(ax - s_g0x), -(ay - s_g0y), &ux, &uy);
    s_incl_x = ux * 30.0f;
    s_incl_y = uy * 30.0f;

    /* El giroscopio en reposo no marca cero sino su sesgo (como en ui_power):
     * cuenta lo que pasa de ahí. */
    if (rot < s_giro_base + 20.0f) s_giro_base += 0.01f * (rot - s_giro_base);
    float exceso = rot > s_giro_base ? rot - s_giro_base : 0;

    float salto = fabsf(mag - s_mag_prev);
    s_mag_prev = mag;
    s_sacudida = s_sacudida * 0.9f + salto;
    s_giro += 0.1f * (exceso - s_giro);

    if (s_sacudida > SACUDIDA_MAREA || s_giro > GIRO_MAREA) {
        if (s_momento == F_MAREADA) s_momento_hasta = ahora() + 2500;  /* mientras dure */
        else                        momento(F_MAREADA, 2500, F_N, 0);
        return;
    }

    float mov = salto + exceso / 200.0f;
    if (mov > 0.15f && ahora() - s_quieta_desde > QUIETA_MS && s_momento == F_N) hola();
    if (mov > 0.03f) s_quieta_desde = ahora();
}

/* --- Dibujar -------------------------------------------------------------- */

static void boca_arco(int d, int desde, int hasta, int y)
{
    lv_obj_set_size(s_boca, d, d);
    lv_obj_align(s_boca, LV_ALIGN_CENTER, 0, y);
    lv_arc_set_bg_angles(s_boca, desde, hasta);
}

/* Las partes que cambian de golpe. */
static void poner_partes(gesto_id_t id)
{
    const gesto_t *g = &GESTO[id];
    for (int i = 0; i < 2; i++) {
        int x = i ? OJO_X : -OJO_X;
        bool abierto = g->ojo == OJO_ABIERTO;
        mostrar(s_ojo[i], abierto);
        mostrar(s_arco[i], !abierto);
        /* ^ es la mitad de arriba de un círculo y u la de abajo: el círculo
         * se corre para que la raya quede a la altura del ojo. */
        if (g->ojo == OJO_FELIZ) {
            lv_arc_set_bg_angles(s_arco[i], 200, 340);
            lv_obj_align(s_arco[i], LV_ALIGN_CENTER, x, OJO_Y + 8);
        } else if (g->ojo == OJO_CERRADO) {
            lv_arc_set_bg_angles(s_arco[i], 20, 160);
            lv_obj_align(s_arco[i], LV_ALIGN_CENTER, x, OJO_Y - 6);
        }
        lv_obj_set_size(s_pupila[i], g->pupila, g->pupila);
        mostrar(s_ceja[i], g->cejas);
        mostrar(s_rubor[i], g->rubor);
    }

    mostrar(s_boca, g->boca == BOCA_SONRISA || g->boca == BOCA_GRANDE || g->boca == BOCA_TRISTE);
    mostrar(s_boca_o, g->boca == BOCA_O);
    mostrar(s_boca_plana, g->boca == BOCA_PLANA);
    switch (g->boca) {
    case BOCA_SONRISA: boca_arco(20, 30, 150, BOCA_Y - 8);   break;
    case BOCA_GRANDE:  boca_arco(30, 20, 160, BOCA_Y - 12);  break;
    case BOCA_TRISTE:  boca_arco(22, 210, 330, BOCA_Y + 10); break;
    default: break;
    }

    mostrar(s_gota, g->gota);
    mostrar(s_cartel, g->cartel != NULL);
    if (g->cartel) {
        bool z = g->cartel[0] == 'z';
        lv_obj_set_style_text_font(s_cartel, z ? &lv_font_montserrat_16 : &lv_font_montserrat_28, 0);
        lv_label_set_text(s_cartel, g->cartel);
        s_z_paso = 0;
        s_z_t = ahora();
    }
}

/* Lo de a poco: ojos, pupilas, la respiración. Solo se toca LVGL si el pixel
 * cambió: cada llamada invalida su área aunque quede igual. */
static void animar(gesto_id_t id)
{
    const gesto_t *g = &GESTO[id];
    uint32_t t = ahora();

    /* Parpadeo: cada 2 a 6 s, a veces doble. Dormida o feliz, no hay ojo que
     * cerrar. */
    if (!falta(s_parpadeo_t)) {
        s_parpadeo_hasta = t + 90;
        s_parpadeo_t = t + ((esp_random() % 100) < 15 ? 260 : azar(2200, 6000));
    }
    bool parpadea = falta(s_parpadeo_hasta) && id != F_SORPRESA;

    /* Vistazos a los costados, cada tanto. */
    if (!falta(s_vistazo_prox)) {
        s_vistazo_x = azarf(-7, 7);
        s_vistazo_y = azarf(-3, 3);
        s_vistazo_hasta = t + azar(700, 1600);
        s_vistazo_prox = t + azar(3500, 9000);
    }

    float tw = g->w, th = parpadea ? 2 : g->h;
    s_w += (tw - s_w) * 0.4f;
    s_h += (th - s_h) * (parpadea ? 0.7f : 0.35f);

    for (int i = 0; i < 2; i++) {
        float mx = g->mx, my = g->my;
        if (falta(s_mira_hasta))         { mx = s_mira_x; my = s_mira_y; }
        else if (falta(s_vistazo_hasta)) { mx += s_vistazo_x; my += s_vistazo_y; }
        mx += s_incl_x;
        my += s_incl_y;
        if (id == F_MAREADA) {
            /* Las pupilas dan vueltas, cada una para su lado. */
            float a = i ? -s_ang_mareo : s_ang_mareo;
            mx = 6.0f * cosf(a);
            my = 6.0f * sinf(a);
        }
        /* Que la pupila no se salga del ojo: adentro de una elipse. */
        float rx = (s_w - g->pupila) / 2 - 3, ry = (s_h - g->pupila) / 2 - 3;
        if (rx < 0.5f) rx = 0.5f;
        if (ry < 0.5f) ry = 0.5f;
        float e = (mx * mx) / (rx * rx) + (my * my) / (ry * ry);
        if (e > 1.0f) { float k = 1.0f / sqrtf(e); mx *= k; my *= k; }
        s_px[i] += (mx - s_px[i]) * 0.3f;
        s_py[i] += (my - s_py[i]) * 0.3f;
    }
    s_ang_mareo += 0.45f;

    lv_coord_t w = (lv_coord_t)lroundf(s_w), h = (lv_coord_t)lroundf(s_h);
    if (w != s_vw || h != s_vh) {
        s_vw = w;
        s_vh = h;
        for (int i = 0; i < 2; i++) lv_obj_set_size(s_ojo[i], w, h);
    }
    /* En el parpadeo la pupila se esconde: el recorte de LVGL es rectangular
     * y dejaría una raya oscura en medio del párpado. Entrecerrado de sueño
     * (12 px) se sigue viendo. */
    bool pupila = h >= 8;
    if (pupila != s_vpupila) {
        s_vpupila = pupila;
        for (int i = 0; i < 2; i++) mostrar(s_pupila[i], pupila);
    }
    for (int i = 0; i < 2; i++) {
        lv_coord_t px = (lv_coord_t)lroundf(s_px[i]), py = (lv_coord_t)lroundf(s_py[i]);
        if (px != s_vpx[i] || py != s_vpy[i]) {
            s_vpx[i] = px;
            s_vpy[i] = py;
            lv_obj_align(s_pupila[i], LV_ALIGN_CENTER, px, py);
        }
    }

    /* Respira: un pixel arriba y abajo cada 4 s; dormida, más hondo y lento. */
    bool dormida = id == F_DORMIDA;
    float fase = 2.0f * (float)M_PI * (float)(t % (dormida ? 6000 : 4000)) / (dormida ? 6000.0f : 4000.0f);
    lv_coord_t resp = (lv_coord_t)lroundf((dormida ? 2.0f : 1.2f) * sinf(fase));
    if (resp != s_vresp) {
        s_vresp = resp;
        lv_obj_align(s_cara, LV_ALIGN_CENTER, 0, s_dy + resp);
    }

    /* Las zetas se van sumando. */
    if (dormida && t - s_z_t > 700) {
        static const char *const ZZZ[] = { "z", "z z", "z z Z" };
        s_z_t = t;
        s_z_paso = (s_z_paso + 1) % 3;
        lv_label_set_text(s_cartel, ZZZ[s_z_paso]);
    }
}

static void tick_cb(lv_timer_t *tm)
{
    (void)tm;
    if (!s_cara) return;

    /* Con la pantalla apagada nadie la ve: no se anima ni lee el IMU (que
     * además es de ui_power mientras está apagada). */
    if (ui_power_asleep()) {
        s_pantalla_dormida = true;
        return;
    }
    if (s_pantalla_dormida) {
        s_pantalla_dormida = false;
        s_sentir_ok = false;
        /* Dormida, abre los ojos un momento y sigue durmiendo. */
        if (s_animo == F_DORMIDA) momento(F_SUENO, 1800, F_N, 0);
        else                      hola();
    }

    if (ahora() - s_animo_t > 1000) {
        s_animo_t = ahora();
        s_animo = calcular_animo();
    }
    avisos();
    sentir();

    gesto_id_t id = gesto_actual();
    if (id != s_dibujado) {
        s_dibujado = id;
        poner_partes(id);
    }
    animar(id);
}

/* --- Construcción --------------------------------------------------------- */

static lv_obj_t *parte(lv_coord_t w, lv_coord_t h, uint32_t color, lv_coord_t x, lv_coord_t y)
{
    lv_obj_t *o = lv_obj_create(s_cara);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    return o;
}

static lv_obj_t *arco(int d)
{
    lv_obj_t *a = lv_arc_create(s_cara);
    lv_obj_set_size(a, d, d);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_style(a, NULL, LV_PART_INDICATOR);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(C_OJO), LV_PART_MAIN);
    lv_arc_set_rotation(a, 0);
    return a;
}

void mascota_crear(lv_obj_t *parent, lv_coord_t dy)
{
    if (s_cara) mascota_destruir();
    s_dy = dy;

    s_cara = lv_obj_create(parent);
    lv_obj_remove_style_all(s_cara);
    lv_obj_set_size(s_cara, CARA_W, CARA_H);
    lv_obj_align(s_cara, LV_ALIGN_CENTER, 0, dy);
    lv_obj_clear_flag(s_cara, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < 2; i++) {
        int x = i ? OJO_X : -OJO_X, lado = i ? 1 : -1;

        s_rubor[i] = parte(16, 9, C_RUBOR, lado * 50, OJO_Y + 22);
        lv_obj_set_style_bg_opa(s_rubor[i], LV_OPA_60, 0);

        s_ojo[i] = parte(30, 2, C_OJO, x, OJO_Y);
        s_pupila[i] = lv_obj_create(s_ojo[i]);
        lv_obj_remove_style_all(s_pupila[i]);
        lv_obj_set_size(s_pupila[i], 14, 14);
        lv_obj_set_style_radius(s_pupila[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_pupila[i], lv_color_hex(C_PUPILA), 0);
        lv_obj_set_style_bg_opa(s_pupila[i], LV_OPA_COVER, 0);
        lv_obj_clear_flag(s_pupila[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_center(s_pupila[i]);
        /* El brillo: un punto blanco arriba a la derecha de cada pupila. */
        lv_obj_t *b = lv_obj_create(s_pupila[i]);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 4, 4);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_OJO), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(b, LV_ALIGN_TOP_RIGHT, -2, 2);

        s_arco[i] = arco(28);

        /* Cejas de preocupada: la punta de adentro más alta. En coordenadas
         * de la cara (la línea queda en 0,0). */
        int cx = CARA_W / 2, cy = CARA_H / 2;
        s_ceja_pts[i][0] = (lv_point_t){ cx + lado * 44, cy + OJO_Y - 26 };
        s_ceja_pts[i][1] = (lv_point_t){ cx + lado * 22, cy + OJO_Y - 33 };
        s_ceja[i] = lv_line_create(s_cara);
        lv_line_set_points(s_ceja[i], s_ceja_pts[i], 2);
        lv_obj_set_style_line_width(s_ceja[i], 4, 0);
        lv_obj_set_style_line_rounded(s_ceja[i], true, 0);
        lv_obj_set_style_line_color(s_ceja[i], lv_color_hex(C_OJO), 0);
    }

    s_boca = arco(20);
    lv_obj_set_style_arc_width(s_boca, 4, LV_PART_MAIN);
    s_boca_o = parte(11, 13, C_OJO, 0, BOCA_Y);
    lv_obj_set_style_bg_opa(s_boca_o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_boca_o, 3, 0);
    lv_obj_set_style_border_color(s_boca_o, lv_color_hex(C_OJO), 0);
    s_boca_plana = parte(14, 4, C_OJO, 0, BOCA_Y);

    s_gota = parte(8, 11, C_GOTA, 58, OJO_Y - 18);

    s_cartel = lv_label_create(s_cara);
    lv_obj_set_style_text_color(s_cartel, lv_color_hex(C_OJO), 0);
    lv_obj_align(s_cartel, LV_ALIGN_CENTER, 60, OJO_Y - 32);

    /* Arranca con los ojos cerrados y los abre: se despierta al aparecer. */
    const gesto_t *g = &GESTO[F_NEUTRA];
    s_w = g->w;
    s_h = 2;
    s_px[0] = s_px[1] = s_py[0] = s_py[1] = 0;
    s_vw = s_vh = -1;
    s_vpx[0] = s_vpx[1] = s_vpy[0] = s_vpy[1] = LV_COORD_MIN;
    s_vresp = LV_COORD_MIN;
    s_vpupila = true;
    s_momento = s_luego = F_N;
    s_animo = calcular_animo();
    /* Las partes ya, aunque la pantalla esté apagada: si no, el primer cuadro
     * mostraría todas a la vez (las tres bocas, las cejas, la gota). */
    s_dibujado = s_animo;
    poner_partes(s_animo);
    s_animo_t = ahora();
    s_parpadeo_t = ahora() + azar(1500, 4000);
    s_vistazo_prox = ahora() + azar(2000, 5000);
    s_mira_hasta = s_vistazo_hasta = ahora();
    s_incl_x = s_incl_y = 0;
    s_sacudida = s_giro = 0;
    s_sentir_ok = false;
    s_pantalla_dormida = ui_power_asleep();
    s_avisos_vistos = ui_notify_mostradas(NULL);   /* lo de antes ya pasó */

    s_timer = lv_timer_create(tick_cb, TICK_MS, NULL);
    tick_cb(NULL);
}

void mascota_destruir(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    if (s_cara)  { lv_obj_del(s_cara); s_cara = NULL; }
}

/* --- Gestos de afuera ----------------------------------------------------- */

void mascota_caricia(void)
{
    if (!s_cara) return;
    if (s_momento == F_FELIZ) s_momento_hasta = ahora() + 2200;   /* seguir acariciando */
    else                      momento(F_FELIZ, 2200, F_N, 0);
}

void mascota_buenas_noches(void)
{
    if (!s_cara) return;
    /* El "luces apagadas" que acaba de salir no es un aviso para ella. */
    s_avisos_vistos = ui_notify_mostradas(NULL);
    momento(F_SUENO, 900, F_DORMIDA, 2500);
}

void mascota_mirar(int grados)
{
    if (!s_cara) return;
    float a = (float)grados * (float)M_PI / 180.0f;
    s_mira_x = MIRADA_MAX * cosf(a);
    s_mira_y = MIRADA_MAX * sinf(a);
    s_mira_hasta = ahora() + 2200;
    momento(F_CONTENTA, 2200, F_N, 0);
}

bool mascota_actuar(const char *gesto)
{
    static const char *const NOMBRE[F_N] = {
        [F_NEUTRA] = "neutra", [F_CONTENTA] = "contenta", [F_FELIZ] = "feliz",
        [F_SORPRESA] = "sorpresa", [F_MAREADA] = "mareada", [F_SUENO] = "sueno",
        [F_DORMIDA] = "dormida", [F_PREOCUPADA] = "preocupada", [F_PERDIDA] = "perdida",
        [F_ALERTA] = "alerta", [F_CURIOSA] = "curiosa",
    };
    if (!s_cara || !gesto) return false;
    for (int i = 0; i < F_N; i++) {
        if (strcmp(gesto, NOMBRE[i]) == 0) {
            momento((gesto_id_t)i, 4000, F_N, 0);
            return true;
        }
    }
    return false;
}

/* --- Ajustes -------------------------------------------------------------- */

#define NVS_NS "mascota"

bool mascota_activa(void)
{
    if (!s_activa_leida) {
        s_activa_leida = true;
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
            uint8_t v;
            if (nvs_get_u8(h, "on", &v) == ESP_OK) s_activa = v != 0;
            nvs_close(h);
        }
    }
    return s_activa;
}

void mascota_set_activa(bool on)
{
    s_activa = on;
    s_activa_leida = true;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "on", on ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
}
