/*
 * foco.h — El modo foco: un rato de trabajo y después una pausa, como un
 * pomodoro. Ver foco.c.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    FOCO_NADA = 0,
    FOCO_TRABAJO,
    FOCO_PAUSA,
} foco_estado_t;

/* Arranca el vigilante. Con el lock de LVGL tomado. */
void foco_init(void);

/* Empieza un rato de trabajo de 'minutos'. Si ya había uno, lo reemplaza. */
void foco_empezar(int minutos);

/* Corta lo que esté corriendo (trabajo o pausa) y vuelve a FOCO_NADA. */
void foco_terminar(void);

foco_estado_t foco_estado(void);
uint32_t foco_restante_ms(void);   /* de lo que corre ahora; 0 si nada */
uint32_t foco_total_ms(void);      /* lo que dura lo que corre ahora */
int foco_minutos(void);            /* los del trabajo elegido */

/* Cuánto dura la pausa que sigue a un trabajo de 'minutos'. */
int foco_pausa_min(int minutos);

#ifdef __cplusplus
}
#endif
