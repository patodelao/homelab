/*
 * alert_service.c — Bus de alertas. Ver alert_service.h.
 *
 * Una sola responsabilidad: escuchar `labo/alerta/#` y convertir cada mensaje
 * en una notificación flotante.
 *
 * Hasta el 21-09-2026 también seguía la puerta del refrigerador, de la época en
 * que este código vivía en el minitool: dos suscripciones (una al topic viejo
 * `proyectos/casa/...`), un watchdog y dos funciones públicas que no llamaba
 * nadie, para un nodo que se retiró del home-lab hace meses. Si algún día
 * vuelve, que publique al bus de alertas como todos y no necesita código
 * propio acá: de eso se trata que el bus sea agnóstico.
 */
#include "alert_service.h"
#include "ui_notify.h"
#include "mqtt_hub.h"

#include "esp_log.h"
#include "cJSON.h"

#include <string.h>

static const char *TAG = "alert_svc";

#define ALERT_BUS_FILTER "labo/alerta/#"

static notify_level_t level_from_str(const char *s)
{
    if (!s)                       return NOTIFY_INFO;
    if (strcmp(s, "alarma") == 0) return NOTIFY_ALERT;
    if (strcmp(s, "aviso")  == 0) return NOTIFY_WARNING;
    if (strcmp(s, "ok")     == 0) return NOTIFY_SUCCESS;
    return NOTIFY_INFO;
}

static void alert_bus_cb(const char *topic, int topic_len, const char *data, int data_len, void *arg)
{
    (void)topic; (void)topic_len; (void)arg;

    char buf[192];
    int n = data_len < (int)sizeof(buf) - 1 ? data_len : (int)sizeof(buf) - 1;
    memcpy(buf, data, n);
    buf[n] = '\0';

    cJSON *root = cJSON_Parse(buf);
    if (!root) {
        ESP_LOGW(TAG, "Alerta con JSON inválido: %s", buf);
        return;
    }
    cJSON *jorigen = cJSON_GetObjectItem(root, "origen");
    cJSON *jnivel  = cJSON_GetObjectItem(root, "nivel");
    cJSON *jmsg    = cJSON_GetObjectItem(root, "msg");

    const char *origen = (cJSON_IsString(jorigen)) ? jorigen->valuestring : "Alerta";
    const char *nivel  = (cJSON_IsString(jnivel))  ? jnivel->valuestring  : NULL;
    const char *msg    = (cJSON_IsString(jmsg))    ? jmsg->valuestring    : "";

    ui_notify_push(origen, level_from_str(nivel), msg);
    cJSON_Delete(root);
}

void alert_service_init(void)
{
    static bool started = false;
    if (started) return;
    started = true;

    mqtt_hub_init();
    mqtt_hub_subscribe(ALERT_BUS_FILTER, alert_bus_cb, NULL);
    ESP_LOGI(TAG, "Alertas: escuchando %s", ALERT_BUS_FILTER);
}
