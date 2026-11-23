/*
 * main.c — HomeDeck: el control de casa de escritorio.
 *
 * Arranca hardware, red y la UI, y engancha la capa que habla con la casa
 * (ha_service). Todo lo que muestra viene del broker MQTT del servidor, así
 * que el equipo es un cliente puro: no guarda configuración de la casa ni
 * decide nada por su cuenta.
 */
#include <sys/time.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_sntp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "bsp.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <stdio.h>
#include "ota_server.h"
#include "qmi8658.h"
#include "self_node.h"
#include "alert_service.h"
#include "ui_home.h"
#include "ui_menu.h"
#include "modo_juego.h"
#include "aviso_apagado.h"
#include "buenos_dias.h"
#include "foco.h"
#include "ui_notify.h"
#include "ui_power.h"
#include "ui_rotacion.h"
#include "wifi_manager.h"

static const char *TAG = "homedeck";

/* --- Rescate de arranque ------------------------------------------------------
 *
 * El reloj se actualiza solo por WiFi y el bootloader no tiene vuelta atrás
 * (APP_ROLLBACK está apagado, y prenderlo es cambiar el bootloader, que va por
 * cable). Una imagen que se cuelga al arrancar lo dejaba en un bucle de
 * reinicios, sin OTA y sin forma de arreglarlo sin USB.
 *
 * Así que lo hace la propia aplicación: cuenta las caídas seguidas (pánico o
 * watchdog) en la RAM del RTC, que sobrevive al reinicio, y a la tercera vuelve
 * a la otra ranura, donde está la imagen anterior. Un minuto andando borra la
 * cuenta. Lo que no cubre es una caída ANTES de app_main; esto corre lo primero
 * que puede. */
#define RESCATE_MAGIA   0x48444b31u      /* "HDK1": la RAM del RTC tiene basura al encender */
#define RESCATE_CAIDAS  3
#define RESCATE_SANO_US (60ULL * 1000000ULL)

static RTC_NOINIT_ATTR uint32_t s_rescate_magia;
static RTC_NOINIT_ATTR uint32_t s_rescate_caidas;

static void rescate_sano(void *arg)
{
    (void)arg;
    s_rescate_caidas = 0;
}

static void rescate_de_arranque(void)
{
    esp_reset_reason_t rr = esp_reset_reason();
    bool caida = rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT ||
                 rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT;
    if (s_rescate_magia != RESCATE_MAGIA || !caida) {
        s_rescate_magia = RESCATE_MAGIA;
        s_rescate_caidas = 0;
    }
    if (caida) s_rescate_caidas++;

    if (s_rescate_caidas >= RESCATE_CAIDAS) {
        const esp_partition_t *otra = esp_ota_get_next_update_partition(NULL);
        esp_app_desc_t desc;
        if (otra && esp_ota_get_partition_description(otra, &desc) == ESP_OK) {
            ESP_LOGE(TAG, "%lu caidas seguidas: vuelvo a %s (%s)",
                     (unsigned long)s_rescate_caidas, otra->label, desc.version);
            s_rescate_caidas = 0;
            if (esp_ota_set_boot_partition(otra) == ESP_OK) esp_restart();
        }
        ESP_LOGE(TAG, "%lu caidas seguidas y no hay otra imagen a la que volver",
                 (unsigned long)s_rescate_caidas);
    }

    const esp_timer_create_args_t args = { .callback = rescate_sano, .name = "rescate" };
    esp_timer_handle_t t;
    if (esp_timer_create(&args, &t) == ESP_OK) esp_timer_start_once(t, RESCATE_SANO_US);
}

/* La hora se guarda en NVS cada minuto y se restaura al arrancar: así el reloj
 * no muestra 1970 durante los segundos que tarda en llegar la hora por SNTP,
 * ni queda en blanco si la casa está sin internet. */
static void guardar_hora(void *arg)
{
    (void)arg;
    time_t now = time(NULL);
    if (now < 1600000000) return;          /* todavía no hay hora válida */
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i64(h, "epoch_time", (int64_t)now);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void hora_init(void)
{
    sntp_set_time_sync_notification_cb((sntp_sync_time_cb_t)guardar_hora);

    nvs_handle_t h;
    if (nvs_open("storage", NVS_READONLY, &h) == ESP_OK) {
        int64_t guardado = 0;
        if (nvs_get_i64(h, "epoch_time", &guardado) == ESP_OK &&
            guardado > 1600000000) {
            struct timeval tv = { .tv_sec = (time_t)guardado, .tv_usec = 0 };
            settimeofday(&tv, NULL);
        }
        nvs_close(h);
    }

    const esp_timer_create_args_t args = {
        .callback = &guardar_hora,
        .name = "hora_nvs",
    };
    esp_timer_handle_t t;
    if (esp_timer_create(&args, &t) == ESP_OK) {
        esp_timer_start_periodic(t, 60ULL * 1000000ULL);
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "HomeDeck arrancando");
    rescate_de_arranque();                  /* lo primero: ver el bloque de arriba */

    wifi_manager_init();                   /* NVS + red (aún sin conectar) */

    setenv("TZ", "CLT4CLST,M9.1.0/0,M4.1.0/0", 1);
    tzset();
    hora_init();

    bsp_init();                             /* SPI/LCD + I2C/touch + LVGL */

    if (qmi8658_init() != ESP_OK) {
        ESP_LOGW(TAG, "IMU no disponible: sin despertar por gesto");
    }

    if (bsp_lvgl_lock(-1)) {
        lv_obj_set_style_bg_color(lv_scr_act(), lv_color_hex(0x000814), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(lv_scr_act(), LV_OPA_COVER, LV_PART_MAIN);
        ui_rotacion_init();                 /* el giro guardado, antes de dibujar */
        ui_notify_init();                   /* avisos flotantes            */
        ui_power_init();                    /* apagar pantalla + gesto     */
        create_main_menu();
        modo_juego_init();                  /* juego en el PC -> Rendimiento */
        aviso_apagado_init();               /* apagado pedido por HA -> PC  */
        buenos_dias_init();                 /* el clima, al despertar       */
        foco_init();                        /* el modo foco                */
        bsp_lvgl_unlock();
    }

    /* El OTA va ANTES que MQTT y sin depender de el: si un firmware rompe el
     * cliente MQTT, el equipo tiene que seguir siendo actualizable por WiFi.
     * Es la salida de emergencia; no se cierra con llave. */
    ota_server_start();                     /* actualizar por WiFi         */

    mqtt_hub_init();                        /* cliente MQTT compartido     */
    ha_service_init();                      /* estado de la casa           */
    alert_service_init();                   /* alertas -> avisos en panta. */
    self_node_init();                       /* se publica como un nodo más */

    /* Todas las suscripciones se piden arriba: si alguna no entró en la tabla
     * de mqtt_hub, esa parte de la casa no le llega al reloj. Que se vea. */
    if (mqtt_hub_desbordes() > 0) {
        char m[48];
        snprintf(m, sizeof(m), "%d suscripciones MQTT no entraron", mqtt_hub_desbordes());
        ui_notify_push("HomeDeck", NOTIFY_ALERT, m);
    }

    ESP_LOGI(TAG, "listo");
}
