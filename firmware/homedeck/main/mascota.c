/*
 * mascota.c — Ver mascota.h.
 *
 * Hay varias mascotas ("pieles") y un solo cerebro. Cada piel es un CUERPO
 * -una imagen con contorno grueso, dibujada en arte/<nombre>.svg y pasada a C
 * por arte/a_lvgl.py- y dónde y de qué tamaño va la cara. La cara no está en la
 * imagen: la dibuja este archivo encima, con objetos de LVGL, y así todas las
 * pieles parpadean, miran, se marean y reaccionan igual sin dibujar cada gesto.
 *
 *   Sushi       un nigiri de salmón con su tira de nori; la cara en el arroz.
 *   Rana sushi  una rana echada sobre el nigiri, abrazándolo.
 *   Completo    un completo italiano de lado, como uno de verdad: tomate,
 *               palta molida, un cordón de mayo y ketchup; la cara en el pan.
 *
 * Una cara son partes que cambian de golpe -la forma de los ojos, la boca, las
 * cejas, el rubor, una gota, un cartelito- y cosas que cambian de a poco: el
 * tamaño de los ojos, cuánto están abiertos y hacia dónde miran. Lo de a poco
 * se acerca a su objetivo un tramo en cada cuadro, y de ahí sale que parpadee,
 * mire y se sorprenda sin saltos. Los ojos kawaii no tienen pupila: mirar es
 * correr el ojo entero.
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

#include "foco.h"
#include "ha_service.h"
#include "mqtt_hub.h"
#include "qmi8658.h"
#include "ui_notify.h"
#include "ui_power.h"
#include "ui_rotacion.h"
#include "wifi_manager.h"

#define TICK_MS        33     /* ~30 cuadros por segundo mientras se la ve */

/* Colores de la cara: son de la mascota, no estados, así que no salen de
 * ui_theme. */
#define C_TINTA        0x3A2522   /* ojos, boca y cejas */
#define C_BRILLO       0xFFFFFF
#define C_GOTA         0x7FC8FF
#define C_CARTEL       0xF2F6FF   /* "z", "?", "!": van afuera, sobre el fondo */

/* La caja de la mascota: el tamaño de los cuerpos (arte/a_lvgl.py). Es más
 * grande que el dibujo para que el cartel y la gota no queden recortados. */
#define CARA_W         200
#define CARA_H         136

/* Sensores */
#define SACUDIDA_MAREA  2.0f  /* suma de saltos de |a| (g) que la marea */
#define GIRO_MAREA    250.0f  /* dps por encima del reposo que la marean */
#define QUIETA_MS     20000   /* quieta este rato, levantarla es un "hola" */

/* --- Las pieles ----------------------------------------------------------- */

extern const lv_img_dsc_t cuerpo_sushi, cuerpo_rana_sushi, cuerpo_completo;

/* Dónde va la cara en cada cuerpo, en px desde el centro de la caja. Los
 * tamaños de los gestos (GESTO) son los del sushi; 'escala' los achica para
 * caras más chicas. */
typedef struct {
    const char *nombre;
    const lv_img_dsc_t *cuerpo;
    int8_t ojo_x, ojo_y;       /* centro de cada ojo (± ojo_x) */
    uint8_t escala;            /* % de ojos, boca y cejas respecto del sushi */
    bool brillo;               /* ojos con brillo (sushi) o puntos lisos (ranas) */
    int8_t boca_y;
    int8_t rubor_x, rubor_y;
    uint8_t rubor_w, rubor_h;
    uint32_t rubor, rubor_fuerte;
    int8_t gota_x, gota_y, cartel_x, cartel_y;
    uint8_t mirada;            /* px que se corre el ojo, como mucho */
} piel_t;

static const piel_t PIELES[] = {
    { "Sushi",      &cuerpo_sushi,      24,  17, 100, true,  28,
      40,  30, 16,  9, 0xFF9CB0, 0xFF7A9A,  62,   2, 76, -46, 5 },
    { "Rana sushi", &cuerpo_rana_sushi, 23, -37,  55, false, -18,
      34, -17, 13,  8, 0xF4A08A, 0xF07A68,  50, -29, 76, -46, 2 },
    { "Completo",   &cuerpo_completo,   20,  10,  80, true,  22,
      40,  21, 16,  9, 0xFF9CB0, 0xFF7A9A,  64,  12, 66, -58, 4 },
};
#define N_PIELES ((int)(sizeof(PIELES) / sizeof(PIELES[0])))

/* --- Los gestos ----------------------------------------------------------- */

typedef enum {
    F_NEUTRA, F_CONTENTA, F_FELIZ, F_SORPRESA, F_MAREADA, F_SUENO,
    F_DORMIDA, F_PREOCUPADA, F_PERDIDA, F_ALERTA, F_CURIOSA, F_CONCENTRADA, F_N
} gesto_id_t;

typedef enum {
    OJO_ABIERTO, OJO_FELIZ /* ^ ^ */, OJO_CERRADO /* u u */, OJO_MAREO /* @ @ */
} ojo_t;
typedef enum {
    BOCA_NADA, BOCA_SONRISA, BOCA_GRANDE, BOCA_PLANA, BOCA_TRISTE, BOCA_O, BOCA_PUNTO
} boca_t;

typedef struct {
    uint8_t w, h;          /* el ojo abierto, a escala del sushi */
    int8_t mx, my;         /* hacia dónde mira si nada la distrae (px) */
    ojo_t ojo;
    boca_t boca;
    bool cejas;            /* levantadas hacia adentro: preocupada */
    uint8_t rubor;         /* 0 nada, 1 suave, 2 colorada */
    bool gota;
    const char *cartel;    /* "z", "?", "!" o NULL */
} gesto_t;

static const gesto_t GESTO[F_N] = {
    /*                 w   h  mx  my  ojo          boca          cejas  rub  gota   cartel */
    [F_NEUTRA]     = { 14, 18, 0,  0, OJO_ABIERTO, BOCA_SONRISA, false, 1, false, NULL },
    [F_CONTENTA]   = { 14, 18, 0, -1, OJO_ABIERTO, BOCA_GRANDE,  false, 1, false, NULL },
    [F_FELIZ]      = { 14, 18, 0,  0, OJO_FELIZ,   BOCA_GRANDE,  false, 2, false, NULL },
    [F_SORPRESA]   = { 17, 22, 0, -1, OJO_ABIERTO, BOCA_O,       false, 1, false, NULL },
    [F_MAREADA]    = { 14, 18, 0,  0, OJO_MAREO,   BOCA_PLANA,   false, 1, false, NULL },
    [F_SUENO]      = { 15,  5, 0,  2, OJO_ABIERTO, BOCA_PLANA,   false, 1, false, NULL },
    [F_DORMIDA]    = { 14, 18, 0,  0, OJO_CERRADO, BOCA_PUNTO,   false, 1, false, "z" },
    [F_PREOCUPADA] = { 13, 17, 0,  1, OJO_ABIERTO, BOCA_PLANA,   true,  0, true,  NULL },
    [F_PERDIDA]    = { 12, 16, 0,  3, OJO_ABIERTO, BOCA_TRISTE,  true,  0, false, "?" },
    [F_ALERTA]     = { 16, 20, 0,  0, OJO_ABIERTO, BOCA_O,       true,  0, false, "!" },
    [F_CURIOSA]    = { 15, 19, 0, -5, OJO_ABIERTO, BOCA_SONRISA, false, 1, false, NULL },
    /* El modo foco: los ojos entornados y mirando hacia abajo, como a un
     * cuaderno, y la boca recta. Sin rubor: está en lo suyo. */
    [F_CONCENTRADA] = { 14,  9, 0,  3, OJO_ABIERTO, BOCA_PLANA,   false, 0, false, NULL },
};

/* --- Las partes ----------------------------------------------------------- */

static const piel_t *P = &PIELES[0];  /* la piel de la cara armada */
static lv_obj_t *s_cara;
static lv_obj_t *s_ojo[2], *s_brillo[2][2], *s_arco[2], *s_espiral[2];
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
static float s_w, s_h, s_ex, s_ey;
static lv_coord_t s_vw, s_vh, s_vex, s_vey, s_vx, s_vy;
static bool s_vbrillo;

static uint32_t s_parpadeo_t, s_parpadeo_hasta;
static uint32_t s_vistazo_prox, s_vistazo_hasta;
static float s_vistazo_x, s_vistazo_y;
static uint32_t s_mira_hasta;
static float s_mira_x, s_mira_y;
static uint32_t s_z_t;
static int s_z_paso;

/* Lo que siente */
static float s_incl_x, s_incl_y;      /* hacia dónde se la inclinó, de -1 a 1 */
static float s_g0x, s_g0y;            /* la inclinación de referencia, que se adapta */
static float s_mag_prev, s_sacudida, s_giro, s_giro_base;
static bool s_sentir_ok;
static uint32_t s_quieta_desde;
static bool s_pantalla_dormida;
static uint32_t s_avisos_vistos;
static uint32_t s_festejo_hasta;      /* un festejo pendiente, válido hasta acá */

static int s_piel = 1;                /* 0: sin mascota; 1..N_PIELES */
static bool s_piel_leida;

/* --- Utilidades ----------------------------------------------------------- */

static uint32_t ahora(void) { return lv_tick_get(); }
static bool falta(uint32_t t) { return (int32_t)(t - ahora()) > 0; }
static uint32_t azar(uint32_t a, uint32_t b) { return a + esp_random() % (b - a + 1); }
static float azarf(float a, float b) { return a + (b - a) * (float)(esp_random() % 1001) / 1000.0f; }

/* Un largo de la cara del sushi, llevado a la escala de esta piel. */
static lv_coord_t E(float v)
{
    lv_coord_t r = (lv_coord_t)lroundf(v * P->escala / 100.0f);
    return r < 1 ? 1 : r;
}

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

    /* El modo foco manda sobre la hora y las luces: trabajando de noche no
     * tiene sueño, se concentra. */
    if (foco_estado() == FOCO_TRABAJO) return F_CONCENTRADA;
    if (foco_estado() == FOCO_PAUSA)   return F_CONTENTA;

    /* Dos noches distintas. La de dormir es una hora (23 a 7): ahi, con las
     * luces apagadas, se duerme. La de afuera la dice el sol: oscurecio y no
     * hay luz prendida, le da sueño; con una luz prendida sigue contenta, que
     * a las 18:30 de junio la casa esta despierta. Sin el dato del sol (HA
     * caido), la oscuridad es la hora de dormir, como era antes. */
    bool dormir = false;
    time_t t = time(NULL);
    if (t > 1600000000) {
        struct tm tm;
        localtime_r(&t, &tm);
        dormir = tm.tm_hour >= 23 || tm.tm_hour < 7;
    }
    ha_sol_t sol = ha_sol();
    bool oscuro = sol == HA_SOL_NS ? dormir : sol == HA_SOL_ABAJO;
    int luces = ha_luces_encendidas();
    if (ui_power_quiet_now() || (dormir && luces == 0)) return F_DORMIDA;
    if (dormir || (oscuro && luces == 0) || !ha_hay_alguien()) return F_SUENO;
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
    s_incl_x = ux / 0.3f;
    s_incl_y = uy / 0.3f;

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

static void boca_arco(float d, float ancho, bool redonda, int desde, int hasta, float y)
{
    lv_obj_set_size(s_boca, E(d), E(d));
    lv_obj_align(s_boca, LV_ALIGN_CENTER, 0, P->boca_y + E(y));
    lv_obj_set_style_arc_width(s_boca, E(ancho), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_boca, redonda, LV_PART_MAIN);
    lv_arc_set_bg_angles(s_boca, desde, hasta);
}

static void boca_forma(lv_obj_t *o, float w, float h, float y)
{
    lv_obj_set_size(o, E(w), E(h));
    lv_obj_align(o, LV_ALIGN_CENTER, 0, P->boca_y + E(y));
}

/* Las partes que cambian de golpe. */
static void poner_partes(gesto_id_t id)
{
    const gesto_t *g = &GESTO[id];
    for (int i = 0; i < 2; i++) {
        int x = i ? P->ojo_x : -P->ojo_x;
        mostrar(s_ojo[i], g->ojo == OJO_ABIERTO);
        mostrar(s_arco[i], g->ojo == OJO_FELIZ || g->ojo == OJO_CERRADO);
        mostrar(s_espiral[i], g->ojo == OJO_MAREO);
        /* ^ es la mitad de arriba de un círculo y u la de abajo: el círculo
         * se corre para que la raya quede a la altura del ojo. */
        if (g->ojo == OJO_FELIZ) {
            lv_arc_set_bg_angles(s_arco[i], 200, 340);
            lv_obj_align(s_arco[i], LV_ALIGN_CENTER, x, P->ojo_y + E(4));
        } else if (g->ojo == OJO_CERRADO) {
            lv_arc_set_bg_angles(s_arco[i], 20, 160);
            lv_obj_align(s_arco[i], LV_ALIGN_CENTER, x, P->ojo_y - E(4));
        }
        mostrar(s_ceja[i], g->cejas);
        mostrar(s_rubor[i], g->rubor > 0);
        if (g->rubor) {
            lv_obj_set_style_bg_color(s_rubor[i], lv_color_hex(g->rubor > 1 ? P->rubor_fuerte : P->rubor), 0);
            lv_obj_set_style_bg_opa(s_rubor[i], g->rubor > 1 ? LV_OPA_90 : LV_OPA_80, 0);
        }
    }

    mostrar(s_boca, g->boca == BOCA_SONRISA || g->boca == BOCA_GRANDE || g->boca == BOCA_TRISTE);
    mostrar(s_boca_o, g->boca == BOCA_O || g->boca == BOCA_PUNTO);
    mostrar(s_boca_plana, g->boca == BOCA_PLANA);
    switch (g->boca) {
    /* La sonrisa abierta es medio disco: un arco tan ancho como su radio. */
    case BOCA_SONRISA: boca_arco(14, 3, true, 10, 170, 0);   break;
    case BOCA_GRANDE:  boca_arco(18, 9, false, 0, 180, -2);  break;
    case BOCA_TRISTE:  boca_arco(14, 3, true, 190, 350, 8);  break;
    case BOCA_O:       boca_forma(s_boca_o, 7, 9, 2);        break;
    case BOCA_PUNTO:   boca_forma(s_boca_o, 6, 5, 3);        break;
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

/* Lo de a poco: los ojos, hacia dónde miran, el vaivén. Solo se toca LVGL si
 * el pixel cambió: cada llamada invalida su área aunque quede igual. */
static void animar(gesto_id_t id)
{
    const gesto_t *g = &GESTO[id];
    uint32_t t = ahora();
    float mirada = P->mirada;

    /* Parpadeo: cada 2 a 6 s, a veces doble. */
    if (!falta(s_parpadeo_t)) {
        s_parpadeo_hasta = t + 90;
        s_parpadeo_t = t + ((esp_random() % 100) < 15 ? 260 : azar(2200, 6000));
    }
    bool parpadea = falta(s_parpadeo_hasta) && id != F_SORPRESA;

    /* Vistazos a los costados, cada tanto. */
    if (!falta(s_vistazo_prox)) {
        s_vistazo_x = azarf(-0.7f, 0.7f);
        s_vistazo_y = azarf(-0.3f, 0.3f);
        s_vistazo_hasta = t + azar(700, 1600);
        s_vistazo_prox = t + azar(3500, 9000);
    }

    float tw = g->w * P->escala / 100.0f;
    float th = parpadea ? 2 : g->h * P->escala / 100.0f;
    s_w += (tw - s_w) * 0.4f;
    s_h += (th - s_h) * (parpadea ? 0.7f : 0.35f);

    /* Hacia dónde mira, de -1 a 1 en cada eje; después, a px de esta piel. */
    float mx = g->mx / 5.0f, my = g->my / 5.0f;
    if (falta(s_mira_hasta))         { mx = s_mira_x; my = s_mira_y; }
    else if (falta(s_vistazo_hasta)) { mx += s_vistazo_x; my += s_vistazo_y; }
    mx += s_incl_x;
    my += s_incl_y;
    float e = mx * mx + my * my;
    if (e > 1.0f) { float k = 1.0f / sqrtf(e); mx *= k; my *= k; }
    s_ex += (mx * mirada - s_ex) * 0.3f;
    s_ey += (my * mirada - s_ey) * 0.3f;

    lv_coord_t w = (lv_coord_t)lroundf(s_w), h = (lv_coord_t)lroundf(s_h);
    if (w != s_vw || h != s_vh) {
        s_vw = w;
        s_vh = h;
        for (int i = 0; i < 2; i++) lv_obj_set_size(s_ojo[i], w, h);
    }
    /* El brillo se va con el ojo casi cerrado (parpadeo, sueño): el recorte de
     * LVGL es rectangular y quedaría un punto blanco sobre la raya. */
    bool brillo = P->brillo && h >= 8;
    if (brillo != s_vbrillo) {
        s_vbrillo = brillo;
        for (int i = 0; i < 2; i++) {
            mostrar(s_brillo[i][0], brillo);
            mostrar(s_brillo[i][1], brillo);
        }
    }
    lv_coord_t ex = (lv_coord_t)lroundf(s_ex), ey = (lv_coord_t)lroundf(s_ey);
    if (ex != s_vex || ey != s_vey) {
        s_vex = ex;
        s_vey = ey;
        for (int i = 0; i < 2; i++) {
            lv_obj_align(s_ojo[i], LV_ALIGN_CENTER, (i ? P->ojo_x : -P->ojo_x) + ex, P->ojo_y + ey);
        }
    }

    /* Respira: un pixel arriba y abajo cada 4 s; dormida, más hondo y lento.
     * Mareada, además se tambalea de lado a lado. */
    bool dormida = id == F_DORMIDA;
    float fase = 2.0f * (float)M_PI * (float)(t % (dormida ? 6000 : 4000)) / (dormida ? 6000.0f : 4000.0f);
    lv_coord_t vy = (lv_coord_t)lroundf((dormida ? 2.0f : 1.2f) * sinf(fase));
    lv_coord_t vx = 0;
    if (id == F_MAREADA) vx = (lv_coord_t)lroundf(4.0f * sinf(2.0f * (float)M_PI * (float)(t % 700) / 700.0f));
    if (vx != s_vx || vy != s_vy) {
        s_vx = vx;
        s_vy = vy;
        lv_obj_align(s_cara, LV_ALIGN_CENTER, vx, s_dy + vy);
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
    /* Después de avisos(): el aviso de fin del foco llega junto con el
     * festejo, y su reacción (curiosa y feliz) lo pisaría. */
    if (s_festejo_hasta) {
        if (falta(s_festejo_hasta)) momento(F_FELIZ, 3500, F_CONTENTA, 2500);
        s_festejo_hasta = 0;
    }
    sentir();

    gesto_id_t id = gesto_actual();
    if (id != s_dibujado) {
        s_dibujado = id;
        poner_partes(id);
    }
    animar(id);
}

/* --- Construcción --------------------------------------------------------- */

static lv_obj_t *forma(lv_obj_t *p, lv_coord_t w, lv_coord_t h, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

/* Una forma de la cara, centrada en (x, y) respecto del centro de la caja. */
static lv_obj_t *parte(lv_coord_t w, lv_coord_t h, uint32_t color, lv_coord_t x, lv_coord_t y)
{
    lv_obj_t *o = forma(s_cara, w, h, color);
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    return o;
}

static lv_obj_t *arco(lv_coord_t d, lv_coord_t ancho)
{
    lv_obj_t *a = lv_arc_create(s_cara);
    lv_obj_set_size(a, d, d);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_style(a, NULL, LV_PART_INDICATOR);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, ancho, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(C_TINTA), LV_PART_MAIN);
    lv_arc_set_rotation(a, 0);
    return a;
}

void mascota_crear(lv_obj_t *parent, lv_coord_t dy)
{
    if (s_cara) mascota_destruir();
    int piel = mascota_piel();
    P = &PIELES[(piel >= 1 && piel <= N_PIELES ? piel : 1) - 1];
    s_dy = dy;

    s_cara = lv_obj_create(parent);
    lv_obj_remove_style_all(s_cara);
    lv_obj_set_size(s_cara, CARA_W, CARA_H);
    lv_obj_align(s_cara, LV_ALIGN_CENTER, 0, dy);
    lv_obj_clear_flag(s_cara, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    /* El cuerpo ocupa la caja entera: la cara se ubica respecto de su centro. */
    lv_obj_t *cuerpo = lv_img_create(s_cara);
    lv_img_set_src(cuerpo, P->cuerpo);
    lv_obj_center(cuerpo);

    int cx = CARA_W / 2, cy = CARA_H / 2;
    for (int i = 0; i < 2; i++) {
        int x = i ? P->ojo_x : -P->ojo_x, lado = i ? 1 : -1;

        s_rubor[i] = parte(P->rubor_w, P->rubor_h, P->rubor, lado * P->rubor_x, P->rubor_y);

        /* El ojo: un óvalo oscuro. En el sushi, con un brillo grande arriba y
         * uno chico abajo, fijos al ojo; en las ranas, punto liso. */
        s_ojo[i] = parte(E(14), 2, C_TINTA, x, P->ojo_y);
        s_brillo[i][0] = forma(s_ojo[i], 5, 5, C_BRILLO);
        lv_obj_align(s_brillo[i][0], LV_ALIGN_TOP_RIGHT, -2, 2);
        s_brillo[i][1] = forma(s_ojo[i], 2, 2, C_BRILLO);
        lv_obj_align(s_brillo[i][1], LV_ALIGN_BOTTOM_LEFT, 3, -4);

        s_arco[i] = arco(E(16), E(4) < 2 ? 2 : E(4));

        s_espiral[i] = lv_label_create(s_cara);
        lv_obj_set_style_text_font(s_espiral[i],
            P->escala >= 70 ? &lv_font_montserrat_16 : &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(s_espiral[i], lv_color_hex(C_TINTA), 0);
        lv_label_set_text(s_espiral[i], "@");
        lv_obj_align(s_espiral[i], LV_ALIGN_CENTER, x, P->ojo_y);

        /* Cejas de preocupada: la punta de adentro más alta, sobre el ojo. En
         * coordenadas de la caja (la línea queda en 0,0). */
        s_ceja_pts[i][0] = (lv_point_t){ cx + lado * (P->ojo_x + E(10)), cy + P->ojo_y - E(13) };
        s_ceja_pts[i][1] = (lv_point_t){ cx + lado * (P->ojo_x - E(6)),  cy + P->ojo_y - E(18) };
        s_ceja[i] = lv_line_create(s_cara);
        lv_line_set_points(s_ceja[i], s_ceja_pts[i], 2);
        lv_obj_set_style_line_width(s_ceja[i], E(3) < 2 ? 2 : E(3), 0);
        lv_obj_set_style_line_rounded(s_ceja[i], true, 0);
        lv_obj_set_style_line_color(s_ceja[i], lv_color_hex(C_TINTA), 0);
    }

    s_boca = arco(E(14), E(3) < 2 ? 2 : E(3));
    s_boca_o = parte(E(7), E(9), C_TINTA, 0, P->boca_y);
    s_boca_plana = parte(E(10), E(3) < 2 ? 2 : E(3), C_TINTA, 0, P->boca_y + E(2));

    s_gota = parte(8, 10, C_GOTA, P->gota_x, P->gota_y);

    s_cartel = lv_label_create(s_cara);
    lv_obj_set_style_text_color(s_cartel, lv_color_hex(C_CARTEL), 0);
    lv_obj_align(s_cartel, LV_ALIGN_CENTER, P->cartel_x, P->cartel_y);

    /* Arranca con los ojos cerrados y los abre: se despierta al aparecer. */
    s_w = E(14);
    s_h = 2;
    s_ex = s_ey = 0;
    s_vw = s_vh = -1;
    s_vex = s_vey = s_vx = s_vy = LV_COORD_MIN;
    s_vbrillo = true;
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

void mascota_festejar(void)
{
    /* Si no está a la vista (otra tool, la pantalla apagada), espera a que se
     * la mire, pero no más de 5 min: después ya no se entiende por qué. */
    s_festejo_hasta = ahora() + 5 * 60 * 1000;
    if (!s_festejo_hasta) s_festejo_hasta = 1;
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
    s_mira_x = cosf(a);
    s_mira_y = sinf(a);
    s_mira_hasta = ahora() + 2200;
    momento(F_CONTENTA, 2200, F_N, 0);
}

bool mascota_actuar(const char *gesto)
{
    static const char *const NOMBRE[F_N] = {
        [F_NEUTRA] = "neutra", [F_CONTENTA] = "contenta", [F_FELIZ] = "feliz",
        [F_SORPRESA] = "sorpresa", [F_MAREADA] = "mareada", [F_SUENO] = "sueno",
        [F_DORMIDA] = "dormida", [F_PREOCUPADA] = "preocupada", [F_PERDIDA] = "perdida",
        [F_ALERTA] = "alerta", [F_CURIOSA] = "curiosa", [F_CONCENTRADA] = "concentrada",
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

/* --- Elegirla (Ajustes) --------------------------------------------------- */

#define NVS_NS "mascota"

int mascota_pieles(void) { return N_PIELES; }

const char *mascota_piel_nombre(int piel)
{
    if (piel >= 1 && piel <= N_PIELES) return PIELES[piel - 1].nombre;
    return "Apagada";
}

int mascota_piel(void)
{
    if (!s_piel_leida) {
        s_piel_leida = true;
        nvs_handle_t h;
        if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
            uint8_t v;
            if (nvs_get_u8(h, "piel", &v) == ESP_OK && v <= N_PIELES) {
                s_piel = v;
            } else if (nvs_get_u8(h, "on", &v) == ESP_OK && v == 0) {
                s_piel = 0;   /* de cuando era un switch: la habían apagado */
            }
            nvs_close(h);
        }
    }
    return s_piel;
}

void mascota_set_piel(int piel)
{
    if (piel < 0 || piel > N_PIELES) return;
    s_piel = piel;
    s_piel_leida = true;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "piel", (uint8_t)piel);
    nvs_commit(h);
    nvs_close(h);
}

bool mascota_activa(void) { return mascota_piel() != 0; }
