/*
 * modo_juego.h — Con un juego al frente en el PC, el HomeDeck se vuelve su
 * monitor. Ver modo_juego.c.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Arranca el vigilante. Con el lock de LVGL tomado, después del menú. */
void modo_juego_init(void);

#ifdef __cplusplus
}
#endif
