/*
 * buenos_dias.h — El primer despertar de la mañana trae el clima del día.
 * Ver buenos_dias.c.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Arranca el vigilante. Con el lock de LVGL tomado, después del menú. */
void buenos_dias_init(void);

#ifdef __cplusplus
}
#endif
