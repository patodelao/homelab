/*
 * ha_texto.h — Datos de ha_service puestos en palabras, para la pantalla.
 *
 * Funciones puras, sin LVGL ni ESP-IDF: así las pruebas de host (test/) las
 * prueban con el gcc de la máquina, igual que los parsers de ha_service.c. Lo
 * que más se equivoca en estos textos es el borde (0 minutos, una hora justa,
 * un campo que no vino), y eso se ve mejor en una prueba que en la pantalla.
 */
#pragma once

#include <stddef.h>

#include "ha_service.h"

#ifdef __cplusplus
extern "C" {
#endif

/* La condición de HA ("cloudy", "clear-night"...) en una palabra en español
 * ("Nublado", "Despejado"). NULL si no se conoce: quien la usa la omite en vez
 * de mostrar el inglés. */
const char *ha_texto_condicion(const char *cond);

/* El aviso de la mañana: "Nublado, 12°. Máx 19°. Lluvia 15:00". Lo que no vino
 * se omite (sin condición: "12°. Máx 19°"). Cabe en 48 bytes con cualquier
 * dato que pase el parser. */
void ha_texto_buenos_dias(char *out, size_t n, const ha_clima_t *c);

/* Minutos como los de hoy: "45 min", "2 h", "2 h 15", "2 h 05". */
void ha_texto_duracion(char *out, size_t n, int min);

/* La línea de Rendimiento: "Hoy 2 h 15 • sem. 9 h". La semana va en horas
 * redondeadas ("40 min" si no llega a una). El "•" es U+2022: está en las
 * montserrat de LVGL, NO en UI_FONT_TEXT. */
void ha_texto_juego(char *out, size_t n, int hoy_min, int semana_min);

#ifdef __cplusplus
}
#endif
