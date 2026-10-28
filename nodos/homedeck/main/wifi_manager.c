/*
 * wifi_manager.c — Wi-Fi STA no bloqueante + SNTP (zona horaria de Chile).
 *
 * Credenciales persistidas en NVS (namespace "cfg", claves "ssid"/"pass"), que
 * es lo que graba la tool Red y lo que manda. Si la NVS está vacía se cae a las
 * credenciales compiladas en secrets.h, igual que los otros dos nodos.
 *
 * Eso último no es un lujo: un borrado de flash deja la NVS en blanco y antes
 * el reloj arrancaba con el menú normal pero sin asociarse a ninguna red, sin
 * MQTT y sin panel web — mudo y sin ninguna señal de qué le pasaba. Con el
 * respaldo compilado, vuelve solo.
 */
#include "wifi_manager.h"

#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_sntp.h"

static const char *TAG = "wifi";

/* Valores por defecto si NVS está vacío (primer arranque o flash borrada).
 * secrets.h no se versiona; sin él el proyecto compila igual, pero con relleno
 * que no conecta a nada y hay que cargar la red a mano en la tool Red. */
#if __has_include("secrets.h")
#  include "secrets.h"
#  define WIFI_SSID_DEFAULT WIFI_SSID
#  define WIFI_PASS_DEFAULT WIFI_PASSWORD
#else
#  warning "Sin main/secrets.h: copialo de secrets.h.example para que el reloj se conecte solo"
#  define WIFI_SSID_DEFAULT "MiRedWiFi"
#  define WIFI_PASS_DEFAULT "mi-clave-wifi"
#endif

#define NVS_NAMESPACE "cfg"

/* --- IP fija en la red de la casa -------------------------------------------
 *
 * El 01-10-2026 un corte de luz dejó el DHCP del router mudo: el reloj se
 * asociaba al WiFi pero nunca recibía IP, y quedó sin MQTT ni OTA hasta que se
 * reinició el router. Con IP fija no depende del DHCP.
 *
 * La .60 está FUERA del rango del DHCP del router (.81-.100), así que nadie más
 * la va a recibir. Solo se aplica si la red se llama como la de la casa (se
 * compara por prefijo, igual que en HA): en otra red, elegida desde la tool
 * Red, sigue por DHCP. Se puede pisar desde secrets.h. */
#ifndef HOME_SSID_PREFIX
#define HOME_SSID_PREFIX "MOVISTAR-31A"
#endif
#ifndef STATIC_IP
#define STATIC_IP      "192.168.1.60"
#endif
#ifndef STATIC_GW
#define STATIC_GW      "192.168.1.1"
#endif
#ifndef STATIC_MASK
#define STATIC_MASK    "255.255.255.0"
#endif
#ifndef STATIC_DNS2
#define STATIC_DNS2    "8.8.8.8"   /* respaldo si el DNS del router falla */
#endif

static esp_netif_t *s_netif = NULL;
static void apply_ip_mode(const char *ssid);

static char s_ssid[WIFI_SSID_MAX + 1] = WIFI_SSID_DEFAULT;
static char s_pass[WIFI_PASS_MAX + 1] = WIFI_PASS_DEFAULT;

static bool s_connected = false;      /* hay IP asignada */
static bool s_should_connect = true;  /* intención del usuario: mantener conexión */
static bool s_sntp_started = false;
static bool s_buscando = false;       /* hay un esp_wifi_connect() en curso */
static uint8_t s_canal = 0;           /* canal del router (NVS "canal"); 0 = nunca */

bool wifi_manager_is_connected(void) { return s_connected; }

int wifi_manager_canal(void) { return s_canal; }

bool wifi_manager_al_canal(void)
{
    if (s_connected) return true;
    if (s_buscando || !s_canal) return false;
    return esp_wifi_set_channel(s_canal, WIFI_SECOND_CHAN_NONE) == ESP_OK;
}

void wifi_manager_despierto(bool si)
{
    /* MIN_MODEM es el ahorro de siempre: ver "Estabilidad con batería" en
     * wifi_manager_init(). */
    esp_wifi_set_ps(si ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM);
}

static void conectar(void)
{
    s_buscando = true;
    esp_wifi_connect();
}

/* Se guarda solo cuando cambia: el router lo cambia al reiniciar, a lo sumo. */
static void recordar_canal(void)
{
    uint8_t prim;
    wifi_second_chan_t sec;
    if (esp_wifi_get_channel(&prim, &sec) != ESP_OK || prim == s_canal) return;
    s_canal = prim;
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        nvs_set_u8(nvs, "canal", s_canal);
        nvs_commit(nvs);
        nvs_close(nvs);
    }
    ESP_LOGI(TAG, "Canal del router: %u", s_canal);
}

bool wifi_manager_should_connect(void) { return s_should_connect; }

void wifi_manager_get_ssid(char *buf, size_t len)
{
    if (buf && len) {
        strlcpy(buf, s_ssid, len);
    }
}

void wifi_manager_get_pass(char *buf, size_t len)
{
    if (buf && len) {
        strlcpy(buf, s_pass, len);
    }
}


static void load_credentials(void)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) return;
    
    size_t len = sizeof(s_ssid);
    nvs_get_str(nvs, "ssid", s_ssid, &len);
    len = sizeof(s_pass);
    nvs_get_str(nvs, "pass", s_pass, &len);
    
    /* Leemos si la última vez lo dejamos conectado (1) o desconectado (0).
     *
     * Si la clave no está, se mantiene el true de arriba: sin nada guardado la
     * intención razonable es conectarse. Antes el defecto era false y una NVS
     * en blanco dejaba al reloj esperando para siempre una orden que nadie iba
     * a dar — arrancaba con el menú normal y sin red, que es de los estados más
     * difíciles de diagnosticar mirando la pantalla. Solo un "desconectar"
     * explícito (autoconnect=0) lo deja apagado. */
    uint8_t auto_conn = 0;
    if (nvs_get_u8(nvs, "autoconnect", &auto_conn) == ESP_OK) {
        s_should_connect = (auto_conn == 1);
    }

    nvs_get_u8(nvs, "canal", &s_canal);

    nvs_close(nvs);
}

static void save_credentials(void)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) {
        ESP_LOGE(TAG, "No se pudo abrir NVS para guardar credenciales");
        return;
    }
    nvs_set_str(nvs, "ssid", s_ssid);
    nvs_set_str(nvs, "pass", s_pass);
    
    /* Guardamos la intención actual del usuario */
    nvs_set_u8(nvs, "autoconnect", s_should_connect ? 1 : 0);
    
    nvs_commit(nvs);
    nvs_close(nvs);
}

static void apply_credentials(void)
{
    wifi_config_t wifi_config = {0};
    strlcpy((char *)wifi_config.sta.ssid, s_ssid, sizeof(wifi_config.sta.ssid));
    strlcpy((char *)wifi_config.sta.password, s_pass, sizeof(wifi_config.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    apply_ip_mode(s_ssid);
}

void wifi_manager_set_credentials(const char *ssid, const char *pass)
{
    if (ssid && ssid[0]) strlcpy(s_ssid, ssid, sizeof(s_ssid));
    if (pass) strlcpy(s_pass, pass, sizeof(s_pass));
    save_credentials();
    apply_credentials();
    ESP_LOGI(TAG, "Credenciales actualizadas (SSID: %s)", s_ssid);

    /* Si el usuario quería estar conectado, reconectar con lo nuevo */
    if (s_should_connect) {
        esp_wifi_disconnect(); /* el evento DISCONNECTED reintenta solo */
    }
}

static void start_sntp_once(void)
{
    if (s_sntp_started) return;
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_init();
    /* Zona horaria de Chile continental */
    setenv("TZ", "CLT4CLST,M9.1.6/23,M4.1.6/23", 1);
    tzset();
    s_sntp_started = true;
}

/* --- Reintento con espera creciente -----------------------------------------
 *
 * Antes se llamaba a esp_wifi_connect() en el acto dentro del propio evento de
 * desconexion. Con el router caido eso es un bucle apretado: desconecta,
 * conecta, falla, desconecta... quemando radio y llenando el log. Encima
 * dispara el "sta is connecting, return error" que se ve al arrancar, porque
 * se pide conectar mientras ya hay un intento en curso.
 *
 * Ahora cada intento se agenda con un timer, y la espera se duplica hasta
 * medio minuto. Al obtener IP vuelve a empezar de cero. */
#define RETRY_MIN_MS   1000
#define RETRY_MAX_MS  30000

static esp_timer_handle_t s_retry_timer = NULL;
static int s_retry_ms = RETRY_MIN_MS;

static void retry_cb(void *arg)
{
    (void)arg;
    if (!s_should_connect) return;
    ESP_LOGI(TAG, "Reintentando conexion Wi-Fi");
    conectar();
}

static void retry_schedule(void)
{
    if (!s_should_connect) return;
    if (!s_retry_timer) {
        const esp_timer_create_args_t args = { .callback = retry_cb, .name = "wifi_retry" };
        if (esp_timer_create(&args, &s_retry_timer) != ESP_OK) return;
    }
    esp_timer_stop(s_retry_timer);
    esp_timer_start_once(s_retry_timer, (uint64_t)s_retry_ms * 1000ULL);

    ESP_LOGI(TAG, "Sin Wi-Fi; proximo intento en %d s", s_retry_ms / 1000);
    s_retry_ms *= 2;
    if (s_retry_ms > RETRY_MAX_MS) s_retry_ms = RETRY_MAX_MS;
}

static void retry_reset(void)
{
    s_retry_ms = RETRY_MIN_MS;
    if (s_retry_timer) esp_timer_stop(s_retry_timer);
}

static void set_dns(esp_netif_dns_type_t type, const char *addr)
{
    esp_netif_dns_info_t dns = {0};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = esp_ip4addr_aton(addr);
    esp_netif_set_dns_info(s_netif, type, &dns);
}

/* Decide IP fija o DHCP según la red configurada, ANTES de conectar. Con el
 * DHCP detenido y la IP cargada, el manejador de ESP-IDF anuncia
 * IP_EVENT_STA_GOT_IP apenas se asocia, igual que con DHCP, así que el resto
 * del firmware no nota la diferencia. */
static void apply_ip_mode(const char *ssid)
{
    if (!s_netif) return;
    if (strncmp(ssid, HOME_SSID_PREFIX, strlen(HOME_SSID_PREFIX)) != 0) {
        /* Solo si lo detuvimos antes (se cambió de red): en INIT lo arranca
         * ESP-IDF solo al asociarse. */
        esp_netif_dhcp_status_t st;
        if (esp_netif_dhcpc_get_status(s_netif, &st) == ESP_OK && st == ESP_NETIF_DHCP_STOPPED) {
            esp_netif_dhcpc_start(s_netif);
        }
        return;
    }
    esp_netif_dhcpc_stop(s_netif);       /* ya detenido -> error inofensivo */
    esp_netif_ip_info_t ip = {0};
    ip.ip.addr      = esp_ip4addr_aton(STATIC_IP);
    ip.gw.addr      = esp_ip4addr_aton(STATIC_GW);
    ip.netmask.addr = esp_ip4addr_aton(STATIC_MASK);
    esp_err_t err = esp_netif_set_ip_info(s_netif, &ip);
    if (err != ESP_OK) {
        /* Mejor una IP del DHCP que ninguna */
        ESP_LOGE(TAG, "No se pudo fijar la IP (%s); vuelvo a DHCP", esp_err_to_name(err));
        esp_netif_dhcpc_start(s_netif);
        return;
    }
    set_dns(ESP_NETIF_DNS_MAIN, STATIC_GW);
    set_dns(ESP_NETIF_DNS_BACKUP, STATIC_DNS2);
    ESP_LOGI(TAG, "Red de la casa: IP fija %s", STATIC_IP);
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_should_connect) conectar();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        s_buscando = false;
        /* Solo reintentar si el usuario quiere seguir conectado, y con espera:
         * insistir sin pausa no acelera nada y deja la radio a full. */
        retry_schedule();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "IP: " IPSTR, IP2STR(&event->ip_info.ip));
        s_connected = true;
        s_buscando = false;
        retry_reset();
        recordar_canal();
        start_sntp_once();
    }
}

void wifi_manager_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    load_credentials();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    apply_credentials();

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL));

    ESP_ERROR_CHECK(esp_wifi_start());

    /* --- Estabilidad con batería ---
     * Con batería, los picos de corriente del WiFi (TX ~400-500 mA de golpe)
     * hacen caer la tensión; si toca el umbral de brownout el S3 se resetea y,
     * como el arranque vuelve a pedir mucha corriente, queda en un loop que solo
     * se sale enchufando el USB (= el síntoma de que se "traba" con batería).
     *   - Bajar la potencia de TX aplana ese pico (en una LAN de casa 11 dBm
     *     sobra; subir si hiciera falta alcance).
     *   - Modem-sleep baja el consumo promedio y deja recuperar la batería
     *     entre ráfagas (agrega ~100 ms de latencia, irrelevante para telemetría).
     * No van con ESP_ERROR_CHECK: si fallan, no vale la pena tirar el arranque. */
    esp_wifi_set_max_tx_power(44);          /* 44 * 0.25 = 11 dBm (default ~20) */
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);

    /* Si en la última sesión el usuario lo dejó conectado, reconectar automáticamente */
    if (s_should_connect) {
        ESP_LOGI(TAG, "Auto-conectando a red guardada: %s", s_ssid);
        /* El propio evento STA_START ya dispara la conexion; pedirla aca
         * tambien es lo que provocaba el "sta is connecting, return error". */
    }
}



void wifi_manager_connect(void)
{
    s_should_connect = true;
    save_credentials(); /* Guardar en memoria estática que queremos auto-conectar */
    ESP_LOGI(TAG, "Conectando a '%s'...", s_ssid);
    retry_reset();
    conectar();
}

void wifi_manager_disconnect(void)
{
    s_should_connect = false;
    save_credentials(); /* Guardar en memoria estática que NO queremos conectar */
    ESP_LOGI(TAG, "Desconectando...");
    esp_wifi_disconnect();
    s_connected = false;
}
