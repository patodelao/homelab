/*
 * ha_service.c — Estado de la casa por MQTT. Ver ha_service.h.
 */
#include "ha_service.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "mqtt_hub.h"
#include "rele_directo.h"

#include <time.h>
#include "mbedtls/md.h"

/* PC_PERMISO_KEY: la clave con que se firma el permiso para entrar a la sesion
 * del PC (pc/guardia.py). Sin ella el PC igual se enciende, pero pide el PIN. */
#if __has_include("secrets.h")
#include "secrets.h"
#endif

static const char *TAG = "ha";

/* Cada luz: dónde vive en el bus y qué controles admite. El orden debe
 * coincidir con ha_luz_t.
 *
 * La base es el topic SIN el sufijo: de ahí cuelgan <base>/state, <base>/set y
 * la disponibilidad. Las de los puentes del servidor viven en labo/actuador/ y
 * avisan en /avail; la lámpara va por el relé ESP-01S, que es un nodo propio y
 * sigue la convención de los nodos (labo/nodo/rele/..., disponibilidad en
 * /status). Por eso la base va completa y no se arma con un prefijo fijo. */
typedef struct {
    const char *base;
    const char *nombre;
    bool json;          /* true: payload JSON (schema json de HA)
                         * false: texto plano "ON"/"OFF" */
    bool brillo;
    bool color;
    bool temperatura;
} luz_def_t;

static const luz_def_t LUCES[HA_LUZ_COUNT] = {
    [HA_LUZ_AMPOLLETA] = { "labo/actuador/ampolleta", "Ampolleta",    true,  true,  true,  true  },
    [HA_LUZ_PIEZA]     = { "labo/actuador/luz_pieza", "Luz de techo", false, false, false, false },
    [HA_LUZ_TIRA]      = { "labo/actuador/led",       "Tira LED",     true,  true,  true,  false },
    [HA_LUZ_LAMPARA]   = { "labo/nodo/rele",          "Lámpara",      false, false, false, false },
};

static ha_luz_state_t s_luz[HA_LUZ_COUNT];
/* Vencimiento de la última orden a cada luz. Ver espera_abrir(). */
static uint32_t s_luz_vence[HA_LUZ_COUNT];
static ha_servidor_t  s_srv;
static bool s_presencia;
static bool s_pc_on;
static uint32_t s_gen;

/* Apagado pedido desde el reloj. Ver el bloque "El apagado pendiente" en el .h. */
static ha_pc_apagado_t s_pc_apagado;
static int64_t s_pc_t_cmd;      /* ms: cuando se mando la ultima orden */
static int64_t s_pc_t_apagar;   /* ms: cuando el PC confirmo el apagado (0 = ninguno) */
static int s_pc_gracia_s = HA_PC_GRACIA_S;  /* gracia del apagado en curso */

/* Encendido por Wake-on-LAN. Ver el bloque "Encender el PC" en el .h. */
static ha_pc_encender_t s_pc_enc;
static int64_t s_pc_t_enc;      /* ms: ultimo cambio de s_pc_enc */

/* El candado de la sesion. Ver "Bloquear y desbloquear" en el .h. */
static bool s_pc_bloqueado;
static bool s_pc_candado_pide;  /* lo pedido: true = bloquear */
static uint32_t s_pc_candado_vence;

/* La lámpara contesta por el camino directo (ver rele_directo.h). */
static bool s_lampara_directa;

static void cambio(void) { s_gen++; }

static int64_t ahora_ms(void) { return esp_timer_get_time() / 1000; }

/* --- La orden en camino (ver el .h) ------------------------------------------
 * Cada espera es un solo numero: el instante en que vence, en ms, y 0 si no hay
 * ninguna. Es de 32 bits a proposito: la abre la UI y la cierra la tarea de
 * MQTT, y en el ESP32 un int64 no se escribe de una sola vez. Las restas en
 * 32 bits con signo aguantan la vuelta del contador (cada 49 dias). */

static void espera_abrir(uint32_t *vence, uint32_t plazo_ms)
{
    uint32_t v = (uint32_t)ahora_ms() + plazo_ms;
    *vence = v ? v : 1;                  /* 0 significa "ninguna" */
}

static ha_orden_t espera_estado(uint32_t *vence)
{
    if (!*vence) return HA_ORDEN_NADA;
    /* Se evalua al consultar, como el apagado del PC: lo que vence es
     * justamente que no llego nada, asi que no hay evento al que engancharse. */
    int32_t falta = (int32_t)(*vence - (uint32_t)ahora_ms());
    if (falta > 0) return HA_ORDEN_ENVIANDO;
    if (falta > -HA_ORDEN_FALLO_MS) return HA_ORDEN_SIN_RESPUESTA;
    *vence = 0;
    return HA_ORDEN_NADA;
}

/* ---------------------------------------------------------------- utilidades */

/* Los callbacks de MQTT entregan topic y payload SIN terminador, así que todo
 * lo que venga de la red se copia a un buffer propio antes de usarlo. */
static void copiar(char *dst, size_t dst_len, const char *src, int src_len)
{
    int n = (src_len < (int)dst_len - 1) ? src_len : (int)dst_len - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* Devuelve el índice de la luz cuyo topic base es el comienzo del topic, o -1.
 * Se exige la '/' después de la base para que una no se confunda con otra que
 * empiece igual. */
static int luz_por_topic(const char *topic)
{
    for (int i = 0; i < HA_LUZ_COUNT; i++) {
        size_t n = strlen(LUCES[i].base);
        if (strncmp(topic, LUCES[i].base, n) == 0 && topic[n] == '/') return i;
    }
    return -1;
}

/* ------------------------------------------------------------- suscripciones */

/* labo/actuador/<slug>/avail  -> "online" / "offline"
 * labo/nodo/rele/status       -> lo mismo, con Last Will */
static void on_avail(const char *topic, int topic_len,
                     const char *data, int data_len, void *arg)
{
    (void)arg;
    char t[96], d[16];
    copiar(t, sizeof(t), topic, topic_len);
    copiar(d, sizeof(d), data, data_len);
    int i = luz_por_topic(t);
    if (i < 0) return;
    bool online = (strcmp(d, "online") == 0);
    if (s_luz[i].online != online) {
        s_luz[i].online = online;
        cambio();
    }
}

/* labo/actuador/<slug>/state
 *   luz JSON:  {"state":"ON","brightness":180,"color_mode":"rgb","color":{...}}
 *   luz plana: "ON" / "OFF"
 */
static void on_state(const char *topic, int topic_len,
                     const char *data, int data_len, void *arg)
{
    (void)arg;
    char t[96], d[256];
    copiar(t, sizeof(t), topic, topic_len);
    copiar(d, sizeof(d), data, data_len);
    int i = luz_por_topic(t);
    if (i < 0) return;
    ha_luz_state_t *st = &s_luz[i];

    /* El eco: el puente ya hizo lo que se le pidió (o lo que pudo). */
    if (s_luz_vence[i]) { s_luz_vence[i] = 0; cambio(); }

    if (!LUCES[i].json) {
        bool on = (strcmp(d, "ON") == 0);
        if (st->on != on) { st->on = on; cambio(); }
        return;
    }

    cJSON *j = cJSON_Parse(d);
    if (!j) return;

    const cJSON *e = cJSON_GetObjectItem(j, "state");
    if (cJSON_IsString(e)) st->on = (strcmp(e->valuestring, "ON") == 0);

    e = cJSON_GetObjectItem(j, "brightness");
    if (cJSON_IsNumber(e)) st->brillo = (uint8_t)e->valueint;

    e = cJSON_GetObjectItem(j, "color_temp");
    if (cJSON_IsNumber(e)) st->temp_mired = (uint16_t)e->valueint;

    e = cJSON_GetObjectItem(j, "color_mode");
    if (cJSON_IsString(e)) st->modo_color = (strcmp(e->valuestring, "rgb") == 0);

    const cJSON *c = cJSON_GetObjectItem(j, "color");
    if (cJSON_IsObject(c)) {
        const cJSON *r = cJSON_GetObjectItem(c, "r");
        const cJSON *g = cJSON_GetObjectItem(c, "g");
        const cJSON *b = cJSON_GetObjectItem(c, "b");
        if (cJSON_IsNumber(r)) st->r = (uint8_t)r->valueint;
        if (cJSON_IsNumber(g)) st->g = (uint8_t)g->valueint;
        if (cJSON_IsNumber(b)) st->b = (uint8_t)b->valueint;
    }
    cJSON_Delete(j);
    cambio();
}

/* labo/sensor/macmini/<magnitud> -> número en texto */
static void on_sensor(const char *topic, int topic_len,
                      const char *data, int data_len, void *arg)
{
    (void)arg;
    char t[96], d[32];
    copiar(t, sizeof(t), topic, topic_len);
    copiar(d, sizeof(d), data, data_len);
    float v = strtof(d, NULL);

    if      (strstr(t, "/temp"))   s_srv.temp_c = v;
    else if (strstr(t, "/cpu"))    s_srv.cpu_pct = v;
    else if (strstr(t, "/disco"))  s_srv.disco_pct = v;
    else if (strstr(t, "/uptime")) s_srv.encendido_min = (uint32_t)v;
    else return;
    cambio();
}

/* labo/nodo/macmini/status -> "online" / "offline" (con last-will) */
static void on_servidor(const char *topic, int topic_len,
                        const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[16];
    copiar(d, sizeof(d), data, data_len);
    bool online = (strcmp(d, "online") == 0);
    if (s_srv.online != online) { s_srv.online = online; cambio(); }
}

/* labo/estado/presencia -> "on" / "off" (lo publica una automatización de HA) */
static void on_presencia(const char *topic, int topic_len,
                         const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[16];
    copiar(d, sizeof(d), data, data_len);
    bool hay = (strcmp(d, "on") == 0 || strcmp(d, "home") == 0);
    if (s_presencia != hay) { s_presencia = hay; cambio(); }
}

/* labo/estado/sol -> "arriba" / "abajo" (retenido). Otro valor = no se sabe. */
static ha_sol_t s_sol;
static void on_sol(const char *topic, int topic_len,
                   const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[16];
    copiar(d, sizeof(d), data, data_len);
    ha_sol_t sol = strcmp(d, "arriba") == 0 ? HA_SOL_ARRIBA
                 : strcmp(d, "abajo")  == 0 ? HA_SOL_ABAJO : HA_SOL_NS;
    if (s_sol != sol) { s_sol = sol; ESP_LOGI(TAG, "sol: %s", d); cambio(); }
}

/* labo/nodo/pc/estado -> "online" / "offline" (retenido, con Last Will) */
static void on_pc(const char *topic, int topic_len,
                  const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[16];
    copiar(d, sizeof(d), data, data_len);
    bool on = (strcmp(d, "online") == 0);
    if (s_pc_on != on) {
        s_pc_on = on;
        /* Se fue de la red: lo que estuviera pendiente ya ocurrio. */
        if (!on) { s_pc_apagado = HA_PC_NADA; s_pc_t_apagar = 0; s_pc_candado_vence = 0; }
        /* Aparecio: el encendido, venga de donde venga, termino bien. */
        if (on) s_pc_enc = HA_PC_ENC_NADA;
        cambio();
    }
}

/* labo/nodo/pc/ack -> "apagar:ok", "cancelar:ok", "apagar:error", ...
 * Lo publica pc_agente.py al ejecutar cada orden. Es la unica prueba de que la
 * orden llego: sin esto, una orden perdida y una cumplida se ven igual. */
static void on_pc_ack(const char *topic, int topic_len,
                      const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[32];
    copiar(d, sizeof(d), data, data_len);
    ESP_LOGI(TAG, "PC ack: %s", d);

    if (strcmp(d, "apagar:ok") == 0) {
        /* Si no estabamos esperando, este apagado no salio del reloj (lo
         * pidio HA): esos van con la gracia por defecto, y usar la
         * que quedo del ultimo dial dibujaria una cuenta que no existe. */
        if (s_pc_apagado != HA_PC_ESPERANDO) s_pc_gracia_s = HA_PC_GRACIA_S;
        s_pc_apagado = HA_PC_EN_CURSO;
        s_pc_t_apagar = ahora_ms();
        cambio();
    } else if (strcmp(d, "apagar:error") == 0) {
        s_pc_apagado = HA_PC_RECHAZADO;
        s_pc_t_apagar = 0;
        cambio();
    } else if (strncmp(d, "desconocido:", 12) == 0) {
        /* Solo importa si estabamos esperando algo: el agente contesta
         * "desconocido" a cualquier orden rara que pase por el bus, y no
         * queremos que un mensaje ajeno pinte un error en la pantalla. */
        if (s_pc_apagado == HA_PC_ESPERANDO) {
            s_pc_apagado = HA_PC_NO_ENTENDIDO;
            s_pc_t_apagar = 0;
            cambio();
        }
    } else if (strcmp(d, "cancelar:ok") == 0) {
        s_pc_apagado = HA_PC_NADA;
        s_pc_t_apagar = 0;
        cambio();
    } else if (strcmp(d, "cancelar:error") == 0) {
        /* Windows se nego a anular. Si habia una cuenta corriendo, sigue
         * corriendo: el PC se va a apagar igual y hay que seguir mostrandolo.
         * Si no habia ninguna, el "error" solo dice que no habia nada que
         * anular (codigo 1116), y eso no es una falla que mostrar. */
        s_pc_apagado = s_pc_t_apagar ? HA_PC_CANCELAR_FALLO : HA_PC_NADA;
        cambio();
    } else if (strcmp(d, "bloquear:error") == 0) {
        /* Contesto que no pudo: no hay que esperar al plazo para decirlo. */
        if (s_pc_candado_vence && s_pc_candado_pide) {
            espera_abrir(&s_pc_candado_vence, 0);
            cambio();
        }
    }
    /* bloquear:ok no cierra la espera: el bloqueo se confirma cuando el agente
     * lo ve (labo/nodo/pc/bloqueado), y cerrarla antes haria parpadear el
     * boton de vuelta a "Bloquear" durante esos 2 s. probar:ok no se sigue. */
}

/* labo/nodo/pc/apagado -> "<epoch en que se apaga>:<gracia>" (retenido), o
 * vacio si no hay cuenta. Lo publica pc_agente.py desde la version 2026-11-22.
 *
 * Es lo que permite ver la cuenta de un apagado que NO salio del reloj: el ack
 * "apagar:ok" no trae el numero (la gracia de un "apagar:600" pedido desde HA
 * se dibujaba como 20 s), y solo lo recibe quien estaba escuchando en ese
 * momento. Retenido, tambien sobrevive a que el reloj se reinicie a la mitad.
 *
 * Con un agente viejo este topic no llega nunca, y queda andando lo de antes:
 * el ack, con la gracia por defecto. */
static void on_pc_apagado(const char *topic, int topic_len,
                          const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[32];
    copiar(d, sizeof(d), data, data_len);

    long long fin = 0;
    int gracia = 0;
    if (d[0] == '\0' || sscanf(d, "%lld:%d", &fin, &gracia) != 2 || gracia <= 0) {
        /* Sin cuenta: se cancelo, o es el retenido borrado. Solo se baja una
         * cuenta EN_CURSO: un CANCELAR_FALLO sigue corriendo de verdad y lo
         * resuelve el estado del PC al desconectarse. */
        if (s_pc_apagado == HA_PC_EN_CURSO) {
            s_pc_apagado = HA_PC_NADA;
            s_pc_t_apagar = 0;
            cambio();
        }
        return;
    }

    /* El reloj arranca con la hora que guardo en NVS y la corrige al llegar
     * SNTP, asi que un rato puede estar atrasado. Por eso lo que falta se
     * recorta a [0, gracia]: en el peor caso la cuenta empieza llena, nunca
     * mas larga de lo que pidio el PC. */
    time_t ahora = time(NULL);
    if (ahora < 1700000000) return;              /* sin hora: queda el ack */
    long long quedan_s = fin - (long long)ahora;
    if (quedan_s <= 0) return;                   /* una cuenta vieja, que ya paso */
    if (quedan_s > gracia) quedan_s = gracia;

    ESP_LOGI(TAG, "PC: se apaga en %lld s (gracia %d)", quedan_s, gracia);
    s_pc_gracia_s = gracia;
    s_pc_t_apagar = ahora_ms() - (int64_t)(gracia - quedan_s) * 1000;
    if (s_pc_apagado != HA_PC_CANCELAR_FALLO) s_pc_apagado = HA_PC_EN_CURSO;
    cambio();
}

/* labo/nodo/pc/bloqueado -> "ON" / "OFF" (retenido). Lo publica el agente al
 * conectar y cada vez que cambia. */
static void on_pc_bloqueado(const char *topic, int topic_len,
                            const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[8];
    copiar(d, sizeof(d), data, data_len);
    bool b = (strcmp(d, "ON") == 0);
    /* Solo cierra la espera si llego lo pedido: el agente tambien republica el
     * valor viejo (al reconectar), y eso no confirma nada. */
    if (s_pc_candado_vence && b == s_pc_candado_pide) s_pc_candado_vence = 0;
    s_pc_bloqueado = b;
    cambio();
}

/* El monitor de recursos (ver el .h). Va bajo un candado corto, al reves que
 * el resto: trae textos (la app, la GPU) que la UI lee desde otra tarea, y uno
 * copiado a medias se veria como un nombre mezclado. */
static ha_pc_monitor_t s_mon;
static uint32_t s_mon_t;           /* ahora_ms() del ultimo; 0 = nunca */
static portMUX_TYPE s_mon_mux = portMUX_INITIALIZER_UNLOCKED;

static float num_o_nan(const cJSON *j, const char *clave)
{
    const cJSON *e = cJSON_GetObjectItem(j, clave);
    return cJSON_IsNumber(e) ? (float)e->valuedouble : NAN;
}

static int num_o_menos1(const cJSON *j, const char *clave)
{
    const cJSON *e = cJSON_GetObjectItem(j, clave);
    return cJSON_IsNumber(e) ? e->valueint : -1;
}

static void texto_de(const cJSON *j, const char *clave, char *dst, size_t n)
{
    const cJSON *e = cJSON_GetObjectItem(j, clave);
    snprintf(dst, n, "%s", cJSON_IsString(e) ? e->valuestring : "");
}

/* labo/nodo/pc/monitor -> {"cpu":23,"ram":61,...,"fps":144,"app":"..."} */
static void on_pc_monitor(const char *topic, int topic_len,
                          const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[512];
    if (data_len >= (int)sizeof(d)) return;   /* cortado no es JSON */
    copiar(d, sizeof(d), data, data_len);
    cJSON *j = cJSON_Parse(d);
    if (!j) return;

    ha_pc_monitor_t m = {
        .cpu = num_o_nan(j, "cpu"), .cpu_mhz = num_o_nan(j, "cpu_mhz"),
        .ram = num_o_nan(j, "ram"), .ram_usada = num_o_nan(j, "ram_usada"),
        .ram_total = num_o_nan(j, "ram_total"), .disco = num_o_nan(j, "disco"),
        .red_rx = num_o_nan(j, "red_rx"), .red_tx = num_o_nan(j, "red_tx"),
        .gpu = num_o_nan(j, "gpu"), .gpu_temp = num_o_nan(j, "gpu_temp"),
        .vram = num_o_nan(j, "vram"), .vram_total = num_o_nan(j, "vram_total"),
        .fps = num_o_menos1(j, "fps"), .procesos = num_o_menos1(j, "procesos"),
        .encendido_min = num_o_menos1(j, "encendido_min"),
        .rtss = cJSON_IsTrue(cJSON_GetObjectItem(j, "rtss")),
    };
    texto_de(j, "app", m.app, sizeof(m.app));
    texto_de(j, "gpu_nombre", m.gpu_nombre, sizeof(m.gpu_nombre));
    cJSON_Delete(j);

    uint32_t t = (uint32_t)ahora_ms();
    taskENTER_CRITICAL(&s_mon_mux);
    s_mon = m;
    s_mon_t = t ? t : 1;
    taskEXIT_CRITICAL(&s_mon_mux);
    cambio();
}

/* ------------------------------------------------------ el modo juego */

static char s_juego[32];
static portMUX_TYPE s_juego_mux = portMUX_INITIALIZER_UNLOCKED;

/* labo/nodo/pc/juego -> el nombre del juego, o "ninguno". */
static void on_pc_juego(const char *topic, int topic_len,
                        const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[sizeof(s_juego)];
    copiar(d, sizeof(d), data, data_len);
    if (strcmp(d, "ninguno") == 0) d[0] = '\0';
    taskENTER_CRITICAL(&s_juego_mux);
    memcpy(s_juego, d, sizeof(s_juego));
    taskEXIT_CRITICAL(&s_juego_mux);
    ESP_LOGI(TAG, "PC juego: %s", d[0] ? d : "(ninguno)");
    cambio();
}

/* ----------------------------------------------------------- el clima */

static ha_clima_t s_clima;
static bool s_clima_hay;
static portMUX_TYPE s_clima_mux = portMUX_INITIALIZER_UNLOCKED;

/* "HH:MM" de verdad, o nada: lo que se copia va directo al aviso, y un texto
 * raro ahi se leeria como una hora. */
static bool es_hora(const char *s)
{
    return strlen(s) == 5 && s[2] == ':' &&
           s[0] >= '0' && s[0] <= '2' && s[1] >= '0' && s[1] <= '9' &&
           s[3] >= '0' && s[3] <= '5' && s[4] >= '0' && s[4] <= '9';
}

/* labo/estado/clima -> el JSON del .h. Retenido, republicado cada hora.
 *
 * No llama a cambio(): ninguna pantalla lo dibuja, y el aviso que lo usa lo
 * mira solo al despertar. Subir la generacion cada hora repintaria las que
 * si miran ese contador, por nada. */
static void on_clima(const char *topic, int topic_len,
                     const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    if (data_len == 0) {
        /* El retenido borrado: HA dejo de saber el clima. Mejor nada que el
         * ultimo, que puede ser de ayer. */
        taskENTER_CRITICAL(&s_clima_mux);
        s_clima_hay = false;
        taskEXIT_CRITICAL(&s_clima_mux);
        return;
    }
    char d[256];
    if (data_len >= (int)sizeof(d)) return;   /* cortado no es JSON */
    copiar(d, sizeof(d), data, data_len);
    cJSON *j = cJSON_Parse(d);
    if (!j) return;                            /* basura: queda el anterior */

    const cJSON *t = cJSON_GetObjectItem(j, "t");
    const cJSON *cond = cJSON_GetObjectItem(j, "cond");
    const cJSON *ts = cJSON_GetObjectItem(j, "ts");
    /* Los rangos no son de meteorologia: son para que un numero absurdo no
     * llegue al aviso, que tiene 48 caracteres contados. */
    if (!cJSON_IsNumber(t) || !cJSON_IsString(cond) || !cJSON_IsNumber(ts) ||
        fabs(t->valuedouble) >= 100 || ts->valuedouble <= 0 || ts->valuedouble > UINT32_MAX) {
        cJSON_Delete(j);
        return;
    }
    ha_clima_t c = {
        .t = (float)t->valuedouble,
        .max = HA_CLIMA_NS, .min = HA_CLIMA_NS,
        .ts = (uint32_t)ts->valuedouble,
    };
    const cJSON *e = cJSON_GetObjectItem(j, "max");
    if (cJSON_IsNumber(e) && fabs(e->valuedouble) < 100) c.max = (int)lround(e->valuedouble);
    e = cJSON_GetObjectItem(j, "min");
    if (cJSON_IsNumber(e) && fabs(e->valuedouble) < 100) c.min = (int)lround(e->valuedouble);
    snprintf(c.cond, sizeof(c.cond), "%s", cond->valuestring);
    texto_de(j, "lluvia", c.lluvia, sizeof(c.lluvia));
    if (!es_hora(c.lluvia)) c.lluvia[0] = '\0';
    cJSON_Delete(j);

    taskENTER_CRITICAL(&s_clima_mux);
    s_clima = c;
    s_clima_hay = true;
    taskEXIT_CRITICAL(&s_clima_mux);
    ESP_LOGI(TAG, "clima: %s %.1f", c.cond, (double)c.t);
}

/* ------------------------------------------------- las horas de juego */

static int s_juego_hoy, s_juego_semana;
static bool s_juego_hay;
static portMUX_TYPE s_juego_t_mux = portMUX_INITIALIZER_UNLOCKED;

/* labo/estado/juego -> {"hoy_min":135,"semana_min":540} (retenido). Los dos
 * van juntos o ninguno: uno solo dibujaria una linea a medias. */
static void on_juego_tiempo(const char *topic, int topic_len,
                            const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    if (data_len == 0) {
        if (s_juego_hay) {
            taskENTER_CRITICAL(&s_juego_t_mux);
            s_juego_hay = false;
            taskEXIT_CRITICAL(&s_juego_t_mux);
            cambio();
        }
        return;
    }
    char d[96];
    if (data_len >= (int)sizeof(d)) return;
    copiar(d, sizeof(d), data, data_len);
    cJSON *j = cJSON_Parse(d);
    if (!j) return;
    const cJSON *h = cJSON_GetObjectItem(j, "hoy_min");
    const cJSON *s = cJSON_GetObjectItem(j, "semana_min");
    bool ok = cJSON_IsNumber(h) && cJSON_IsNumber(s) &&
              h->valuedouble >= 0 && s->valuedouble >= 0 &&
              h->valuedouble < 1e6 && s->valuedouble < 1e6;
    int hoy = ok ? (int)lround(h->valuedouble) : 0;
    int sem = ok ? (int)lround(s->valuedouble) : 0;
    cJSON_Delete(j);
    if (!ok) return;

    /* Solo si cambio: Rendimiento repinta con cada cambio() y esto lo
     * republica HA aunque sea igual (al reiniciarse, por ejemplo). */
    if (s_juego_hay && hoy == s_juego_hoy && sem == s_juego_semana) return;
    taskENTER_CRITICAL(&s_juego_t_mux);
    s_juego_hoy = hoy;
    s_juego_semana = sem;
    s_juego_hay = true;
    taskEXIT_CRITICAL(&s_juego_t_mux);
    cambio();
}

/* --------------------------------------------- historial del servidor */

static ha_historial_t s_hist[HA_HIST_COUNT];
static bool s_hist_hay[HA_HIST_COUNT];
static portMUX_TYPE s_hist_mux = portMUX_INITIALIZER_UNLOCKED;

/* labo/historial/macmini/<temp|cpu|disco>: el JSON de pi_monitor.py, ~500
 * bytes. Los callbacks de MQTT corren todos en la tarea del cliente, de a uno,
 * así que el buffer puede ser estático: en la pila serían 1 KB más. */
static void on_historial(const char *topic, int topic_len,
                         const char *data, int data_len, void *arg)
{
    (void)arg;
    static const char *NOMBRES[HA_HIST_COUNT] = {"temp", "cpu", "disco"};
    static char d[1024];
    char t[48];
    copiar(t, sizeof(t), topic, topic_len);
    const char *ult = strrchr(t, '/');
    int que = -1;
    for (int i = 0; ult && i < HA_HIST_COUNT; i++) {
        if (strcmp(ult + 1, NOMBRES[i]) == 0) que = i;
    }
    if (que < 0 || data_len >= (int)sizeof(d)) return;
    copiar(d, sizeof(d), data, data_len);
    cJSON *j = cJSON_Parse(d);
    if (!j) return;

    ha_historial_t h = { .min = HA_HIST_SIN_DATO, .max = HA_HIST_SIN_DATO };
    const cJSON *v = cJSON_GetObjectItem(j, "v");
    int n = cJSON_GetArraySize(v);
    /* Si viniera con menos tramos, quedan pegados a la derecha: el último
     * siempre es "ahora". */
    for (int i = 0; i < HA_HIST_TRAMOS; i++) {
        int k = i - (HA_HIST_TRAMOS - n);
        const cJSON *x = (k >= 0) ? cJSON_GetArrayItem(v, k) : NULL;
        h.v[i] = cJSON_IsNumber(x) ? (int16_t)x->valuedouble : HA_HIST_SIN_DATO;
    }
    const cJSON *x = cJSON_GetObjectItem(j, "min");
    if (cJSON_IsNumber(x)) h.min = (int16_t)x->valuedouble;
    x = cJSON_GetObjectItem(j, "max");
    if (cJSON_IsNumber(x)) h.max = (int16_t)x->valuedouble;
    x = cJSON_GetObjectItem(j, "paso_min");
    h.paso_min = cJSON_IsNumber(x) ? (uint16_t)x->valuedouble : 10;
    x = cJSON_GetObjectItem(j, "hasta");
    h.hasta = cJSON_IsNumber(x) ? (uint32_t)x->valuedouble : 0;
    cJSON_Delete(j);

    taskENTER_CRITICAL(&s_hist_mux);
    s_hist[que] = h;
    s_hist_hay[que] = true;
    taskEXIT_CRITICAL(&s_hist_mux);
    cambio();
}

static void enc_pasar(ha_pc_encender_t e)
{
    s_pc_enc = e;
    s_pc_t_enc = ahora_ms();
    cambio();
}

/* labo/nodo/pc/wol -> "enviado", "encendido", "sin_aviso", "ya_encendido".
 * Lo publica script.encender_pc de HA. "encendido" no hace falta seguirlo: la
 * presencia del agente llega por labo/nodo/pc/estado y ya cierra la espera. */
static void on_pc_wol(const char *topic, int topic_len,
                      const char *data, int data_len, void *arg)
{
    (void)arg; (void)topic; (void)topic_len;
    char d[16];
    copiar(d, sizeof(d), data, data_len);
    ESP_LOGI(TAG, "PC wol: %s", d);

    if (strcmp(d, "enviado") == 0) {
        if (!s_pc_on) enc_pasar(HA_PC_ENC_DESPERTANDO);
    } else if (strcmp(d, "sin_aviso") == 0) {
        if (!s_pc_on) enc_pasar(HA_PC_ENC_SIN_AVISO);
    } else if (strcmp(d, "ya_encendido") == 0 || strcmp(d, "encendido") == 0) {
        if (s_pc_enc != HA_PC_ENC_NADA) enc_pasar(HA_PC_ENC_NADA);
    }
}

/* Lo que cuenta el relé por ESP-NOW. Llega cada 15 s aunque no cambie nada,
 * así que solo sube la generación si cambió algo que se ve. */
static void on_directo(rele_directo_aviso_t aviso, bool on)
{
    if (aviso == RELE_DIRECTO_SE_PERDIO) {
        s_lampara_directa = false;
        cambio();
        return;
    }
    ha_luz_state_t *st = &s_luz[HA_LUZ_LAMPARA];
    bool hay = !s_lampara_directa || st->on != on;
    s_lampara_directa = true;
    st->on = on;
    /* Igual que el eco por MQTT: la orden se cumplió. */
    if (aviso == RELE_DIRECTO_CONFIRMA && s_luz_vence[HA_LUZ_LAMPARA]) {
        s_luz_vence[HA_LUZ_LAMPARA] = 0;
        hay = true;
    }
    if (hay) cambio();
}

void ha_service_init(void)
{
    rele_directo_init(on_directo);

    /* Un solo filtro con comodín por familia: el broker manda los retenidos
     * apenas nos suscribimos, así que el estado inicial llega sin pedirlo. */
    mqtt_hub_subscribe("labo/actuador/+/state", on_state, NULL);
    mqtt_hub_subscribe("labo/actuador/+/avail", on_avail, NULL);
    /* La lámpara del escritorio: el relé es un nodo, no un puente (ver LUCES). */
    mqtt_hub_subscribe("labo/nodo/rele/state",  on_state, NULL);
    mqtt_hub_subscribe("labo/nodo/rele/status", on_avail, NULL);
    mqtt_hub_subscribe("labo/sensor/macmini/+", on_sensor, NULL);
    mqtt_hub_subscribe("labo/nodo/macmini/status", on_servidor, NULL);
    mqtt_hub_subscribe("labo/estado/presencia", on_presencia, NULL);
    mqtt_hub_subscribe("labo/estado/sol", on_sol, NULL);
    mqtt_hub_subscribe("labo/nodo/pc/estado", on_pc, NULL);
    mqtt_hub_subscribe("labo/nodo/pc/ack", on_pc_ack, NULL);
    mqtt_hub_subscribe("labo/nodo/pc/apagado", on_pc_apagado, NULL);
    mqtt_hub_subscribe("labo/nodo/pc/wol", on_pc_wol, NULL);
    mqtt_hub_subscribe("labo/nodo/pc/bloqueado", on_pc_bloqueado, NULL);
    mqtt_hub_subscribe("labo/nodo/pc/monitor", on_pc_monitor, NULL);
    mqtt_hub_subscribe("labo/historial/macmini/+", on_historial, NULL);
    mqtt_hub_subscribe("labo/nodo/pc/juego", on_pc_juego, NULL);
    mqtt_hub_subscribe("labo/estado/clima", on_clima, NULL);
    mqtt_hub_subscribe("labo/estado/juego", on_juego_tiempo, NULL);
    ESP_LOGI(TAG, "escuchando la casa");
}

/* -------------------------------------------------------------- consultas */

const char *ha_luz_nombre(ha_luz_t luz)
{
    return (luz < HA_LUZ_COUNT) ? LUCES[luz].nombre : "?";
}

bool ha_luz_tiene_brillo(ha_luz_t luz)
{
    return (luz < HA_LUZ_COUNT) && LUCES[luz].brillo;
}

bool ha_luz_tiene_color(ha_luz_t luz)
{
    return (luz < HA_LUZ_COUNT) && LUCES[luz].color;
}

bool ha_luz_tiene_temperatura(ha_luz_t luz)
{
    return (luz < HA_LUZ_COUNT) && LUCES[luz].temperatura;
}

bool ha_luz_get(ha_luz_t luz, ha_luz_state_t *out)
{
    if (luz >= HA_LUZ_COUNT || !out) return false;
    *out = s_luz[luz];
    return true;
}

ha_orden_t ha_luz_orden(ha_luz_t luz)
{
    if (luz >= HA_LUZ_COUNT) return HA_ORDEN_NADA;
    return espera_estado(&s_luz_vence[luz]);
}

bool ha_luz_alcanzable(ha_luz_t luz)
{
    if (luz >= HA_LUZ_COUNT) return false;
    if (mqtt_hub_connected() && s_luz[luz].online) return true;
    return luz == HA_LUZ_LAMPARA && rele_directo_vivo();
}

int ha_luces_encendidas(void)
{
    int n = 0;
    for (int i = 0; i < HA_LUZ_COUNT; i++)
        if (ha_luz_alcanzable((ha_luz_t)i) && s_luz[i].on) n++;
    return n;
}

bool ha_servidor_get(ha_servidor_t *out)
{
    if (!out) return false;
    *out = s_srv;
    return true;
}

bool ha_hay_alguien(void) { return s_presencia; }
ha_sol_t ha_sol(void) { return s_sol; }

bool ha_pc_monitor_get(ha_pc_monitor_t *out)
{
    if (!out) return false;
    taskENTER_CRITICAL(&s_mon_mux);
    *out = s_mon;
    uint32_t t = s_mon_t;
    taskEXIT_CRITICAL(&s_mon_mux);
    return t && (int32_t)((uint32_t)ahora_ms() - t) < HA_PC_MONITOR_VIGENTE_MS;
}

void ha_pc_monitor_pedir(void)
{
    mqtt_hub_publish("labo/nodo/pc/monitor/ver", "1", 0, false);
}

bool ha_pc_jugando(char *app, size_t n)
{
    char d[sizeof(s_juego)];
    taskENTER_CRITICAL(&s_juego_mux);
    memcpy(d, s_juego, sizeof(d));
    taskEXIT_CRITICAL(&s_juego_mux);
    if (!s_pc_on || !d[0]) return false;
    if (app && n) strlcpy(app, d, n);
    return true;
}

bool ha_clima(ha_clima_t *out)
{
    if (!out) return false;
    taskENTER_CRITICAL(&s_clima_mux);
    bool hay = s_clima_hay;
    if (hay) *out = s_clima;
    taskEXIT_CRITICAL(&s_clima_mux);
    return hay;
}

bool ha_clima_vigente(const ha_clima_t *c, int64_t ahora)
{
    if (!c || ahora < 1700000000) return false;   /* sin hora todavia */
    int64_t edad = ahora - (int64_t)c->ts;
    return edad < HA_CLIMA_VIGENTE_S && edad > -HA_CLIMA_VIGENTE_S;
}

bool ha_juego_tiempo(int *hoy_min, int *semana_min)
{
    taskENTER_CRITICAL(&s_juego_t_mux);
    bool hay = s_juego_hay;
    int hoy = s_juego_hoy, sem = s_juego_semana;
    taskEXIT_CRITICAL(&s_juego_t_mux);
    if (!hay) return false;
    if (hoy_min) *hoy_min = hoy;
    if (semana_min) *semana_min = sem;
    return true;
}

bool ha_historial_get(ha_hist_t que, ha_historial_t *out)
{
    if (!out || que >= HA_HIST_COUNT) return false;
    taskENTER_CRITICAL(&s_hist_mux);
    bool hay = s_hist_hay[que];
    if (hay) *out = s_hist[que];
    taskEXIT_CRITICAL(&s_hist_mux);
    return hay;
}

bool ha_pc_encendido(void) { return s_pc_on; }

void ha_pc_comando(const char *cmd)
{
    if (!cmd) return;
    mqtt_hub_publish("labo/nodo/pc/cmd", cmd, 1, false);
    ESP_LOGI(TAG, "PC: %s", cmd);

    /* Solo estas dos abren una espera. El cancelar tambien: si se perdio, hace
     * falta saberlo justamente ahi, con la cuenta regresiva corriendo. */
    if (strncmp(cmd, "apagar", 6) == 0 || strcmp(cmd, "cancelar") == 0) {
        s_pc_apagado = HA_PC_ESPERANDO;
        s_pc_t_cmd = ahora_ms();
        cambio();
    }
}

void ha_pc_apagar(int segundos)
{
    if (segundos < 5)    segundos = 5;
    if (segundos > 3600) segundos = 3600;
    s_pc_gracia_s = segundos;

    /* Con la gracia de siempre se manda "apagar" a secas, sin el numero. No
     * es cosmetica: un agente viejo -uno que todavia no entienda el formato
     * con dos puntos- contesta "desconocido" y el boton no hace nada. Asi el
     * caso de todos los dias sigue funcionando contra cualquier version, y
     * solo los tiempos a medida piden un agente actualizado. */
    char cmd[24];
    if (segundos == HA_PC_GRACIA_S) {
        snprintf(cmd, sizeof(cmd), "apagar");
    } else {
        snprintf(cmd, sizeof(cmd), "apagar:%d", segundos);
    }
    ha_pc_comando(cmd);
}

int ha_pc_gracia(void) { return s_pc_gracia_s; }

/* Pedido firmado: "<epoch>:<hmac-sha256 de 'pc:<accion>:<epoch>'>", con la
 * clave tal como esta en el archivo. Es el esquema de pc/guardia.py (accion
 * "entrar") y de pc_agente.py ("desbloquear"): el texto cambia por accion, asi
 * un permiso de entrada capturado no sirve para desbloquear. */
#define FIRMA_LEN (16 + 1 + 64 + 1)

static bool firmar(const char *accion, char out[FIRMA_LEN])
{
#ifdef PC_PERMISO_KEY
    time_t ahora = time(NULL);
    if (ahora < 1700000000) {            /* sin hora por SNTP todavia */
        ESP_LOGW(TAG, "%s: sin hora, no hay firma", accion);
        return false;
    }
    char msg[48];
    int n = snprintf(msg, sizeof(msg), "pc:%s:%lld", accion, (long long)ahora);

    unsigned char mac[32];
    const char *clave = PC_PERMISO_KEY;
    if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                        (const unsigned char *)clave, strlen(clave),
                        (const unsigned char *)msg, n, mac) != 0) {
        return false;
    }
    int p = snprintf(out, FIRMA_LEN, "%lld:", (long long)ahora);
    for (int i = 0; i < 32; i++) p += snprintf(out + p, FIRMA_LEN - p, "%02x", mac[i]);
    return true;
#else
    (void)accion; (void)out;
    return false;
#endif
}

/* Publica el permiso de entrada, retenido. Tiene que salir ANTES de despertar
 * el PC: el guardia lo lee al entrar a la sesion, y para entonces el reloj ya
 * no esta mandando nada. */
static bool publicar_permiso(void)
{
    char firma[FIRMA_LEN] = "";   /* sin PC_PERMISO_KEY, GCC no ve que firmar() sale antes */
    if (!firmar("entrar", firma)) return false;
    return mqtt_hub_publish("labo/nodo/pc/permiso", firma, 1, true) >= 0;
}

bool ha_pc_bloqueado(void) { return s_pc_bloqueado; }

void ha_pc_bloquear(void)
{
    s_pc_candado_pide = true;
    espera_abrir(&s_pc_candado_vence, HA_PC_BLOQUEO_TIMEOUT_MS);
    ha_pc_comando("bloquear");
    cambio();
}

bool ha_pc_desbloquear(void)
{
    char firma[FIRMA_LEN] = "";   /* sin PC_PERMISO_KEY, GCC no ve que firmar() sale antes */
    if (!firmar("desbloquear", firma)) return false;
    /* No retenido: es una orden de una vez, y el agente igual rechaza un
     * pedido que ya uso o que tiene mas de 30 s. */
    if (mqtt_hub_publish("labo/nodo/pc/desbloquear", firma, 1, false) < 0) return false;
    ESP_LOGI(TAG, "PC: desbloquear");
    s_pc_candado_pide = false;
    espera_abrir(&s_pc_candado_vence, HA_PC_DESBLOQUEO_TIMEOUT_MS);
    cambio();
    return true;
}

ha_orden_t ha_pc_candado(void) { return espera_estado(&s_pc_candado_vence); }

bool ha_pc_encender(void)
{
    bool permiso = publicar_permiso();
    enc_pasar(HA_PC_ENC_PEDIDO);
    ha_escena("encender_pc");
    return permiso;
}

ha_pc_encender_t ha_pc_encender_estado(void)
{
    /* Igual que el apagado: los vencimientos se evaluan al consultar, porque
     * lo que vence es justamente que no llego nada. */
    int64_t pasado = ahora_ms() - s_pc_t_enc;
    switch (s_pc_enc) {
    case HA_PC_ENC_PEDIDO:
        if (pasado > HA_PC_WOL_ACK_TIMEOUT_MS) {
            return pasado > HA_PC_WOL_ACK_TIMEOUT_MS + HA_PC_WOL_FALLO_MS
                   ? HA_PC_ENC_NADA : HA_PC_ENC_HA_NO_CONTESTO;
        }
        break;
    case HA_PC_ENC_DESPERTANDO:
        if (pasado > HA_PC_WOL_ESPERA_MS) {
            return pasado > HA_PC_WOL_ESPERA_MS + HA_PC_WOL_FALLO_MS
                   ? HA_PC_ENC_NADA : HA_PC_ENC_SIN_AVISO;
        }
        break;
    case HA_PC_ENC_SIN_AVISO:
        if (pasado > HA_PC_WOL_FALLO_MS) return HA_PC_ENC_NADA;
        break;
    default:
        break;
    }
    return s_pc_enc;
}

int ha_pc_encender_segundos(void)
{
    if (ha_pc_encender_estado() != HA_PC_ENC_DESPERTANDO) return 0;
    return (int)((ahora_ms() - s_pc_t_enc) / 1000);
}

ha_pc_apagado_t ha_pc_apagado(void)
{
    /* El vencimiento se evalua al consultar, no con un timer: cuando la orden
     * se pierde no llega nada, asi que no hay evento al que engancharse. */
    if (s_pc_apagado == HA_PC_ESPERANDO &&
        ahora_ms() - s_pc_t_cmd > HA_PC_ACK_TIMEOUT_MS) {
        return HA_PC_SIN_RESPUESTA;
    }
    /* Confirmo, paso la gracia con margen y sigue encendido: tampoco se apago. */
    if ((s_pc_apagado == HA_PC_EN_CURSO || s_pc_apagado == HA_PC_CANCELAR_FALLO) &&
        s_pc_on &&
        ahora_ms() - s_pc_t_apagar > (int64_t)(s_pc_gracia_s + 5) * 1000) {
        return HA_PC_SIN_RESPUESTA;
    }
    return s_pc_apagado;
}

int ha_pc_apagado_restante_ms(void)
{
    if (!s_pc_t_apagar) return 0;
    int64_t quedan = (int64_t)s_pc_gracia_s * 1000 - (ahora_ms() - s_pc_t_apagar);
    return quedan > 0 ? (int)quedan : 0;
}

int ha_pc_apagado_restante(void)
{
    if (!s_pc_t_apagar) return 0;
    int quedan = s_pc_gracia_s - (int)((ahora_ms() - s_pc_t_apagar) / 1000);
    return quedan > 0 ? quedan : 0;
}

uint32_t ha_generacion(void) { return s_gen; }

/* --------------------------------------------------------------- comandos */

static void publicar_set(ha_luz_t luz, const char *payload)
{
    char topic[64];
    snprintf(topic, sizeof(topic), "%s/set", LUCES[luz].base);
    mqtt_hub_publish(topic, payload, 0, false);
    ESP_LOGI(TAG, "%s <- %s", topic, payload);

    espera_abrir(&s_luz_vence[luz], HA_LUZ_ACK_TIMEOUT_MS);
    cambio();
}

void ha_luz_set_on(ha_luz_t luz, bool on)
{
    if (luz >= HA_LUZ_COUNT) return;
    /* La lámpara, además, por el camino directo: si el broker no está, esa
     * es la que llega. La espera la abre publicar_set igual, y la cierra el
     * primero de los dos que confirme. */
    if (luz == HA_LUZ_LAMPARA) rele_directo_pedir(on);
    if (LUCES[luz].json) {
        publicar_set(luz, on ? "{\"state\":\"ON\"}" : "{\"state\":\"OFF\"}");
    } else {
        publicar_set(luz, on ? "ON" : "OFF");
    }
}

void ha_luz_toggle(ha_luz_t luz)
{
    if (luz >= HA_LUZ_COUNT) return;
    /* Se invierte el estado CONFIRMADO, no el pedido: tocar de nuevo mientras
     * dice "enviando" reintenta la misma orden en vez de deshacerla. */
    ha_luz_set_on(luz, !s_luz[luz].on);
}

void ha_luz_set_brillo(ha_luz_t luz, uint8_t brillo)
{
    if (luz >= HA_LUZ_COUNT || !LUCES[luz].brillo) return;
    if (brillo < 1) brillo = 1;
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"state\":\"ON\",\"brightness\":%u}", brillo);
    publicar_set(luz, buf);
}

void ha_luz_set_temperatura(ha_luz_t luz, uint16_t mired)
{
    if (luz >= HA_LUZ_COUNT || !LUCES[luz].temperatura) return;
    if (mired < 153) mired = 153;
    if (mired > 500) mired = 500;
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"state\":\"ON\",\"color_temp\":%u}", mired);
    publicar_set(luz, buf);
}

void ha_luz_set_rgb(ha_luz_t luz, uint8_t r, uint8_t g, uint8_t b)
{
    if (luz >= HA_LUZ_COUNT || !LUCES[luz].color) return;
    char buf[96];
    snprintf(buf, sizeof(buf),
             "{\"state\":\"ON\",\"color\":{\"r\":%u,\"g\":%u,\"b\":%u}}", r, g, b);
    publicar_set(luz, buf);
}

void ha_escena(const char *nombre)
{
    if (!nombre) return;
    mqtt_hub_publish("labo/escena/set", nombre, 0, false);
    ESP_LOGI(TAG, "escena: %s", nombre);
}
