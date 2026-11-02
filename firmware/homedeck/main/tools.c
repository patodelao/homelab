/*
 * tools.c — Qué herramientas tiene el HomeDeck.
 *
 * Para agregar una: implementá su `const tool_t` en tools/, declarala acá como
 * extern y sumala al array. El orden es el orden del menú.
 */
#include "tool.h"

extern const tool_t tool_casa;      /* la casa y el servidor       */
extern const tool_t tool_luces;     /* control de las luces        */
extern const tool_t tool_escenas;   /* escenas de Home Assistant   */
extern const tool_t tool_foco;      /* trabajo y pausa, con la mascota */
extern const tool_t tool_pc;        /* apagar el PC de escritorio  */
extern const tool_t tool_ajustes;   /* pantalla, movimiento, red, sistema */
extern const tool_t tool_wifi;      /* elegir red WiFi             */
extern const tool_t tool_wifiscan;  /* escaner, se abre desde Red  */
extern const tool_t tool_rendimiento;  /* recursos del PC, desde PC */
extern const tool_t tool_historial;    /* 24 h del servidor, desde Casa */

const tool_t *const g_tools[] = {
    &tool_casa,
    &tool_luces,
    &tool_escenas,
    &tool_foco,
    &tool_pc,
    &tool_ajustes,
    &tool_wifi,

    /* Ocultas: no salen en el menu, las abre otra tool. */
    &tool_wifiscan,      /* desde Red */
    &tool_rendimiento,   /* desde la ficha de PC */
    &tool_historial,     /* desde los aros de Casa */
};

const int g_tools_count = (int)(sizeof(g_tools) / sizeof(g_tools[0]));
