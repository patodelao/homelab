/*
 * ui_home.h — Pantalla de reposo: hora grande y cómo está la casa.
 *
 * Reemplaza a la cara de reloj del minitool viejo, que arrastraba podómetro,
 * sensores retirados y estado BLE. Acá solo hay lo que este equipo sí sabe:
 * la hora y el resumen de la casa. Un toque vuelve al menú.
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Muestra la pantalla de reposo (la crea si no existía). */
void ui_home_show(void);

/* La oculta y vuelve al menú. */
void ui_home_hide(void);

/* true mientras está visible: el menú lo consulta para no redibujarse debajo. */
bool ui_home_active(void);

#ifdef __cplusplus
}
#endif
