/*
 * mascota.h — La cara del HomeDeck.
 *
 * Vive en la pantalla de reposo: la pantalla redonda es su cabeza. Tiene un
 * ánimo de fondo, que sale de la casa y de la hora (contenta con luces
 * prendidas, perdida sin red, preocupada si el servidor calienta, con sueño de
 * noche), y encima reacciona a lo que el reloj siente: moverlo, sacudirlo,
 * inclinarlo, acariciarlo, un aviso, una luz que se prende. Mientras tanto
 * parpadea, mira para los lados y respira.
 *
 * Se dibuja con objetos de LVGL chicos (ojos, pupilas, boca, cejas): cada
 * gesto redibuja solo la cara, nunca la pantalla entera.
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

/* Algo pasó en ese punto del borde (en grados de LVGL: 0 a las 3, creciendo
 * en el sentido del reloj): lo mira un rato. La pantalla de reposo lo usa
 * cuando se prende una luz, para que mire su arco. */
void mascota_mirar(int grados);

/* Le pone un gesto 4 s, por su nombre ("feliz", "dormida", "perdida"...), para
 * verlo sin esperar a que pase (POST /mascota). false si el nombre no existe o
 * si la mascota no está a la vista. */
bool mascota_actuar(const char *gesto);

/* Ajustes > Pantalla > Mascota. Apagada, el reposo vuelve a la hora grande. */
bool mascota_activa(void);
void mascota_set_activa(bool on);

#ifdef __cplusplus
}
#endif
