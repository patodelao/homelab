/*
 * tool_pc.c — Encender y apagar el PC de escritorio desde el reloj.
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
 *
 * Con el PC apagado, el mismo lugar lo ocupa "Encender PC". Ese no pide
 * confirmacion: prender por error no le cuesta nada a nadie. El paquete magico
 * lo manda HA, y lo que se ve es lo que HA cuenta que paso.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_notify.h"
#include "ha_service.h"
#include "mqtt_hub.h"

#include <stdio.h>
#include <string.h>

static lv_obj_t *s_estado, *s_boton_apagar, *s_boton_cancelar, *s_confirm;
static lv_obj_t *s_boton_encender;
static lv_obj_t *s_anillo;        /* cuenta regresiva en el borde */
static lv_obj_t *s_dial, *s_dial_lbl;
static lv_obj_t *s_tarjeta;       /* la ficha del PC: se esconde en la cuenta */
static lv_obj_t *s_chip, *s_chip_ic;  /* disco de color con el icono de poder */
static lv_obj_t *s_cuenta, *s_cuenta_pie;  /* el numerote de la cuenta atras */

/* lv_label_set_text rehace el layout aunque el texto sea identico, y esto
 * corre diez veces por segundo mientras baja la cuenta. Comparar primero sale
 * mucho mas barato que redibujar. */
static void texto(lv_obj_t *lbl, const char *txt)
{
    if (!lbl) return;
    const char *actual = lv_label_get_text(lbl);
    if (actual && strcmp(actual, txt) == 0) return;
    lv_label_set_text(lbl, txt);
}

/* Igual, para el color: cambiarlo invalida el objeto y fuerza un redibujado. */
static void color_de(lv_obj_t *o, uint32_t *cache, uint32_t color)
{
    if (!o || *cache == color) return;
    *cache = color;
    lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
}

static void mostrar(lv_obj_t *o, bool si)
{
    if (!o) return;
    if (si) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* Tiempos que ofrece el dial. Son escalones y no un continuo a proposito:
 * nadie quiere elegir 37 segundos, y arrastrando entre paradas utiles el
 * control se siente igual de suave pero siempre aterriza en un numero que
 * se puede decir en voz alta. El primero es la gracia de siempre, que es la
 * que se usa el 90% de las veces. */
static const int TIEMPOS[] = { 20, 30, 45, 60, 120, 300, 600, 900, 1800, 2700, 3600 };
#define TIEMPOS_N ((int)(sizeof(TIEMPOS) / sizeof(TIEMPOS[0])))

static int s_elegido;             /* indice en TIEMPOS del dial */

/* Segundos en palabras cortas: el ancho es escaso y "1800 s" no dice nada. */
static void fmt_tiempo(int seg, char *out, int n)
{
    if (seg < 60)            snprintf(out, n, "%d s", seg);
    else if (seg % 60 == 0)  snprintf(out, n, "%d min", seg / 60);
    else                     snprintf(out, n, "%d min %d s", seg / 60, seg % 60);
}
static lv_timer_t *s_timer;
static uint32_t s_gen_vista;
static ha_pc_apagado_t s_ap_vista;
static ha_pc_encender_t s_en_vista;
static int s_seg_vista = -1;   /* segundos ya pintados, para no reescribirlos */
static int s_enc_vista = -1;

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
        {
            char t[16];
            fmt_tiempo(ha_pc_gracia(), t, sizeof(t));
            snprintf(msg, sizeof(msg), "Apagando en %s", t);
        }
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
    case HA_PC_NO_ENTENDIDO:
        /* Apunta a la causa real y no a un generico: el agente de esa
         * maquina no entiende los tiempos a medida. Se arregla corriendo
         * pc/instalar.ps1 alla. */
        ui_notify_push("PC", NOTIFY_ALERT, "Agente viejo en el PC");
        break;
    case HA_PC_CANCELAR_FALLO:
        /* Es lo contrario de "no contesto", que es lo que decia antes: el PC
         * contesto que ya no puede parar. Con la cuenta casi en cero no queda
         * nada que hacer desde aca, y decirlo claro es mejor que culpar al bus. */
        ui_notify_push("PC", NOTIFY_ALERT, "No se pudo cancelar");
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

/* Lo mismo para el encendido, con su propio "ultimo avisado". */
static ha_pc_encender_t s_aviso_enc;

static void avisar_encender(ha_pc_encender_t en)
{
    if (en == s_aviso_enc) return;
    ha_pc_encender_t antes = s_aviso_enc;
    s_aviso_enc = en;

    switch (en) {
    case HA_PC_ENC_HA_NO_CONTESTO:
        /* HA caido, o sin la automatizacion que traduce labo/escena/set. */
        ui_notify_push("PC", NOTIFY_ALERT, "HA no contestó");
        break;
    case HA_PC_ENC_SIN_AVISO:
        /* Advertencia y no alerta: lo mas comun es que este en el login. */
        ui_notify_push("PC", NOTIFY_WARNING, "El PC no avisó");
        break;
    case HA_PC_ENC_NADA:
        if ((antes == HA_PC_ENC_PEDIDO || antes == HA_PC_ENC_DESPERTANDO)
            && ha_pc_encendido()) {
            ui_notify_push("PC", NOTIFY_SUCCESS, "PC encendido");
        }
        break;
    default:
        break;
    }
}

/* Barato a proposito: una lectura y una llamada. Es lo unico que corre a 10 Hz
 * y es lo que hace que el anillo se vea suave en vez de a los tirones. */
static void pintar_anillo(void)
{
    if (!s_anillo) return;
    ha_pc_apagado_t ap = ha_pc_apagado();
    int total_ms = ha_pc_gracia() * 1000;
    int quedan_ms = ha_pc_apagado_restante_ms();

    bool hay = (ap == HA_PC_EN_CURSO || ap == HA_PC_CANCELAR_FALLO)
               && quedan_ms > 0 && total_ms > 0;
    if (hay) {
        lv_arc_set_value(s_anillo, (int)((int64_t)quedan_ms * 1000 / total_ms));
    }
    mostrar(s_anillo, hay);
}

/* Colores cacheados: cambiarlos invalida el objeto, asi que no se reescriben
 * en cada pasada si no cambiaron. */
static uint32_t s_col_estado = 0, s_col_chip = 0, s_col_cuenta = 0;

static void pintar(void)
{
    bool on = ha_pc_encendido();
    ha_pc_apagado_t ap = ha_pc_apagado();
    int quedan = ha_pc_apagado_restante();
    ha_pc_encender_t en = ha_pc_encender_estado();

    avisar(ap);
    avisar_encender(en);

    /* Durante la cuenta manda el numero grande y la ficha se va. No es solo
     * estetica: con la cuenta corriendo, cuanto falta es LO unico que importa,
     * y leerlo a 48 px no exige acercarse a la pantalla. */
    bool cuenta = (ap == HA_PC_EN_CURSO || ap == HA_PC_CANCELAR_FALLO) && quedan > 0;
    mostrar(s_tarjeta, !cuenta);
    mostrar(s_cuenta, cuenta);
    mostrar(s_cuenta_pie, cuenta);

    if (cuenta && s_cuenta) {
        char big[12];
        /* Bajo el minuto, los segundos pelados: "45" se lee de un vistazo y
         * "0:45" no agrega nada. Arriba, m:ss, que es como se lee un reloj. */
        if (quedan >= 60) snprintf(big, sizeof(big), "%d:%02d", quedan / 60, quedan % 60);
        else              snprintf(big, sizeof(big), "%d", quedan);
        texto(s_cuenta, big);
        /* Los ultimos diez segundos ya no son un aviso, son un ultimatum. */
        color_de(s_cuenta, &s_col_cuenta, quedan <= 10 ? UI_ALERT : UI_WARN);
        texto(s_cuenta_pie, ap == HA_PC_CANCELAR_FALLO ? "ya no se puede cancelar"
                                                       : "para apagarse");
    }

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
        case HA_PC_CANCELAR_FALLO:   /* la cuenta sigue: taparla no ayuda */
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
        case HA_PC_NO_ENTENDIDO:
            t = "agente viejo";
            color = UI_ALERT;
            break;
        default:
            t = on ? "encendido" : "apagado";
            break;
        }

        /* Con el PC apagado no hay apagado que mostrar: manda el encendido. */
        if (!on) {
            switch (en) {
            case HA_PC_ENC_PEDIDO:
                t = "pidiendo a HA...";
                color = UI_MUTED;
                break;
            case HA_PC_ENC_DESPERTANDO:
                snprintf(txt, sizeof(txt), "encendiendo... %d s",
                         ha_pc_encender_segundos());
                t = txt;
                color = UI_WARN;
                break;
            case HA_PC_ENC_HA_NO_CONTESTO:
                t = "HA no contestó";
                color = UI_ALERT;
                break;
            case HA_PC_ENC_SIN_AVISO:
                /* Puede estar prendido en el login: el agente arranca al
                 * iniciar sesion. Por eso no dice "no prendio". */
                t = "sin aviso del PC";
                color = UI_WARN;
                break;
            default:
                break;
            }
        }
        texto(s_estado, t);
        color_de(s_estado, &s_col_estado, color);

        /* El disco del icono toma el mismo color que la frase: quien mira de
         * lejos ve la mancha de color antes de leer, y no tienen que contar
         * dos cosas distintas. */
        color_de(s_chip_ic, &s_col_chip, color);
        if (s_chip) lv_obj_set_style_border_color(s_chip, lv_color_hex(color), 0);
    }

    /* Sin PC encendido no hay nada que apagar, y con una orden en vuelo
     * tampoco: repetirla solo encadena cuentas regresivas. */
    /* Sin PC encendido no hay nada que apagar, y con una orden en vuelo
     * tampoco: repetirla solo encadena cuentas regresivas. */
    mostrar(s_boton_apagar, on && ap != HA_PC_ESPERANDO && ap != HA_PC_EN_CURSO
                               && ap != HA_PC_CANCELAR_FALLO);

    /* Mientras HA esta despertandolo, otro toque solo repetiria el paquete. */
    mostrar(s_boton_encender, !on && en != HA_PC_ENC_PEDIDO
                                  && en != HA_PC_ENC_DESPERTANDO);

    /* Derivado del estado y no de "ya toque el boton": por eso sigue estando
     * al volver del menu en medio de la cuenta regresiva.
     *
     * Sigue a la vista incluso despues de un cancelar rechazado, y es a
     * proposito: cancelar:error se publica ante CUALQUIER fallo, no solo ante
     * el 1116 de "ya no se puede parar". Si fue algo pasajero, el reintento es
     * lo unico que queda, y esconder el boton lo haria imposible. */
    mostrar(s_boton_cancelar, on && (quedan > 0 || ap == HA_PC_EN_CURSO
                                     || ap == HA_PC_CANCELAR_FALLO));

    pintar_anillo();
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t g = ha_generacion();
    ha_pc_apagado_t ap = ha_pc_apagado();
    ha_pc_encender_t en = ha_pc_encender_estado();

    /* Tres motivos para repintar, y hacen falta los tres:
     *   - cambio algun dato de la casa (generacion);
     *   - cambio el estado del apagado. Esto NO sube la generacion cuando se
     *     vence la espera del ack, porque vencer es que no llego nada: sin
     *     esta comparacion, el "no contestó" no se pintaba nunca;
     *   - hay algo animandose, que es la cuenta regresiva corriendo sola. */
    bool animando = (ap == HA_PC_ESPERANDO || ap == HA_PC_EN_CURSO
                     || ap == HA_PC_CANCELAR_FALLO
                     || en == HA_PC_ENC_PEDIDO || en == HA_PC_ENC_DESPERTANDO);

    /* El anillo se mueve a 10 Hz porque es lo que se ve avanzar, y cuesta una
     * sola llamada. */
    if (animando) pintar_anillo();

    /* Todo lo demas -textos, colores, mostrar y esconder botones- solo cuando
     * hay algo nuevo que decir. Antes el repintado completo corria diez veces
     * por segundo durante toda la cuenta para volver a escribir exactamente la
     * misma frase: cada lv_label_set_text rehace el layout aunque el texto sea
     * identico. Los segundos entran en la comparacion porque son lo unico del
     * texto que cambia solo. */
    int seg = ha_pc_apagado_restante();
    int enc = ha_pc_encender_segundos();
    if (g == s_gen_vista && ap == s_ap_vista && en == s_en_vista
        && seg == s_seg_vista && enc == s_enc_vista) return;

    s_gen_vista = g;
    s_ap_vista = ap;
    s_en_vista = en;
    s_seg_vista = seg;
    s_enc_vista = enc;
    pintar();
}

/* ------------------------------------------------------------ confirmacion */

static void cerrar_confirm(void)
{
    if (s_confirm) { lv_obj_del(s_confirm); s_confirm = NULL; }
    s_dial = s_dial_lbl = NULL;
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
    ha_pc_apagar(TIEMPOS[s_elegido]);
    pintar();
}

/* El dial se mueve por escalones: el arco devuelve el indice, no segundos. */
static void dial_cb(lv_event_t *e)
{
    lv_obj_t *arc = lv_event_get_target(e);
    int i = (int)lv_arc_get_value(arc);
    if (i < 0) i = 0;
    if (i >= TIEMPOS_N) i = TIEMPOS_N - 1;
    s_elegido = i;

    if (s_dial_lbl) {
        char t[16];
        fmt_tiempo(TIEMPOS[i], t, sizeof(t));
        lv_label_set_text(s_dial_lbl, t);
    }
}

static lv_obj_t *boton_chico(lv_obj_t *parent, const char *txt, uint32_t color,
                             lv_event_cb_t cb, int dx)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, 80, 36);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, dx, -30);
    lv_obj_set_style_radius(b, 18, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    return b;
}

/* Boton ancho con icono.
 *
 * No usa ui_pill por dos razones. Una: ui_pill fija UI_FONT_TEXT, que tiene
 * los acentos pero NO los LV_SYMBOL, asi que un icono ahi sale en blanco y sin
 * ningun error que lo delate. Estas etiquetas no llevan tilde, de modo que
 * montserrat es la fuente correcta. La otra: ui_pill mide 120 px fijos, y
 * "Cancelar apagado" a 16 px necesita mas de 128 — venia saliendose del boton.
 */
static lv_obj_t *boton_accion(lv_obj_t *parent, const char *txt, uint32_t color,
                              lv_event_cb_t cb, int dy, int w)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, 42);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, dy);
    lv_obj_set_style_radius(b, 21, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(UI_CARD_PRESS), LV_STATE_PRESSED);
    /* Sin sombra: en una pantalla de 240 px la sombra por defecto de LVGL come
     * contraste y cuesta un blit extra en cada redibujado. */
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(l, txt);
    lv_obj_center(l);
    return b;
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
    lv_label_set_text(t, "Apagar el PC");
    lv_obj_set_style_text_font(t, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(UI_TITLE), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 30);

    /* El dial. Un arco es el control natural de una pantalla redonda, y ademas
     * la confirmacion deja de ser un cartel que solo se acepta o se rechaza:
     * para llegar a "Apagar" hay que haber pasado por elegir cuando, que es un
     * freno mejor que un si/no. */
    s_dial = lv_arc_create(s_confirm);
    lv_obj_set_size(s_dial, 138, 138);
    lv_obj_align(s_dial, LV_ALIGN_CENTER, 0, -22);
    /* ADV_HITTEST: sin esto el arco se queda con todo su rectangulo y un toque
     * en el centro pega un salto al valor sin querer. */
    lv_obj_add_flag(s_dial, LV_OBJ_FLAG_ADV_HITTEST);
    lv_arc_set_rotation(s_dial, 135);
    lv_arc_set_bg_angles(s_dial, 0, 270);
    lv_arc_set_range(s_dial, 0, TIEMPOS_N - 1);
    lv_arc_set_value(s_dial, s_elegido);
    lv_obj_set_style_arc_width(s_dial, 10, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_dial, lv_color_hex(UI_BTN), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_dial, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_dial, lv_color_hex(UI_ALERT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_dial, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_dial, 5, LV_PART_KNOB);
    lv_obj_add_event_cb(s_dial, dial_cb, LV_EVENT_VALUE_CHANGED, NULL);

    s_dial_lbl = lv_label_create(s_confirm);
    lv_obj_set_style_text_font(s_dial_lbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_dial_lbl, lv_color_hex(UI_TEXT), 0);
    lv_obj_align(s_dial_lbl, LV_ALIGN_CENTER, 0, -22);

    char t0[16];
    fmt_tiempo(TIEMPOS[s_elegido], t0, sizeof(t0));
    lv_label_set_text(s_dial_lbl, t0);

    /* Dos botones chicos y no las pildoras de 120 px: a esta altura el circulo
     * ya se cerro y dos pildoras anchas quedarian cortadas por el borde. */
    boton_chico(s_confirm, "No", UI_BTN, no_cb, -44);
    boton_chico(s_confirm, "Apagar", UI_ALERT, si_cb, 44);
}

static void encender_cb(lv_event_t *e)
{
    (void)e;
    if (!mqtt_hub_connected()) {
        ui_notify_push("PC", NOTIFY_WARNING, "Sin conexión MQTT");
        return;
    }
    if (!ha_pc_encender()) {
        ui_notify_push("PC", NOTIFY_WARNING, "Sin permiso: pedirá PIN");
    }
    pintar();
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

    /* Primero de todos, para que quede DETRAS de la tarjeta y los botones.
     * No es clickable: si no, un arco que ocupa la pantalla entera se comeria
     * el toque del boton de cancelar, que es el unico que importa mientras
     * esto se ve. */
    s_anillo = lv_arc_create(parent);
    lv_obj_set_size(s_anillo, 232, 232);
    lv_obj_center(s_anillo);
    lv_obj_remove_style(s_anillo, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_anillo, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(s_anillo, 270);       /* empieza arriba */
    lv_arc_set_bg_angles(s_anillo, 0, 360);
    lv_arc_set_range(s_anillo, 0, 1000);      /* milesimos, no segundos */
    lv_obj_set_style_arc_width(s_anillo, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_anillo, lv_color_hex(UI_CARD), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_anillo, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_anillo, lv_color_hex(UI_ALERT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_anillo, true, LV_PART_INDICATOR);
    lv_obj_add_flag(s_anillo, LV_OBJ_FLAG_HIDDEN);   /* pintar() decide */

    /* La ficha del PC: disco con el icono de poder a la izquierda, nombre y
     * estado a la derecha. El disco toma el color del estado, asi que de lejos
     * se ve si el PC esta vivo antes de leer una sola palabra. */
    s_tarjeta = lv_obj_create(parent);
    lv_obj_remove_style_all(s_tarjeta);
    lv_obj_set_size(s_tarjeta, 196, 64);
    lv_obj_align(s_tarjeta, LV_ALIGN_CENTER, 0, -38);
    lv_obj_set_style_radius(s_tarjeta, 18, 0);
    lv_obj_set_style_bg_color(s_tarjeta, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(s_tarjeta, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_tarjeta, LV_OBJ_FLAG_SCROLLABLE);

    s_chip = lv_obj_create(s_tarjeta);
    lv_obj_remove_style_all(s_chip);
    lv_obj_set_size(s_chip, 38, 38);
    lv_obj_align(s_chip, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_set_style_radius(s_chip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_chip, lv_color_hex(UI_SCREEN), 0);
    lv_obj_set_style_bg_opa(s_chip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_chip, 2, 0);
    lv_obj_set_style_border_color(s_chip, lv_color_hex(UI_MUTED), 0);
    lv_obj_clear_flag(s_chip, LV_OBJ_FLAG_SCROLLABLE);

    /* Fuente por defecto y no UI_FONT_TEXT: los LV_SYMBOL viven en los
     * montserrat, y esa fuente solo trae letras y acentos. */
    s_chip_ic = lv_label_create(s_chip);
    lv_label_set_text(s_chip_ic, LV_SYMBOL_POWER);
    lv_obj_center(s_chip_ic);

    lv_obj_t *l = lv_label_create(s_tarjeta);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_label_set_text(l, "PC escritorio");
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 58, -11);

    s_estado = lv_label_create(s_tarjeta);
    lv_label_set_text(s_estado, "...");
    lv_obj_set_style_text_font(s_estado, UI_FONT_TEXT, 0);
    lv_obj_align(s_estado, LV_ALIGN_LEFT_MID, 58, 9);

    /* La cuenta atras, en grande y en el centro. Solo se ve mientras corre:
     * pintar() la intercambia con la ficha. */
    s_cuenta = lv_label_create(parent);
    lv_obj_set_style_text_font(s_cuenta, &lv_font_montserrat_48, 0);
    lv_label_set_text(s_cuenta, "");
    lv_obj_align(s_cuenta, LV_ALIGN_CENTER, 0, -34);
    lv_obj_add_flag(s_cuenta, LV_OBJ_FLAG_HIDDEN);

    s_cuenta_pie = lv_label_create(parent);
    lv_obj_set_style_text_font(s_cuenta_pie, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(s_cuenta_pie, lv_color_hex(UI_MUTED), 0);
    lv_label_set_text(s_cuenta_pie, "");
    lv_obj_align(s_cuenta_pie, LV_ALIGN_CENTER, 0, 2);
    lv_obj_add_flag(s_cuenta_pie, LV_OBJ_FLAG_HIDDEN);

    s_boton_apagar = boton_accion(parent, LV_SYMBOL_POWER "  Apagar PC",
                                  UI_ALERT, apagar_cb, 30, 168);

    /* En el mismo lugar que "Apagar PC": nunca se ven los dos a la vez. */
    s_boton_encender = boton_accion(parent, LV_SYMBOL_POWER "  Encender PC",
                                    UI_OK, encender_cb, 30, 168);
    lv_obj_add_flag(s_boton_encender, LV_OBJ_FLAG_HIDDEN);   /* pintar() decide */

    /* Mas angosto que el de arriba a proposito: a esta altura el circulo ya se
     * cerro y 168 px quedarian cortados por el borde. Antes decia "Cancelar
     * apagado" en una pildora de 120 px, y el texto no entraba. */
    s_boton_cancelar = boton_accion(parent, LV_SYMBOL_CLOSE "  Cancelar",
                                    UI_BTN, cancelar_cb, 76, 140);
    lv_obj_add_flag(s_boton_cancelar, LV_OBJ_FLAG_HIDDEN);   /* pintar() decide */

    pintar();
    s_gen_vista = ha_generacion();
    s_ap_vista = ha_pc_apagado();
    s_en_vista = ha_pc_encender_estado();
    s_timer = lv_timer_create(tick_cb, 100, NULL);   /* 100 ms: el anillo se dibuja suave */
}

static void pc_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    cerrar_confirm();
    /* El apagado pendiente NO se toca: vive en ha_service justamente para
     * seguir vivo mientras esta vista no existe. */
    s_estado = s_boton_apagar = s_boton_cancelar = s_anillo = NULL;
    s_boton_encender = NULL;
    s_tarjeta = s_chip = s_chip_ic = s_cuenta = s_cuenta_pie = NULL;

    /* Los colores cacheados apuntan a objetos que ya no existen: si no se
     * reinician, al volver a abrir la tool el primer pintado se saltea el
     * color por "ya lo tenia" y el icono arranca del color equivocado. */
    s_col_estado = s_col_chip = s_col_cuenta = 0;
    s_seg_vista = s_enc_vista = -1;
}

const tool_t tool_pc = {
    .name = "PC",
    .icon = LV_SYMBOL_POWER,
    .accent = 0xE74C3C,
    .open = pc_open,
    .close = pc_close,
};
