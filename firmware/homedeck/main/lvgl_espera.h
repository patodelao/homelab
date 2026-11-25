/*
 * lvgl_espera.h — Cuánto duerme la tarea de LVGL entre dos vueltas.
 *
 * lv_timer_handler() devuelve los ms que faltan para el próximo timer de LVGL
 * (LV_NO_TIMER_READY, 0xFFFFFFFF, si no hay ninguno), y la tarea duerme eso con
 * vTaskDelay(). Pero vTaskDelay() cuenta en TICKS, no en ms.
 *
 * Eso dejaba la CPU 0 tomada (medido por la consola serie el 25-11-2026): con
 * CONFIG_FREERTOS_HZ=100 un tick son 10 ms y pdMS_TO_TICKS() redondea para
 * abajo, así que cualquier espera de 1 a 9 ms era vTaskDelay(0). Eso no duerme:
 * solo cede la CPU a tareas de igual o mayor prioridad, y la IDLE (prioridad 0)
 * no corría nunca. Con el giro del menú (20 ms), la mascota (33 ms), el
 * refresco y el touch (30 ms), casi siempre falta menos de 10 ms para el
 * próximo timer: LVGL quedaba girando en la CPU 0 y el watchdog de tareas
 * avisaba cada 5 s. Por sí solo no reiniciaba el reloj (el aviso rearma el
 * watchdog): los reinicios de ese día eran otra cosa, ver el README.
 *
 * El ejemplo spi_lcd_touch de ESP-IDF, del que sale bsp.c, tiene el mismo
 * mínimo de 1 ms, pero ahí el tick es de 1 ms (FREERTOS_HZ=1000).
 *
 * Va en un encabezado aparte y sin LVGL para probarlo en el host (test/).
 */
#pragma once

#include <stdint.h>
#include "freertos/FreeRTOS.h"

/* Aunque no haya timers, la tarea vuelve cada medio segundo. */
#define LVGL_ESPERA_MAX_MS 500

/* Los ticks que se le pasan a vTaskDelay() cuando faltan `ms` para el próximo
 * timer de LVGL.
 *
 * Redondea para abajo, como pdMS_TO_TICKS, pero con un piso de 1 tick: así la
 * tarea despierta a tiempo para los timers de 20 y 30 ms (2 y 3 ticks justos),
 * y lo único que se atrasa es lo que pedía menos de un tick, que ahora espera
 * uno entero. Redondear para arriba también evitaba el 0, pero atrasaba hasta
 * 10 ms todo lo demás (31 ms se volvían 40). El piso va en ticks y no en ms,
 * así que vale con cualquier CONFIG_FREERTOS_HZ. */
static inline TickType_t lvgl_ticks_espera(uint32_t ms)
{
    if (ms > LVGL_ESPERA_MAX_MS) ms = LVGL_ESPERA_MAX_MS;
    TickType_t t = pdMS_TO_TICKS(ms);
    return t > 0 ? t : 1;
}
