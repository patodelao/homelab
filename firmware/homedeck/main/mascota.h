/*
 * mascota.h — La mascota del HomeDeck: un sushi, una rana sobre un sushi o
 * una rana, a elegir.
 *
 * Vive en la pantalla de reposo. Tiene un ánimo de fondo, que sale de la casa
 * y de la hora (contenta con luces prendidas, perdida sin red, preocupada si
 * el servidor calienta, con sueño de noche), y encima reacciona a lo que el
 * reloj siente: moverlo, sacudirlo, inclinarlo, acariciarlo, un aviso, una luz
 * que se prende. Mientras tanto parpadea, mira para los lados y respira.
 *
 * El cuerpo es una imagen dentro del firmware; la cara son objetos de LVGL
 * chicos encima (ojos, boca, cejas, rubor): cada gesto redibuja solo la
 * mascota, nunca la pantalla entera.
 */
#pragma once

#include <stdbool.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Arma la cara en el centro de 'parent', corrida 'dy' px hacia abajo, y
 * arranca su timer. Una sola a la vez; mascota_destruir la saca. Bajo el lock
 * de LVGL, como todo. */
void mascota_crear(lv_obj_t *parent, lv_coord_t dy);
void mascota_destruir(void);

/* Gestos que le pasa la pantalla que la contiene. */
void mascota_caricia(void);         /* un dedo que la recorre */
void mascota_buenas_noches(void);   /* se acaban de apagar todas las luces */
void mascota_festejar(void);        /* terminó un rato de foco (foco.c) */

/* Algo pasó en ese punto del borde (en grados de LVGL: 0 a las 3, creciendo
 * en el sentido del reloj): lo mira un rato. La pantalla de reposo lo usa
 * cuando se prende una luz, para que mire su arco. */
void mascota_mirar(int grados);

/* Le pone un gesto 4 s, por su nombre ("feliz", "dormida", "perdida"...), para
 * verlo sin esperar a que pase (POST /mascota). false si el nombre no existe o
 * si la mascota no está a la vista. */
bool mascota_actuar(const char *gesto);

/* Ajustes > Pantalla > Mascota: cuál, o ninguna. 0 es "sin mascota" (el
 * reposo vuelve a la hora grande); 1..mascota_pieles() son las mascotas
 * (Sushi, Rana sushi, Completo). Se guarda en NVS; se ve la próxima vez que se
 * arma la cara. */
int mascota_pieles(void);
const char *mascota_piel_nombre(int piel);   /* 0 = "Apagada" */
int mascota_piel(void);
void mascota_set_piel(int piel);
bool mascota_activa(void);                    /* mascota_piel() != 0 */

#ifdef __cplusplus
}
#endif
