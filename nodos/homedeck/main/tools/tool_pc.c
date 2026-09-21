/*
 * tool_pc.c — Apagar el PC de escritorio desde el reloj.
 *
 * El estado no es un ping: el PC corre pc_agente.py, que publica su presencia
 * con Last Will. Tras "Apagar", Windows deja la placa de red respondiendo pings
 * un buen rato, asi que un ping mentiria varios minutos; el Last Will avisa en
 * segundos.
 *
 * El apagado pide confirmacion y ademas sale con la gracia de HA_PC_GRACIA_S
 * del lado del PC. Dos frenos para lo mismo: esto es una pantalla tactil que
 * vive sobre el escritorio, y un roce no puede costarte lo que estabas
 * haciendo. Mientras corre la cuenta regresiva aparece "Cancelar".
 *
 * Nada de lo que se ve aca se da por hecho: la pantalla refleja el ack que
 * manda el agente, no la orden que mando el reloj. Antes decia "Apagando en
 * 20 s" apenas se tocaba el boton, y con el ACL del broker eso paso a ser una
 * mentira posible — a un PC sin credenciales la orden no le llega y el broker
 * no devuelve ningun error. Ahora, si nadie contesta, lo dice.
 *
 * El apagado pendiente vive en ha_service, no aca: salir al menu y volver
 * durante la cuenta regresiva no puede hacerte perder el boton de cancelar.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_notify.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <stdio.h>

static lv_obj_t *s_estado, *s_boton_apagar, *s_boton_cancelar, *s_confirm;
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;
static ha_pc_apagado_t s_ap_vista;

/* Ultimo estado avisado por toast, para emitir uno por transicion y no uno por
 * repintado. Es static de archivo a proposito: sobrevive a cerrar la vista. */
static ha_pc_apagado_t s_aviso_dado;

static void avisar(ha_pc_apagado_t ap)
{
    if (ap == s_aviso_dado) return;
    ha_pc_apagado_t antes = s_aviso_dado;
    s_aviso_dado = ap;

    char msg[48];
    switch (ap) {
    case HA_PC_EN_CURSO:
        snprintf(msg, sizeof(msg), "Apagando en %d s", HA_PC_GRACIA_S);
        ui_notify_push("PC", NOTIFY_WARNING, msg);
        break;
    case HA_PC_SIN_RESPUESTA:
        /* Lo mas probable es que al PC le falten las credenciales del broker:
         * se anuncia igual, pero no recibe ordenes. Ver pc/README.md. */
        ui_notify_push("PC", NOTIFY_ALERT, "El PC no contestó");
        break;
    case HA_PC_RECHAZADO:
        ui_notify_push("PC", NOTIFY_ALERT, "El PC no pudo apagarse");
        break;
    case HA_PC_NADA:
        /* Si el PC sigue encendido, esto es un cancelar que llego. Si se
         * apago, no hay nada que celebrar: el toast seria absurdo. */
        if (antes != HA_PC_NADA && ha_pc_encendido()) {
            ui_notify_push("PC", NOTIFY_INFO, "Apagado cancelado");
        }
        break;
    default:
        break;
    }
}

static void pintar(void)
{
    bool on = ha_pc_encendido();
    ha_pc_apagado_t ap = ha_pc_apagado();
    int quedan = ha_pc_apagado_restante();

    avisar(ap);

    if (s_estado) {
        char txt[32];
        const char *t = txt;
        uint32_t color = on ? UI_OK : UI_MUTED;

        switch (ap) {
        case HA_PC_ESPERANDO:
            /* Con la cuenta ya corriendo (un cancelar recien mandado) sigue
             * mostrandose el tiempo: taparlo con "esperando" justo ahi seria
             * esconder el unico dato que importa. */
            if (quedan > 0) {
                snprintf(txt, sizeof(txt), "se apaga en %d s", quedan);
                color = UI_ALERT;
            } else {
                t = "esperando al PC...";
                color = UI_MUTED;
            }
            break;
        case HA_PC_EN_CURSO:
            snprintf(txt, sizeof(txt), "se apaga en %d s", quedan);
            color = UI_ALERT;
            break;
        case HA_PC_SIN_RESPUESTA:
            t = "no contestó";
            color = UI_ALERT;
            break;
        case HA_PC_RECHAZADO:
            t = "no pudo apagarse";
            color = UI_ALERT;
            break;
        default:
            t = on ? "encendido" : "apagado";
            break;
        }
        lv_label_set_text(s_estado, t);
        lv_obj_set_style_text_color(s_estado, lv_color_hex(color), 0);
    }

    /* Sin PC encendido no hay nada que apagar, y con una orden en vuelo
     * tampoco: repetirla solo encadena cuentas regresivas. */
    if (s_boton_apagar) {
        bool mostrar = on && ap != HA_PC_ESPERANDO && ap != HA_PC_EN_CURSO;
        if (mostrar) lv_obj_clear_flag(s_boton_apagar, LV_OBJ_FLAG_HIDDEN);
        else         lv_obj_add_flag(s_boton_apagar, LV_OBJ_FLAG_HIDDEN);
    }

    /* Derivado del estado y no de "ya toque el boton": por eso sigue estando
     * al volver del menu en medio de la cuenta regresiva. */
    if (s_boton_cancelar) {
        bool mostrar = on && (quedan > 0 || ap == HA_PC_EN_CURSO);
        if (mostrar) lv_obj_clear_flag(s_boton_cancelar, LV_OBJ_FLAG_HIDDEN);
        else         lv_obj_add_flag(s_boton_cancelar, LV_OBJ_FLAG_HIDDEN);
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t g = ha_generacion();
    ha_pc_apagado_t ap = ha_pc_apagado();

    /* Tres motivos para repintar, y hacen falta los tres:
     *   - cambio algun dato de la casa (generacion);
     *   - cambio el estado del apagado. Esto NO sube la generacion cuando se
     *     vence la espera del ack, porque vencer es que no llego nada: sin
     *     esta comparacion, el "no contestó" no se pintaba nunca;
     *   - hay algo animandose, que es la cuenta regresiva corriendo sola. */
    bool animando = (ap == HA_PC_ESPERANDO || ap == HA_PC_EN_CURSO);
    if (g == s_gen_vista && ap == s_ap_vista && !animando) return;
    s_gen_vista = g;
    s_ap_vista = ap;
    pintar();
}

/* ------------------------------------------------------------ confirmacion */

static void cerrar_confirm(void)
{
    if (s_confirm) { lv_obj_del(s_confirm); s_confirm = NULL; }
}

static void no_cb(lv_event_t *e) { (void)e; cerrar_confirm(); }

static void si_cb(lv_event_t *e)
{
    (void)e;
    cerrar_confirm();
    if (!mqtt_hub_connected()) {
        ui_notify_push("PC", NOTIFY_WARNING, "Sin conexión MQTT");
        return;
    }
    /* Sin toast optimista: el aviso sale cuando el PC confirma, o cuando se
     * vence la espera sin que nadie conteste. */
    ha_pc_comando("apagar");
    pintar();
}

static void apagar_cb(lv_event_t *e)
{
    (void)e;
    if (s_confirm) return;

    s_confirm = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_confirm);
    lv_obj_set_size(s_confirm, 240, 240);
    lv_obj_center(s_confirm);
    lv_obj_set_style_bg_color(s_confirm, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(s_confirm, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_confirm, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(s_confirm);
    lv_label_set_text(t, "¿Apagar el PC?");
    lv_obj_set_style_text_font(t, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -34);

    lv_obj_t *s = lv_label_create(s_confirm);
    /* Armado con la constante y no escrito a mano: si cambia la gracia, este
     * cartel no puede quedar prometiendo otra cosa. */
    char sub[32];
    snprintf(sub, sizeof(sub), "se apaga en %d segundos", HA_PC_GRACIA_S);
    lv_label_set_text(s, sub);
    lv_obj_set_style_text_color(s, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(s, LV_ALIGN_CENTER, 0, -10);

    lv_obj_t *si = ui_pill(s_confirm, "Sí, apagar", UI_ALERT, si_cb, NULL);
    lv_obj_align(si, LV_ALIGN_CENTER, 0, 30);

    lv_obj_t *no = ui_pill(s_confirm, "No", UI_BTN, no_cb, NULL);
    lv_obj_align(no, LV_ALIGN_CENTER, 0, 76);
}

static void cancelar_cb(lv_event_t *e)
{
    (void)e;
    /* Tampoco se canta victoria: el aviso sale con el cancelar:ok del agente. */
    ha_pc_comando("cancelar");
    pintar();
}

/* ------------------------------------------------------------------ pantalla */

static void pc_open(lv_obj_t *parent)
{
    ui_title(parent, "PC");

    lv_obj_t *card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 190, 60);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, -40);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *l = lv_label_create(card);
    lv_label_set_text(l, "PC escritorio");
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 10);

    s_estado = lv_label_create(card);
    lv_label_set_text(s_estado, "...");
    lv_obj_set_style_text_font(s_estado, UI_FONT_TEXT, 0);
    lv_obj_align(s_estado, LV_ALIGN_BOTTOM_MID, 0, -10);

    s_boton_apagar = ui_pill(parent, "Apagar PC", UI_ALERT, apagar_cb, NULL);
    lv_obj_align(s_boton_apagar, LV_ALIGN_CENTER, 0, 26);

    s_boton_cancelar = ui_pill(parent, "Cancelar apagado", UI_BTN, cancelar_cb, NULL);
    lv_obj_align(s_boton_cancelar, LV_ALIGN_CENTER, 0, 72);
    lv_obj_add_flag(s_boton_cancelar, LV_OBJ_FLAG_HIDDEN);   /* pintar() decide */

    pintar();
    s_gen_vista = ha_generacion();
    s_ap_vista = ha_pc_apagado();
    s_timer = lv_timer_create(tick_cb, 400, NULL);
}

static void pc_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    cerrar_confirm();
    /* El apagado pendiente NO se toca: vive en ha_service justamente para
     * seguir vivo mientras esta vista no existe. */
    s_estado = s_boton_apagar = s_boton_cancelar = NULL;
}

const tool_t tool_pc = {
    .name = "PC",
    .icon = LV_SYMBOL_POWER,
    .accent = 0xE74C3C,
    .open = pc_open,
    .close = pc_close,
};
