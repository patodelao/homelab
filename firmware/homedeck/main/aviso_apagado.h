/*
 * aviso_apagado.h — Un apagado del PC pedido desde otro lado abre la pantalla
 * PC del HomeDeck, con la cuenta y el Cancelar. Ver aviso_apagado.c.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Arranca el vigilante. Con el lock de LVGL tomado, después del menú. */
void aviso_apagado_init(void);

#ifdef __cplusplus
}
#endif
