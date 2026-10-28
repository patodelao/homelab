/*
 * tools.c — Qué herramientas tiene el HomeDeck.
 *
 * Para agregar una: implementá su `const tool_t` en tools/, declarala acá como
 * extern y sumala al array. El orden es el orden del menú.
 */
#include "tool.h"

extern const tool_t tool_casa;      /* resumen de la casa          */
extern const tool_t tool_luces;     /* control de las luces        */
extern const tool_t tool_escenas;   /* escenas de Home Assistant   */
extern const tool_t tool_servidor;  /* salud del Mac mini          */
extern const tool_t tool_pc;        /* apagar el PC de escritorio  */
extern const tool_t tool_ajustes;   /* pantalla, movimiento, red, sistema */
extern const tool_t tool_wifi;      /* elegir red WiFi             */
extern const tool_t tool_wifiscan;  /* escaner, se abre desde Red  */

const tool_t *const g_tools[] = {
    &tool_casa,
    &tool_luces,
    &tool_escenas,
    &tool_servidor,
    &tool_pc,
    &tool_ajustes,
    &tool_wifi,

    /* Oculta: no sale en el menu, la abre la tool Red. */
    &tool_wifiscan,
};

const int g_tools_count = (int)(sizeof(g_tools) / sizeof(g_tools[0]));
