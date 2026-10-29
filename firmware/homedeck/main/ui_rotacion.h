/*
 * ui_rotacion.h — Hacia donde mira la interfaz.
 *
 * El reloj se puede apoyar de cualquier lado (el cable sale por un costado, y
 * segun donde quede el enchufe conviene girarlo), asi que la interfaz entera se
 * gira de a 90°. La rotacion la hace LVGL por software (sw_rotate en bsp.c), y
 * eso es lo que importa: LVGL gira con la misma cuenta lo que dibuja y lo que
 * lee del touch, asi que un toque siempre cae donde se ve el boton.
 *
 * Se elige en Ajustes > Orientacion y se guarda en NVS.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Lee el giro guardado y lo aplica. Llamar una vez, despues de bsp_init y
 * bajo el lock de LVGL, ANTES de armar la interfaz: asi el primer dibujado ya
 * sale derecho. */
void ui_rotacion_init(void);

/* Giro de la interfaz en grados, en sentido horario: 0, 90, 180 o 270. */
int ui_rotacion_get(void);

/* Gira la interfaz y lo guarda. Cualquier valor se lleva al multiplo de 90
 * mas cercano. Bajo el lock de LVGL. */
void ui_rotacion_set(int grados);

#ifdef __cplusplus
}
#endif
