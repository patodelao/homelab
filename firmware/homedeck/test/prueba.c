#include <stdio.h>
#include <string.h>
#include <time.h>
#include "ha_service.h"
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
    printf("\n%s: %d fallas\n", fallas ? "MAL" : "TODO BIEN", fallas);
    return fallas != 0;
}
