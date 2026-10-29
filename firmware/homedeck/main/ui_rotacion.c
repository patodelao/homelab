/*
 * ui_rotacion.c — Ver ui_rotacion.h.
 */
#include "ui_rotacion.h"

#include "lvgl.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_system.h"

static const char *TAG = "rotacion";

#define NS  "pantalla"
#define KEY "giro"

static int s_grados;

static int normalizar(int grados)
{
    int g = ((grados % 360) + 360) % 360;
    return ((g + 45) / 90 % 4) * 90;
}

/* LVGL cuenta al reves: LV_DISP_ROT_90 quiere decir "el aparato giro 90° en
 * sentido horario", y entonces dibuja la interfaz 90° en sentido ANTIhorario
 * para compensar. Aca el numero es el giro de la INTERFAZ, que es lo que se
 * elige mirando la pantalla, asi que 90 y 270 se cruzan. */
static lv_disp_rot_t a_lvgl(int grados)
{
    switch (grados) {
    case 90:  return LV_DISP_ROT_270;
    case 180: return LV_DISP_ROT_180;
    case 270: return LV_DISP_ROT_90;
    default:  return LV_DISP_ROT_NONE;
    }
}

/* lv_disp_set_rotation ya invalida la pantalla entera, capas incluidas (el
 * area invalidada es todo el display). La pantalla es cuadrada, asi que nada
 * cambia de tamaño y no hay layout que rehacer. */
static void aplicar(void)
{
    lv_disp_set_rotation(NULL, a_lvgl(s_grados));
}

void ui_rotacion_init(void)
{
    nvs_handle_t h;
    int32_t v = 0;
    if (nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_i32(h, KEY, &v);
        nvs_close(h);
    }
    s_grados = normalizar((int)v);

    /* Si el arranque anterior termino en un panico o un watchdog, este sale
     * derecho. El giro guardado se aplica en cada arranque, asi que si algun
     * dia dibujar girado colgara el reloj, quedaria en un bucle de reinicios
     * sin forma de llegar a Ajustes. No se borra lo guardado: el siguiente
     * reinicio limpio lo vuelve a aplicar. */
    esp_reset_reason_t rr = esp_reset_reason();
    if (s_grados && (rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT ||
                     rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT)) {
        ESP_LOGW(TAG, "el arranque anterior se colgo: arranco sin girar (guardado %d)", s_grados);
        s_grados = 0;
        return;
    }

    if (s_grados) aplicar();
    ESP_LOGI(TAG, "interfaz girada %d grados", s_grados);
}

int ui_rotacion_get(void) { return s_grados; }

void ui_rotacion_set(int grados)
{
    int g = normalizar(grados);
    if (g == s_grados) return;
    s_grados = g;
    aplicar();

    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, KEY, (int32_t)g);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "interfaz girada %d grados", g);
}
