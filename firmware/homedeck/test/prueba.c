#include <stdio.h>
#include <string.h>
#include <time.h>
#include "ha_service.h"
#include "ha_texto.h"
#include "lvgl_espera.h"
#include "mqtt_hub.h"
#include "rele_directo.h"

/* --- el mundo falso: reloj, broker --- */
static int64_t g_us = 1000000;           /* esp_timer: 1 s desde el arranque */
static time_t  g_epoch = 1795390000;     /* la hora "real" */
int64_t esp_timer_get_time(void) { return g_us; }
time_t fake_time(time_t *t) { if (t) *t = g_epoch; return g_epoch; }
static void pasar(int s) { g_us += (int64_t)s * 1000000; g_epoch += s; }

#define MAXS 32
static struct { const char *f; mqtt_hub_cb_t cb; void *arg; } subs[MAXS]; static int nsubs;
void mqtt_hub_subscribe(const char *f, mqtt_hub_cb_t cb, void *arg) { subs[nsubs].f=f; subs[nsubs].cb=cb; subs[nsubs++].arg=arg; }
int mqtt_hub_publish(const char *t, const char *p, int q, bool r) { (void)q;(void)r; printf("    (publica %s = %s)\n", t, p); return 0; }
bool mqtt_hub_connected(void) { return true; }
void rele_directo_init(rele_directo_cb_t cb) { (void)cb; }
void rele_directo_pedir(bool on) { (void)on; }
bool rele_directo_vivo(void) { return false; }

static void llega(const char *topic, const char *payload) {
    for (int i = 0; i < nsubs; i++) if (strcmp(subs[i].f, topic) == 0) {
        subs[i].cb(topic, strlen(topic), payload, strlen(payload), subs[i].arg); return; }
    printf("    !! nadie escucha %s\n", topic);
}

static const char *nombre(ha_pc_apagado_t a) {
    static const char *n[] = {"NADA","ESPERANDO","EN_CURSO","SIN_RESPUESTA","RECHAZADO","CANCELAR_FALLO","NO_ENTENDIDO"};
    return n[a];
}
static int fallas;
static void espero(const char *caso, ha_pc_apagado_t est, int quedan, int gracia) {
    ha_pc_apagado_t a = ha_pc_apagado(); int q = ha_pc_apagado_restante(); int g = ha_pc_gracia();
    int ok = a == est && (quedan < 0 || q == quedan) && (gracia < 0 || g == gracia);
    if (!ok) fallas++;
    printf("%s %-58s estado=%-14s quedan=%-4d gracia=%d\n", ok ? "OK  " : "FALLA", caso, nombre(a), q, g);
}
/* Para lo que se compara como texto: el valor, o un "si"/"no" armado a mano. */
static void texto_ok(const char *caso, const char *got, const char *want) {
    int ok = strcmp(got, want) == 0;
    if (!ok) fallas++;
    if (ok) printf("OK   %-58s %s\n", caso, got);
    else    printf("FALLA %-58s dio \"%s\", se esperaba \"%s\"\n", caso, got, want);
}
static char buf[32];
static const char *cuenta(int fin_en, int gracia) { snprintf(buf, sizeof buf, "%lld:%d", (long long)(g_epoch + fin_en), gracia); return buf; }

int main(void) {
    ha_service_init();
    llega("labo/nodo/pc/estado", "online");

    printf("\n-- Lo de siempre, sin el topic nuevo (agente viejo) --\n");
    ha_pc_apagar(20);
    espero("orden del reloj, sin ack", HA_PC_ESPERANDO, 0, 20);
    llega("labo/nodo/pc/ack", "apagar:ok");
    espero("ack apagar:ok", HA_PC_EN_CURSO, 20, 20);
    pasar(5); espero("5 s despues", HA_PC_EN_CURSO, 15, 20);
    llega("labo/nodo/pc/ack", "cancelar:ok");
    espero("cancelar:ok", HA_PC_NADA, 0, -1);
    llega("labo/nodo/pc/ack", "apagar:ok");
    espero("apagar:ok que pidio HA (no lo esperabamos)", HA_PC_EN_CURSO, 20, 20);
    llega("labo/nodo/pc/ack", "cancelar:ok");
    ha_pc_comando("apagar"); pasar(4);
    espero("orden perdida (sin ack en 3 s)", HA_PC_SIN_RESPUESTA, -1, -1);
    llega("labo/nodo/pc/ack", "cancelar:ok");

    printf("\n-- Con el topic nuevo --\n");
    llega("labo/nodo/pc/ack", "apagar:ok");
    llega("labo/nodo/pc/apagado", cuenta(600, 600));
    espero("HA pide apagar:600 -> gracia real, no 20", HA_PC_EN_CURSO, 600, 600);
    pasar(100); espero("100 s despues", HA_PC_EN_CURSO, 500, 600);
    llega("labo/nodo/pc/ack", "cancelar:ok"); llega("labo/nodo/pc/apagado", "");
    espero("cancelado (ack + retenido vacio)", HA_PC_NADA, 0, -1);

    llega("labo/nodo/pc/apagado", cuenta(250, 600));
    espero("reloj recien arrancado, llega el retenido: 250 de 600", HA_PC_EN_CURSO, 250, 600);
    llega("labo/nodo/pc/apagado", "");
    llega("labo/nodo/pc/apagado", cuenta(-30, 20));
    espero("retenido viejo, que ya paso: se ignora", HA_PC_NADA, 0, -1);
    llega("labo/nodo/pc/apagado", cuenta(900, 20));
    espero("reloj atrasado (falta mas que la gracia): se recorta", HA_PC_EN_CURSO, 20, 20);
    llega("labo/nodo/pc/apagado", "");
    llega("labo/nodo/pc/apagado", "basura");
    espero("payload roto: no inventa una cuenta", HA_PC_NADA, 0, -1);
    llega("labo/nodo/pc/apagado", "123:0");
    espero("gracia 0: no inventa una cuenta", HA_PC_NADA, 0, -1);

    printf("\n-- Orden del reloj con el agente nuevo --\n");
    ha_pc_apagar(300);
    llega("labo/nodo/pc/ack", "apagar:ok"); llega("labo/nodo/pc/apagado", cuenta(300, 300));
    espero("reloj pide 300: ack + retenido coinciden", HA_PC_EN_CURSO, 300, 300);
    llega("labo/nodo/pc/ack", "cancelar:error");
    espero("cancelar:error con cuenta: sigue corriendo", HA_PC_CANCELAR_FALLO, 300, 300);
    llega("labo/nodo/pc/apagado", "");
    espero("vacio no baja un CANCELAR_FALLO (la cuenta es real)", HA_PC_CANCELAR_FALLO, -1, -1);
    llega("labo/nodo/pc/estado", "offline");
    espero("el PC se apago", HA_PC_NADA, 0, -1);

    printf("\n-- Sin hora (SNTP no llego y no habia en NVS) --\n");
    llega("labo/nodo/pc/estado", "online");
    time_t real = g_epoch; g_epoch = 0;
    llega("labo/nodo/pc/apagado", "1795390600:600");
    espero("sin hora: se ignora el retenido", HA_PC_NADA, 0, -1);
    llega("labo/nodo/pc/ack", "apagar:ok");
    espero("...y queda el ack, como antes", HA_PC_EN_CURSO, 20, 20);
    g_epoch = real;

    printf("\n-- El sol --\n");
    { const char *n[] = {"NS","ARRIBA","ABAJO"}; struct { const char *p; ha_sol_t e; } c[] = {
        {NULL, HA_SOL_NS}, {"abajo", HA_SOL_ABAJO}, {"arriba", HA_SOL_ARRIBA},
        {"", HA_SOL_NS}, {"abajo", HA_SOL_ABAJO}, {"basura", HA_SOL_NS} };
      for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        uint32_t g0 = ha_generacion();
        if (c[i].p) llega("labo/estado/sol", c[i].p);
        int ok = ha_sol() == c[i].e; if (!ok) fallas++;
        printf("%s sol <- %-8s -> %-6s (redibuja: %s)\n", ok ? "OK  " : "FALLA",
               c[i].p ? c[i].p : "(nada)", n[ha_sol()], ha_generacion() != g0 ? "si" : "no"); } }
    printf("\n-- El clima (labo/estado/clima) --\n");
    {
        ha_clima_t c; char m[48]; char p[160];
        texto_ok("nunca llego: no hay clima", ha_clima(&c) ? "hay" : "no hay", "no hay");
        uint32_t g0 = ha_generacion();
        snprintf(p, sizeof p, "{\"t\":12.3,\"max\":19,\"min\":8,\"cond\":\"cloudy\",\"lluvia\":\"15:00\",\"ts\":%lld}",
                 (long long)g_epoch - 600);
        llega("labo/estado/clima", p);
        int ok = ha_clima(&c) && c.max == 19 && c.min == 8 && strcmp(c.cond, "cloudy") == 0 &&
                 strcmp(c.lluvia, "15:00") == 0 && c.ts == (uint32_t)(g_epoch - 600) && c.t > 12.2f && c.t < 12.4f;
        if (!ok) fallas++;
        printf("%s %-58s\n", ok ? "OK  " : "FALLA", "payload completo: todos los campos");
        texto_ok("...no pide redibujar", ha_generacion() == g0 ? "no" : "si", "no");
        texto_ok("...vigente (10 min)", ha_clima_vigente(&c, g_epoch) ? "si" : "no", "si");
        ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("...el aviso", m, "Nublado, 12°. Máx 19°. Lluvia 15:00");
        texto_ok("4 h despues ya no sirve", ha_clima_vigente(&c, g_epoch + 4 * 3600) ? "si" : "no", "no");
        texto_ok("reloj 1 h atrasado: sirve", ha_clima_vigente(&c, g_epoch - 3600) ? "si" : "no", "si");
        texto_ok("sin hora: no sirve", ha_clima_vigente(&c, 0) ? "si" : "no", "no");

        snprintf(p, sizeof p, "{\"t\":8.6,\"max\":21,\"min\":3,\"cond\":\"clear-night\",\"lluvia\":\"\",\"ts\":%lld}", (long long)g_epoch);
        llega("labo/estado/clima", p); ha_clima(&c); ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("lluvia vacia: no se nombra", m, "Despejado, 9°. Máx 21°");

        snprintf(p, sizeof p, "{\"t\":-0.4,\"cond\":\"rainy\",\"lluvia\":\"07:00\",\"ts\":%lld}", (long long)g_epoch);
        llega("labo/estado/clima", p); ha_clima(&c); ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("sin max ni min: se omite el max (y -0,4 es 0)", m, "Lluvia, 0°. Lluvia 07:00");

        snprintf(p, sizeof p, "{\"t\":15,\"max\":22,\"cond\":\"tornado\",\"lluvia\":\"pronto\",\"ts\":%lld}", (long long)g_epoch);
        llega("labo/estado/clima", p); ha_clima(&c); ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("cond desconocida y lluvia que no es hora", m, "15°. Máx 22°");

        llega("labo/estado/clima", "{\"max\":30,\"cond\":\"sunny\",\"ts\":1795390000}");
        ha_clima(&c); ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("falta t: se ignora, queda el anterior", m, "15°. Máx 22°");
        llega("labo/estado/clima", "{\"t\":30,\"max\":30,\"cond\":\"sunny\"}");
        ha_clima(&c); ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("falta ts: se ignora", m, "15°. Máx 22°");
        llega("labo/estado/clima", "{\"t\":30,\"max\":30,\"ts\":1795390000}");
        ha_clima(&c); ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("falta cond: se ignora", m, "15°. Máx 22°");
        llega("labo/estado/clima", "basura{");
        ha_clima(&c); ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("basura: queda el anterior", m, "15°. Máx 22°");
        llega("labo/estado/clima", "{\"t\":1e9,\"max\":30,\"cond\":\"sunny\",\"ts\":1795390000}");
        ha_clima(&c); ha_texto_buenos_dias(m, sizeof m, &c);
        texto_ok("t absurda: se ignora", m, "15°. Máx 22°");

        snprintf(p, sizeof p, "{\"t\":-99.4,\"max\":-99,\"min\":-99,\"cond\":\"snowy-rainy\",\"lluvia\":\"23:59\",\"ts\":%lld}", (long long)g_epoch);
        llega("labo/estado/clima", p); ha_clima(&c);
        char largo[96]; ha_texto_buenos_dias(largo, sizeof largo, &c);
        texto_ok("el aviso mas largo cabe en 48", strlen(largo) < 48 ? "cabe" : largo, "cabe");

        llega("labo/estado/clima", "");
        texto_ok("retenido borrado: no hay clima", ha_clima(&c) ? "hay" : "no hay", "no hay");
    }

    printf("\n-- Las horas de juego (labo/estado/juego) --\n");
    {
        int h = -7, s = -7; char b[48];
        texto_ok("nunca llego: no hay dato", ha_juego_tiempo(&h, &s) ? "hay" : "no hay", "no hay");
        uint32_t g0 = ha_generacion();
        llega("labo/estado/juego", "{\"hoy_min\":135,\"semana_min\":540}");
        { bool hay = ha_juego_tiempo(&h, &s); snprintf(b, sizeof b, "%d/%d", hay ? h : -1, s); }
        texto_ok("payload valido", b, "135/540");
        texto_ok("...pide redibujar", ha_generacion() != g0 ? "si" : "no", "si");
        g0 = ha_generacion();
        llega("labo/estado/juego", "{\"hoy_min\":135,\"semana_min\":540}");
        texto_ok("el mismo otra vez: no redibuja", ha_generacion() != g0 ? "si" : "no", "no");
        llega("labo/estado/juego", "{\"hoy_min\":20}");
        llega("labo/estado/juego", "basura");
        llega("labo/estado/juego", "{\"hoy_min\":-5,\"semana_min\":10}");
        llega("labo/estado/juego", "{\"hoy_min\":\"20\",\"semana_min\":10}");
        { bool hay = ha_juego_tiempo(&h, &s); snprintf(b, sizeof b, "%d/%d", hay ? h : -1, s); }
        texto_ok("falta uno, basura, negativo, texto: queda el anterior", b, "135/540");
        texto_ok("...y no redibuja", ha_generacion() != g0 ? "si" : "no", "no");
        llega("labo/estado/juego", "{\"hoy_min\":0,\"semana_min\":0}");
        { bool hay = ha_juego_tiempo(&h, &s); snprintf(b, sizeof b, "%d/%d", hay ? h : -1, s); }
        texto_ok("ceros: es un dato (el lunes temprano)", b, "0/0");
        g0 = ha_generacion();
        llega("labo/estado/juego", "");
        texto_ok("retenido borrado: no hay dato", ha_juego_tiempo(NULL, NULL) ? "hay" : "no hay", "no hay");
        texto_ok("...y redibuja (se saca la linea)", ha_generacion() != g0 ? "si" : "no", "si");

        struct { int min; const char *e; } d[] = {
            {0, "0 min"}, {45, "45 min"}, {59, "59 min"}, {60, "1 h"}, {120, "2 h"},
            {125, "2 h 05"}, {135, "2 h 15"}, {-3, "0 min"} };
        for (unsigned i = 0; i < sizeof d / sizeof d[0]; i++) {
            char caso[40]; snprintf(caso, sizeof caso, "duracion %d min", d[i].min);
            ha_texto_duracion(b, sizeof b, d[i].min); texto_ok(caso, b, d[i].e); }
        struct { int hoy, sem; const char *e; } l[] = {
            {135, 540, "Hoy 2 h 15 \xE2\x80\xA2 sem. 9 h"},
            {45, 50, "Hoy 45 min \xE2\x80\xA2 sem. 50 min"},
            {60, 89, "Hoy 1 h \xE2\x80\xA2 sem. 1 h"},
            {0, 90, "Hoy 0 min \xE2\x80\xA2 sem. 2 h"},
            {30, 569, "Hoy 30 min \xE2\x80\xA2 sem. 9 h"} };
        for (unsigned i = 0; i < sizeof l / sizeof l[0]; i++) {
            char caso[48]; snprintf(caso, sizeof caso, "linea hoy=%d semana=%d", l[i].hoy, l[i].sem);
            ha_texto_juego(b, sizeof b, l[i].hoy, l[i].sem); texto_ok(caso, b, l[i].e); }
    }

    printf("\n-- La espera de la tarea de LVGL (lvgl_espera.h, tick de 10 ms) --\n");
    {
        /* Lo que importa: nunca 0 ticks, porque vTaskDelay(0) no duerme y la
         * IDLE de la CPU 0 no corre. Lo demás, que no se pase del tope. */
        struct { const char *caso; uint32_t ms; TickType_t min, max; } e[] = {
            {"0 ms: un timer ya vencido",            0,          1,  1},
            {"1 ms",                                 1,          1,  1},
            {"9 ms: lo que colgaba el reloj",        9,          1,  1},
            {"10 ms: un tick justo",                 10,         1,  1},
            {"30 ms: el refresco de la pantalla",    30,         3,  3},
            {"500 ms: el tope",                      500,        50, 50},
            {"900 ms: se recorta al tope",           900,        50, 50},
            {"sin timers (LV_NO_TIMER_READY)",       0xFFFFFFFFu, 50, 50} };
        for (unsigned i = 0; i < sizeof e / sizeof e[0]; i++) {
            TickType_t t = lvgl_ticks_espera(e[i].ms);
            int ok = t >= e[i].min && t <= e[i].max;
            if (!ok) fallas++;
            printf("%s %-58s %u ticks\n", ok ? "OK  " : "FALLA", e[i].caso, (unsigned)t);
        }
        unsigned ceros = 0, largos = 0;
        for (uint32_t ms = 0; ms <= 1000; ms++) {
            TickType_t t = lvgl_ticks_espera(ms);
            if (t == 0) ceros++;
            if (t > pdMS_TO_TICKS(LVGL_ESPERA_MAX_MS)) largos++;
        }
        int ok = ceros == 0 && largos == 0;
        if (!ok) fallas++;
        printf("%s %-58s %u en 0, %u sobre el tope\n", ok ? "OK  " : "FALLA",
               "de 0 a 1000 ms, ninguna espera en 0 ticks", ceros, largos);
    }

    printf("\n%s: %d fallas\n", fallas ? "MAL" : "TODO BIEN", fallas);
    return fallas != 0;
}
