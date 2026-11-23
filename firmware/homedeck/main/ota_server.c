/*
 * ota_server.c — Ver ota_server.h.
 */
#include "ota_server.h"
#include "mqtt_hub.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "bsp.h"
#include "mascota.h"
#include "qmi8658.h"
#include "rele_directo.h"
#include "tool.h"
#include "ui_home.h"
#include "ui_menu.h"
#include "ui_notify.h"
#include "ui_power.h"
#include "wifi_manager.h"

static const char *TAG = "ota";

/* Clave del endpoint. No es un secreto criptográfico: solo evita que un
 * curl distraído contra la IP equivocada reflashee este equipo. El servidor
 * escucha únicamente en la LAN, que es la misma frontera de seguridad que
 * tiene el broker MQTT. */
#define OTA_KEY "homedeck-ota"

/* 4 kB por vuelta: suficiente para que el flash no sea el cuello de botella y
 * poco para el heap. El buffer es estático a propósito: durante un OTA el heap
 * está más ajustado que de costumbre y no es momento de pedir memoria. */
#define CHUNK 4096
static char s_buf[CHUNK];

static httpd_handle_t s_server;

static bool clave_ok(httpd_req_t *req)
{
    char query[96], got[48];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) return false;
    if (httpd_query_key_value(query, "key", got, sizeof(got)) != ESP_OK) return false;
    return strcmp(got, OTA_KEY) == 0;
}

static void ip_actual(char *buf, size_t len)
{
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    if (nif && esp_netif_get_ip_info(nif, &ip) == ESP_OK && ip.ip.addr) {
        snprintf(buf, len, IPSTR, IP2STR(&ip.ip));
    } else {
        snprintf(buf, len, "sin red");
    }
}

/* Página de estado: sirve para confirmar de un vistazo que el equipo está vivo
 * y qué versión corre, sin abrir el monitor serie. */
static esp_err_t raiz_get(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *run = esp_ota_get_running_partition();
    char ip[24], ssid[33] = "";
    ip_actual(ip, sizeof(ip));
    wifi_manager_get_ssid(ssid, sizeof(ssid));

    /* La PSRAM que trae el chip adentro se lee de los eFuse: dice lo que hay
     * aunque no haya arrancado (la fila "memoria" dice si arrancó). esp_chip_info
     * no sirve para esto: en el S3 nunca marca CHIP_FEATURE_EMB_PSRAM. */
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint32_t flash = 0;
    esp_flash_get_size(NULL, &flash);
    uint8_t psram = 0, vendor = 0;
    esp_efuse_read_field_blob(ESP_EFUSE_PSRAM_CAP, &psram, 2);
    esp_efuse_read_field_blob(ESP_EFUSE_PSRAM_VENDOR, &vendor, 2);
    static const char *const PSRAM[] = { "no", "8 MB", "2 MB", "?" };
    char hw[112];
    snprintf(hw, sizeof(hw), "ESP32-S3 rev %d.%d, %d nucleos, flash %lu MB, PSRAM en el chip: %s (vendor %u)",
             chip.revision / 100, chip.revision % 100, chip.cores,
             (unsigned long)(flash >> 20), PSRAM[psram & 3], vendor);

    /* Interna y PSRAM por separado: sumadas, el total escondería que lo que
     * se acaba primero es la interna (LVGL, DMA, pilas). */
    char mem[112];
    int m = snprintf(mem, sizeof(mem), "interna %u kB libres (minimo %u kB)",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
#if CONFIG_SPIRAM
    if (esp_psram_is_initialized()) {
        snprintf(mem + m, sizeof(mem) - m, ", PSRAM %u de %u kB libres",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                 (unsigned)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024));
    } else
#endif
    {
        snprintf(mem + m, sizeof(mem) - m, ", PSRAM sin usar");
    }

    /* Era de 1024 y la pagina ya ocupaba 1000 (23-11-2026): una fila mas y
     * snprintf truncaba, pero n seguia diciendo el largo completo y el envio
     * leia fuera del buffer. Ahora hay holgura y n se recorta igual. */
    char html[2048];
    int n = snprintf(html, sizeof(html),
        "<!doctype html><meta charset=utf-8>"
        "<meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>HomeDeck</title>"
        "<style>body{font-family:system-ui;background:#0A0E12;color:#DDE6F0;"
        "margin:0;padding:24px}h1{color:#8FA8C8;font-size:20px}"
        "td{padding:4px 12px 4px 0}code{background:#1A2733;padding:2px 6px;"
        "border-radius:4px;display:block;margin-top:8px;word-break:break-all}"
        "</style><h1>HomeDeck</h1><table>"
        "<tr><td>version</td><td>%s</td></tr>"
        "<tr><td>compilado</td><td>%s %s</td></tr>"
        "<tr><td>ranura</td><td>%s</td></tr>"
        "<tr><td>red</td><td>%s</td></tr>"
        "<tr><td>ip</td><td>%s</td></tr>"
        "<tr><td>encendido</td><td>%lld min</td></tr>"
        "<tr><td>chip</td><td>%s</td></tr>"
        "<tr><td>memoria</td><td>%s</td></tr>"
        "<tr><td>mqtt</td><td>%s, %d suscripciones sin lugar</td></tr>"
        "</table><p>Actualizar:</p>"
        "<code>curl -X POST --data-binary @build/homedeck.bin "
        "\"http://%s/update?key=CLAVE\"</code>",
        app->version, app->date, app->time,
        run ? run->label : "?", ssid[0] ? ssid : "-", ip,
        (long long)(esp_timer_get_time() / 60000000LL), hw, mem,
        mqtt_hub_connected() ? "conectado" : "sin conexion", mqtt_hub_desbordes(), ip);

    if (n < 0) n = 0;
    if (n >= (int)sizeof(html)) n = sizeof(html) - 1;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, html, n);
}

/* GET /imu: la aceleracion cruda del QMI8658, en g. Existe para diagnosticar la
 * orientacion sin monitor serie: con el reloj parado, el eje que marca ~1 g es
 * el que apunta hacia arriba. El IMU tiene su propio lock en el bus, asi que
 * leerlo desde la tarea del servidor no se pisa con el touch. */
static esp_err_t imu_get(httpd_req_t *req)
{
    float ax = 0, ay = 0, az = 0;
    bool ok = qmi8658_available() && qmi8658_read_accel(&ax, &ay, &az) == ESP_OK;
    char json[96];
    int n = snprintf(json, sizeof(json),
                     "{\"ok\":%s,\"ax\":%.3f,\"ay\":%.3f,\"az\":%.3f}\n",
                     ok ? "true" : "false", ax, ay, az);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json, n);
}

/* POST /imu?key=...&ax=..&ay=..&az=..&ms=..: una aceleracion inventada, en g,
 * durante 'ms' (hasta 10 s). Es para probar lo que reacciona al movimiento
 * -la mascota, el despertar al mover- sin tener el reloj en la mano. */
static esp_err_t imu_post(httpd_req_t *req)
{
    if (!clave_ok(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "clave incorrecta");
        return ESP_FAIL;
    }
    char query[96], v[12];
    float a[3] = { 0, 0, -1 };           /* acostado boca arriba */
    static const char *const EJE[3] = { "ax", "ay", "az" };
    int ms = 1000;
    httpd_req_get_url_query_str(req, query, sizeof(query));
    for (int i = 0; i < 3; i++) {
        if (httpd_query_key_value(query, EJE[i], v, sizeof(v)) == ESP_OK) a[i] = strtof(v, NULL);
    }
    if (httpd_query_key_value(query, "ms", v, sizeof(v)) == ESP_OK) ms = atoi(v);
    if (ms > 10000) ms = 10000;
    qmi8658_fingir_accel(a[0], a[1], a[2], ms);
    return httpd_resp_sendstr(req, "ok\n");
}

/* GET /directo: cómo anda el camino directo a la lámpara (rele_directo.h), la
 * memoria que queda y por qué fue el último reinicio (esp_reset_reason_t).
 * Con ?reafirmar=1 lo recorre entero sin cambiar la luz: le pregunta al relé
 * cómo está y le manda eso mismo como orden. */
static esp_err_t directo_get(httpd_req_t *req)
{
    char query[32], v[4];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "reafirmar", v, sizeof(v)) == ESP_OK) {
        rele_directo_reafirmar();
    }
    char json[768];
    int n = snprintf(json, sizeof(json),
                     "{\"heap\":%lu,\"heap_min\":%lu,\"psram\":%lu,\"reinicio\":%d,\"directo\":",
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned long)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                     (int)esp_reset_reason());
    n += rele_directo_diagnostico(json + n, sizeof(json) - n);
    if (n > (int)sizeof(json) - 3) n = sizeof(json) - 3;
    n += snprintf(json + n, sizeof(json) - n, "}\n");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json, n);
}

/* GET /captura?key=...: la pantalla, en BMP. Para revisar un diseño (o sacar
 * una foto para el README) sin tener el reloj enfrente. Con la clave del OTA:
 * dice lo que hay en pantalla, y eso puede ser la clave del WiFi (tool QR). */
static esp_err_t captura_get(httpd_req_t *req)
{
    if (!clave_ok(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "clave incorrecta");
        return ESP_FAIL;
    }
    const int W = BSP_LCD_H_RES, H = BSP_LCD_V_RES;
    lv_color_t *px = heap_caps_malloc(W * H * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
    if (!px || !bsp_captura(px)) {
        free(px);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "sin memoria para la copia");
        return ESP_FAIL;
    }

    /* BMP de 16 bits (RGB565 con mascaras), de arriba hacia abajo (alto
     * negativo). 240 px * 2 bytes ya es multiplo de 4: las filas no llevan
     * relleno. */
    uint8_t cab[66] = { 'B', 'M' };
    uint32_t datos = W * H * 2;
    #define LE32(o, v) do { uint32_t _v = (v); cab[o] = _v; cab[o + 1] = _v >> 8; \
                            cab[o + 2] = _v >> 16; cab[o + 3] = _v >> 24; } while (0)
    LE32(2, sizeof(cab) + datos);
    LE32(10, sizeof(cab));
    LE32(14, 40);
    LE32(18, W);
    LE32(22, (uint32_t)-H);
    cab[26] = 1;                  /* planos */
    cab[28] = 16;                 /* bits por pixel */
    cab[30] = 3;                  /* BI_BITFIELDS */
    LE32(34, datos);
    LE32(54, 0xF800);             /* rojo */
    LE32(58, 0x07E0);             /* verde */
    LE32(62, 0x001F);             /* azul */
    #undef LE32

    httpd_resp_set_type(req, "image/bmp");
    esp_err_t err = httpd_resp_send_chunk(req, (const char *)cab, sizeof(cab));
    uint8_t fila[BSP_LCD_H_RES * 2];
    for (int y = 0; y < H && err == ESP_OK; y++) {
        /* En memoria van como al panel, el byte alto primero; BMP los quiere al
         * reves. */
        const uint8_t *src = (const uint8_t *)&px[y * W];
        for (int i = 0; i < W * 2; i += 2) { fila[i] = src[i + 1]; fila[i + 1] = src[i]; }
        err = httpd_resp_send_chunk(req, (const char *)fila, sizeof(fila));
    }
    free(px);
    if (err == ESP_OK) err = httpd_resp_send_chunk(req, NULL, 0);
    return err;
}

/* POST /toque?key=...&x=..&y=..[&x2=..&y2=..][&ms=..]: un dedo simulado (ver
 * bsp_toque_simulado). Con /captura alcanza para recorrer la interfaz desde la
 * computadora. Sin x2/y2 es un toque de 90 ms en (x,y). */
static esp_err_t toque_post(httpd_req_t *req)
{
    if (!clave_ok(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "clave incorrecta");
        return ESP_FAIL;
    }
    char query[96], v[8];
    httpd_req_get_url_query_str(req, query, sizeof(query));
    int x = -1, y = -1, x2, y2, ms = 90;
    if (httpd_query_key_value(query, "x", v, sizeof(v)) == ESP_OK) x = atoi(v);
    if (httpd_query_key_value(query, "y", v, sizeof(v)) == ESP_OK) y = atoi(v);
    if (x < 0 || y < 0 || x >= BSP_LCD_H_RES || y >= BSP_LCD_V_RES) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "falta x,y dentro de la pantalla");
        return ESP_FAIL;
    }
    x2 = x; y2 = y;
    if (httpd_query_key_value(query, "x2", v, sizeof(v)) == ESP_OK) x2 = atoi(v);
    if (httpd_query_key_value(query, "y2", v, sizeof(v)) == ESP_OK) y2 = atoi(v);
    if (httpd_query_key_value(query, "ms", v, sizeof(v)) == ESP_OK) ms = atoi(v);
    if (ms > 3000) ms = 3000;
    bsp_toque_simulado(x, y, x2, y2, ms);
    return httpd_resp_sendstr(req, "ok\n");
}

/* La piel por su nombre, como sale en Ajustes pero sin mayusculas y con "_"
 * por los espacios ("rana_sushi"). -1 si no hay. */
static int piel_por_nombre(const char *n)
{
    for (int i = 0; i <= mascota_pieles(); i++) {
        const char *p = mascota_piel_nombre(i);
        size_t k = 0;
        while (p[k] && n[k] && tolower((unsigned char)p[k]) == (n[k] == '_' ? ' ' : tolower((unsigned char)n[k]))) k++;
        if (!p[k] && !n[k]) return i;
    }
    return -1;
}

/* POST /mascota?key=...&gesto=nombre&piel=nombre: le pone ese gesto 4 s (ver
 * mascota.h), para ver cada cara sin esperar a que el servidor caliente o se
 * corte la red; y/o cambia de mascota (sushi, rana_sushi, completo, apagada), como
 * en Ajustes: queda guardado. Para el gesto, la mascota tiene que estar a la
 * vista: antes, POST /abrir?tool=reposo. */
static esp_err_t mascota_post(httpd_req_t *req)
{
    if (!clave_ok(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "clave incorrecta");
        return ESP_FAIL;
    }
    char query[96], gesto[16] = "", piel[16] = "";
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        httpd_query_key_value(query, "gesto", gesto, sizeof(gesto));
        httpd_query_key_value(query, "piel", piel, sizeof(piel));
    }
    int nueva = piel[0] ? piel_por_nombre(piel) : -1;
    if (piel[0] && nueva < 0) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no hay esa mascota");
        return ESP_FAIL;
    }
    if (!bsp_lvgl_lock(1000)) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "LVGL ocupado");
        return ESP_FAIL;
    }
    ui_power_wake();
    bool ok = true;
    if (nueva >= 0) {
        mascota_set_piel(nueva);
        /* Si el reposo esta a la vista, se rearma con la nueva. */
        if (ui_home_active()) { ui_home_hide(); ui_home_show(); }
    }
    if (gesto[0]) ok = mascota_actuar(gesto);
    bsp_lvgl_unlock();
    if (!ok) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no hay ese gesto, o la mascota no esta a la vista");
        return ESP_FAIL;
    }
    return httpd_resp_sendstr(req, "ok\n");
}

/* POST /abrir?key=...&tool=Nombre: abre una tool por su nombre, como si se la
 * hubiera elegido en el menu. Para llegar a una pantalla sin dar toques a
 * ciegas: el anillo del menu cambia de orden y un toque mal puesto en Luces o
 * Escenas prende cosas de verdad (README, "Ver y tocar la pantalla").
 * tool=reposo muestra la pantalla de reposo, la de la mascota. */
static esp_err_t abrir_post(httpd_req_t *req)
{
    if (!clave_ok(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "clave incorrecta");
        return ESP_FAIL;
    }
    char query[96], nombre[24] = "";
    const tool_t *t = NULL;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "tool", nombre, sizeof(nombre)) == ESP_OK) {
        for (int i = 0; i < g_tools_count; i++) {
            if (strcasecmp(g_tools[i]->name, nombre) == 0) t = g_tools[i];
        }
    }
    /* "reposo" no es una tool, pero es la pantalla de la mascota. */
    bool reposo = strcasecmp(nombre, "reposo") == 0;
    if (!t && !reposo) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no hay una tool con ese nombre");
        return ESP_FAIL;
    }
    if (!bsp_lvgl_lock(1000)) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "LVGL ocupado");
        return ESP_FAIL;
    }
    ui_power_wake();
    if (reposo) {
        ui_home_show();
    } else {
        if (ui_home_active()) ui_home_hide();
        ui_menu_open_tool(t);
    }
    bsp_lvgl_unlock();
    return httpd_resp_sendstr(req, "ok\n");
}

static void reiniciar_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1200));   /* que el curl alcance a leer la respuesta */
    esp_restart();
}

static esp_err_t update_post(httpd_req_t *req)
{
    if (!clave_ok(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "clave incorrecta");
        return ESP_FAIL;
    }

    const esp_partition_t *destino = esp_ota_get_next_update_partition(NULL);
    if (!destino) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "sin particion OTA");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "recibiendo firmware (%d bytes) hacia %s",
             req->content_len, destino->label);
    ui_notify_push("HomeDeck", NOTIFY_WARNING, "Actualizando firmware");

    esp_ota_handle_t h = 0;
    if (esp_ota_begin(destino, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no se pudo empezar");
        return ESP_FAIL;
    }

    int total = req->content_len, falta = total, ultimo_log = 0;
    while (falta > 0) {
        int leido = httpd_req_recv(req, s_buf, falta < CHUNK ? falta : CHUNK);
        if (leido == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (leido <= 0) {
            ESP_LOGE(TAG, "subida cortada (faltaban %d bytes)", falta);
            esp_ota_abort(h);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "subida cortada");
            return ESP_FAIL;
        }
        if (esp_ota_write(h, s_buf, leido) != ESP_OK) {
            esp_ota_abort(h);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "error escribiendo");
            return ESP_FAIL;
        }
        falta -= leido;

        int hecho = total - falta;
        if (hecho - ultimo_log >= 256 * 1024) {
            ultimo_log = hecho;
            ESP_LOGI(TAG, "OTA %d/%d kB", hecho / 1024, total / 1024);
        }
    }

    /* esp_ota_end valida el binario entero: si la subida llegó corrupta, acá
     * se entera y el equipo sigue arrancando el firmware viejo. */
    if (esp_ota_end(h) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "firmware invalido");
        return ESP_FAIL;
    }
    if (esp_ota_set_boot_partition(destino) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no se pudo activar");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "firmware aplicado, reiniciando");
    httpd_resp_sendstr(req, "OK, reiniciando\n");
    xTaskCreate(reiniciar_task, "ota_restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

void ota_server_start(void)
{
    if (s_server) return;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 12;  /* 8 por defecto, y ya son 8 */
    cfg.stack_size = 8192;      /* los 4 kB por defecto no alcanzan para el OTA */
    cfg.recv_wait_timeout = 20; /* subir 1,4 MB por WiFi flojo tarda */
    cfg.send_wait_timeout = 20;

    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "no se pudo levantar el servidor HTTP");
        s_server = NULL;
        return;
    }

    httpd_uri_t raiz = { .uri = "/", .method = HTTP_GET, .handler = raiz_get };
    httpd_uri_t upd  = { .uri = "/update", .method = HTTP_POST, .handler = update_post };
    httpd_uri_t imu  = { .uri = "/imu", .method = HTTP_GET, .handler = imu_get };
    httpd_uri_t dir  = { .uri = "/directo", .method = HTTP_GET, .handler = directo_get };
    httpd_uri_t cap  = { .uri = "/captura", .method = HTTP_GET, .handler = captura_get };
    httpd_uri_t toq  = { .uri = "/toque", .method = HTTP_POST, .handler = toque_post };
    httpd_uri_t abr  = { .uri = "/abrir", .method = HTTP_POST, .handler = abrir_post };
    httpd_uri_t imuf = { .uri = "/imu", .method = HTTP_POST, .handler = imu_post };
    httpd_uri_t masc = { .uri = "/mascota", .method = HTTP_POST, .handler = mascota_post };
    httpd_register_uri_handler(s_server, &raiz);
    httpd_register_uri_handler(s_server, &upd);
    httpd_register_uri_handler(s_server, &imu);
    httpd_register_uri_handler(s_server, &dir);
    httpd_register_uri_handler(s_server, &cap);
    httpd_register_uri_handler(s_server, &toq);
    httpd_register_uri_handler(s_server, &abr);
    httpd_register_uri_handler(s_server, &imuf);
    httpd_register_uri_handler(s_server, &masc);

    ESP_LOGI(TAG, "OTA escuchando en el puerto 80 (POST /update?key=...)");
}

bool ota_server_running(void) { return s_server != NULL; }
