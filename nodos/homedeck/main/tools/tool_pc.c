/*
 * tool_pc.c — El PC de escritorio desde el reloj: encender, apagar, bloquear
 * y desbloquear la sesion.
 *
 * El estado no es un ping: el PC corre pc_agente.py, que publica su presencia
 * con Last Will. Tras "Apagar", Windows deja la placa de red respondiendo pings
 * un buen rato, asi que un ping mentiria varios minutos; el Last Will avisa en
 * segundos.
 *
 * La pantalla usa la grilla de Luces: arriba la ficha del PC, que se tiñe del
 * color de su estado, y abajo las acciones en baldosas. Con el PC encendido son
 * dos, y no del mismo ancho a proposito: el candado es lo de todos los dias y
 * se lleva la grande; apagar es una vez al dia, y ademas pide confirmacion.
 *
 * El apagado pide confirmacion y ademas sale con la gracia de HA_PC_GRACIA_S
 * del lado del PC. Dos frenos para lo mismo: esto es una pantalla tactil que
 * vive sobre el escritorio, y un roce no puede costarte lo que estabas
 * haciendo. Mientras corre la cuenta regresiva, la fila es "Cancelar".
 *
 * Nada de lo que se ve aca se da por hecho: la pantalla refleja el ack que
 * manda el agente, no la orden que mando el reloj. Antes decia "Apagando en
 * 20 s" apenas se tocaba el boton, y con el ACL del broker eso paso a ser una
 * mentira posible — a un PC sin credenciales la orden no le llega y el broker
 * no devuelve ningun error. Ahora, si nadie contesta, lo dice. El candado
 * igual: dice "enviando" hasta que el agente ve la sesion cambiar.
 *
 * El apagado pendiente vive en ha_service, no aca: salir al menu y volver
 * durante la cuenta regresiva no puede hacerte perder el boton de cancelar.
 *
 * Con el PC apagado, la fila es "Encender PC". Ese no pide confirmacion:
 * prender por error no le cuesta nada a nadie. El paquete magico lo manda HA,
 * y lo que se ve es lo que HA cuenta que paso.
 *
 * Con el PC encendido, la ficha lleva una flecha y un toque abre Rendimiento
 * (tool_rendimiento.c): el monitor de recursos, con los FPS.
 */
#include "tool.h"
#include "ui_theme.h"
#include "ui_menu.h"
#include "ui_notify.h"
#include "ha_service.h"
#include "mqtt_hub.h"

extern const tool_t tool_rendimiento;

#include <stdio.h>
#include <string.h>

/* La misma grilla que Luces: dos filas de 66 px con el mismo ancho total, la
 * de arriba para la ficha y la de abajo para las acciones. Lo que ya se
 * comprobo que entra en el circulo sigue entrando, y las dos tools se leen
 * igual. */
#define FILA_W       202
#define FILA_H        66
#define FILA_R        22
#define FILA_GAP       6
#define FILA_ARRIBA  (-37)    /* centro de cada fila respecto del de la pantalla */
#define FILA_ABAJO     35
#define CANDADO_W    120      /* "Desbloquear" mide 103 px; "Apagar", 59 */
#define APAGAR_W     (FILA_W - FILA_GAP - CANDADO_W)

/* Una baldosa de accion: el icono arriba, la palabra abajo, y teñida del color
 * de lo que hace. */
typedef struct {
    lv_obj_t *obj;
    lv_obj_t *texto;
} baldosa_t;

static baldosa_t s_b_candado, s_b_apagar, s_b_encender, s_b_cancelar;
static lv_obj_t *s_tarjeta, *s_estado, *s_confirm;
static lv_obj_t *s_flecha;        /* en la ficha: hay un monitor detras */
static lv_obj_t *s_arco;          /* el arco del candado: sube si esta abierto */
static lv_obj_t *s_anillo;        /* cuenta regresiva en el borde */
static lv_obj_t *s_dial, *s_dial_lbl;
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
static ha_orden_t s_cand_vista;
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

/* Y para el candado. El exito no se avisa: la baldosa y la ficha ya cambian. */
static ha_orden_t s_aviso_cand;
static bool s_pidio_bloquear;     /* lo ultimo que se pidio desde aca */

static void avisar_candado(ha_orden_t c)
{
    if (c == s_aviso_cand) return;
    s_aviso_cand = c;
    if (c == HA_ORDEN_SIN_RESPUESTA) {
        ui_notify_push("PC", NOTIFY_ALERT,
                       s_pidio_bloquear ? "No se bloqueó" : "No se desbloqueó");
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

/* tinte: el color de lo que hace la baldosa (0 = neutra, sin borde). aviso: un
 * borde que pisa al del tinte, para "enviando" y "no llegó" (0 = ninguno).
 * El fondo es el tinte mezclado con el de la tarjeta y no puro, como en Luces:
 * el texto claro se tiene que seguir leyendo encima. */
static void baldosa_pintar(baldosa_t *b, uint32_t tinte, uint32_t aviso,
                           const char *txt, uint32_t color_txt)
{
    if (!b->obj) return;
    lv_color_t fondo = lv_color_hex(UI_CARD);
    if (tinte) fondo = lv_color_mix(lv_color_hex(tinte), fondo, LV_OPA_40);
    uint32_t borde = aviso ? aviso : tinte;

    lv_obj_set_style_bg_color(b->obj, fondo, 0);
    lv_obj_set_style_bg_color(b->obj, lv_color_lighten(fondo, LV_OPA_10), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b->obj, lv_color_hex(borde), 0);
    lv_obj_set_style_border_opa(b->obj, borde ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    texto(b->texto, txt);
    lv_obj_set_style_text_color(b->texto, lv_color_hex(color_txt), 0);
}

/* Colores cacheados: cambiarlos invalida el objeto, asi que no se reescriben
 * en cada pasada si no cambiaron. */
static uint32_t s_col_estado = 0, s_col_tarjeta = 0, s_col_cuenta = 0;

static void pintar(void)
{
    bool on = ha_pc_encendido();
    bool bloq = ha_pc_bloqueado();
    ha_pc_apagado_t ap = ha_pc_apagado();
    int quedan = ha_pc_apagado_restante();
    ha_pc_encender_t en = ha_pc_encender_estado();
    ha_orden_t cand = ha_pc_candado();

    avisar(ap);
    avisar_encender(en);
    avisar_candado(cand);

    /* Durante la cuenta manda el numero grande y la ficha se va. No es solo
     * estetica: con la cuenta corriendo, cuanto falta es LO unico que importa,
     * y leerlo a 48 px no exige acercarse a la pantalla. */
    bool cuenta = (ap == HA_PC_EN_CURSO || ap == HA_PC_CANCELAR_FALLO) && quedan > 0;
    mostrar(s_tarjeta, !cuenta);
    mostrar(s_cuenta, cuenta);
    mostrar(s_cuenta_pie, cuenta);

    /* Solo un PC encendido tiene recursos que mirar. */
    mostrar(s_flecha, on);
    if (s_tarjeta) {
        if (on) lv_obj_add_flag(s_tarjeta, LV_OBJ_FLAG_CLICKABLE);
        else    lv_obj_clear_flag(s_tarjeta, LV_OBJ_FLAG_CLICKABLE);
    }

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
            if (!on) {
                t = "apagado";
            } else if (bloq) {
                t = "bloqueado";
                color = UI_WARN;
            } else {
                t = "encendido";
            }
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

        /* La ficha entera toma el color de la frase, borde y tinte: quien mira
         * de lejos ve la mancha de color antes de leer. */
        if (s_tarjeta && s_col_tarjeta != color) {
            s_col_tarjeta = color;
            lv_color_t c = lv_color_hex(color);
            lv_obj_set_style_border_color(s_tarjeta, c, 0);
            lv_obj_set_style_bg_color(s_tarjeta,
                lv_color_mix(c, lv_color_hex(UI_CARD), LV_OPA_20), 0);
        }
    }

    /* --- La fila de acciones ------------------------------------------------
     *
     * "Cancelar" se deriva del estado y no de "ya toque el boton": por eso
     * sigue estando al volver del menu en medio de la cuenta regresiva.
     *
     * Sigue a la vista incluso despues de un cancelar rechazado, y es a
     * proposito: cancelar:error se publica ante CUALQUIER fallo, no solo ante
     * el 1116 de "ya no se puede parar". Si fue algo pasajero, el reintento es
     * lo unico que queda, y esconderlo lo haria imposible. */
    bool cancelar = on && (quedan > 0 || ap == HA_PC_EN_CURSO
                           || ap == HA_PC_CANCELAR_FALLO);
    mostrar(s_b_cancelar.obj, cancelar);
    mostrar(s_b_candado.obj, on && !cancelar);
    mostrar(s_b_apagar.obj, on && !cancelar);
    mostrar(s_b_encender.obj, !on);

    if (cancelar) {
        if (ap == HA_PC_ESPERANDO) baldosa_pintar(&s_b_cancelar, UI_TEXT, UI_TITLE, "enviando", UI_TITLE);
        else                       baldosa_pintar(&s_b_cancelar, UI_TEXT, 0, "Cancelar", UI_TEXT);
    }

    /* El icono y la palabra dicen lo que HACE el toque (con la sesion
     * bloqueada, el candado abierto y "Desbloquear"); el tinte ambar, como
     * esta. */
    if (s_arco) lv_obj_align(s_arco, LV_ALIGN_TOP_LEFT, bloq ? 9 : 3, bloq ? 0 : 5);
    switch (cand) {
    case HA_ORDEN_ENVIANDO:
        baldosa_pintar(&s_b_candado, bloq ? UI_WARN : 0, UI_TITLE, "enviando", UI_TITLE);
        break;
    case HA_ORDEN_SIN_RESPUESTA:
        baldosa_pintar(&s_b_candado, bloq ? UI_WARN : 0, UI_ALERT, "no llegó", UI_ALERT);
        break;
    default:
        baldosa_pintar(&s_b_candado, bloq ? UI_WARN : 0, 0,
                       bloq ? "Desbloquear" : "Bloquear", UI_TEXT);
        break;
    }

    /* Con una orden en vuelo, el toque no hace nada (repetirla solo encadena
     * cuentas regresivas, o paquetes magicos) y la baldosa se ve en espera.
     * No dice "enviando" porque la ficha de arriba ya lo cuenta, y en 76 px
     * no entra. */
    bool apagando = (ap == HA_PC_ESPERANDO);
    baldosa_pintar(&s_b_apagar, UI_ALERT, apagando ? UI_TITLE : 0, "Apagar",
                   apagando ? UI_TITLE : UI_TEXT);

    bool despertando = (en == HA_PC_ENC_PEDIDO || en == HA_PC_ENC_DESPERTANDO);
    baldosa_pintar(&s_b_encender, UI_OK, despertando ? UI_TITLE : 0, "Encender PC",
                   despertando ? UI_TITLE : UI_TEXT);

    pintar_anillo();
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t g = ha_generacion();
    ha_pc_apagado_t ap = ha_pc_apagado();
    ha_pc_encender_t en = ha_pc_encender_estado();
    ha_orden_t cand = ha_pc_candado();

    /* Tres motivos para repintar, y hacen falta los tres:
     *   - cambio algun dato de la casa (generacion);
     *   - cambio el estado de una espera (apagado, encendido, candado). Esto
     *     NO sube la generacion cuando la espera vence, porque vencer es que
     *     no llego nada: sin esta comparacion, el "no contestó" no se pintaba
     *     nunca;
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
        && cand == s_cand_vista && seg == s_seg_vista && enc == s_enc_vista) return;

    s_gen_vista = g;
    s_ap_vista = ap;
    s_en_vista = en;
    s_cand_vista = cand;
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

static void apagar_cb(lv_event_t *e)
{
    (void)e;
    if (s_confirm || ha_pc_apagado() == HA_PC_ESPERANDO) return;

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
    /* Mientras HA esta despertandolo, otro toque solo repetiria el paquete. */
    ha_pc_encender_t en = ha_pc_encender_estado();
    if (en == HA_PC_ENC_PEDIDO || en == HA_PC_ENC_DESPERTANDO) return;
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

/* Un solo toque para las dos cosas, como la tecla BLQ del teclado: si la
 * sesion esta bloqueada desbloquea, y si no, bloquea. */
static void candado_cb(lv_event_t *e)
{
    (void)e;
    /* Con un pedido en vuelo no se repite: el desbloqueo tarda sus buenos
     * 10 s, y otro toque solo dispararia otra reconexion encima. */
    if (ha_pc_candado() == HA_ORDEN_ENVIANDO) return;
    if (!mqtt_hub_connected()) {
        ui_notify_push("PC", NOTIFY_WARNING, "Sin conexión MQTT");
        return;
    }
    s_pidio_bloquear = !ha_pc_bloqueado();
    if (s_pidio_bloquear) {
        ha_pc_bloquear();
    } else if (!ha_pc_desbloquear()) {
        /* Sin PC_PERMISO_KEY en secrets.h, o sin hora todavia. */
        ui_notify_push("PC", NOTIFY_WARNING, "No se pudo firmar");
    }
    pintar();
}

/* ------------------------------------------------------------------ pantalla */

static void baldosa_crear(baldosa_t *b, lv_obj_t *parent, int w, int dx,
                          const char *icono, lv_event_cb_t cb)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, FILA_H);
    lv_obj_align(o, LV_ALIGN_CENTER, dx, FILA_ABAJO);
    lv_obj_set_style_radius(o, FILA_R, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);          /* pintar() decide */
    b->obj = o;

    /* montserrat y no UI_FONT_TEXT: los LV_SYMBOL viven en los montserrat, y
     * esa fuente solo trae letras y acentos. */
    if (icono) {
        lv_obj_t *ic = lv_label_create(o);
        lv_obj_set_style_text_font(ic, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(ic, lv_color_hex(UI_TEXT), 0);
        lv_label_set_text(ic, icono);
        lv_obj_align(ic, LV_ALIGN_CENTER, 0, -11);
    }

    b->texto = lv_label_create(o);
    lv_obj_set_style_text_font(b->texto, UI_FONT_TEXT, 0);   /* llegó */
    lv_label_set_text(b->texto, "");
    lv_obj_align(b->texto, LV_ALIGN_CENTER, 0, 14);
}

/* El candado se dibuja: los montserrat de LVGL traen un juego fijo de iconos y
 * ninguno es un candado. Son dos piezas: el arco, un rectangulo con solo borde
 * y las esquinas redondas al que el cuerpo le tapa la mitad de abajo, y el
 * cuerpo. Abierto, el arco sube y se corre a la derecha, con una pata afuera.
 * El contenedor va 2 px a la derecha para que sea el CUERPO el que quede al
 * centro de la baldosa. */
static void candado_crear(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 22, 26);
    lv_obj_align(c, LV_ALIGN_CENTER, 2, -12);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_arco = lv_obj_create(c);
    lv_obj_remove_style_all(s_arco);
    lv_obj_set_size(s_arco, 12, 16);
    lv_obj_set_style_radius(s_arco, 6, 0);
    lv_obj_set_style_border_width(s_arco, 3, 0);
    lv_obj_set_style_border_color(s_arco, lv_color_hex(UI_TEXT), 0);
    lv_obj_set_style_border_opa(s_arco, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_arco, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_arco, LV_ALIGN_TOP_LEFT, 3, 5);   /* cerrado; pintar() lo mueve */

    lv_obj_t *cuerpo = lv_obj_create(c);
    lv_obj_remove_style_all(cuerpo);
    lv_obj_set_size(cuerpo, 18, 13);
    lv_obj_align(cuerpo, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_radius(cuerpo, 3, 0);
    lv_obj_set_style_bg_color(cuerpo, lv_color_hex(UI_TEXT), 0);
    lv_obj_set_style_bg_opa(cuerpo, LV_OPA_COVER, 0);
    lv_obj_clear_flag(cuerpo, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
}

static void ficha_cb(lv_event_t *e)
{
    (void)e;
    if (ha_pc_encendido()) ui_menu_open_tool(&tool_rendimiento);
}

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

    /* La ficha del PC: nombre y estado, centrados. Antes llevaba un disco con
     * el icono a la izquierda, y eso dejaba 128 px para el estado: "encendiendo
     * ... 180 s" mide 159 y se salia de la tarjeta. El color del estado ahora
     * lo lleva la ficha entera. */
    s_tarjeta = lv_obj_create(parent);
    lv_obj_remove_style_all(s_tarjeta);
    lv_obj_set_size(s_tarjeta, FILA_W, FILA_H);
    lv_obj_align(s_tarjeta, LV_ALIGN_CENTER, 0, FILA_ARRIBA);
    lv_obj_set_style_radius(s_tarjeta, FILA_R, 0);
    lv_obj_set_style_bg_color(s_tarjeta, lv_color_hex(UI_CARD), 0);
    lv_obj_set_style_bg_opa(s_tarjeta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_tarjeta, 2, 0);
    lv_obj_set_style_bg_color(s_tarjeta, lv_color_hex(UI_CARD_PRESS), LV_STATE_PRESSED);
    /* Clickable solo con el PC encendido: lo decide pintar(). */
    lv_obj_clear_flag(s_tarjeta, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_tarjeta, ficha_cb, LV_EVENT_CLICKED, NULL);

    s_flecha = lv_label_create(s_tarjeta);
    lv_obj_set_style_text_font(s_flecha, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_flecha, lv_color_hex(UI_MUTED), 0);
    lv_label_set_text(s_flecha, LV_SYMBOL_RIGHT);
    lv_obj_align(s_flecha, LV_ALIGN_RIGHT_MID, -14, 0);
    lv_obj_add_flag(s_flecha, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *l = lv_label_create(s_tarjeta);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_label_set_text(l, "PC escritorio");
    lv_obj_set_style_text_color(l, lv_color_hex(UI_MUTED), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -11);

    s_estado = lv_label_create(s_tarjeta);
    lv_label_set_text(s_estado, "...");
    lv_obj_set_style_text_font(s_estado, UI_FONT_TEXT, 0);
    lv_obj_align(s_estado, LV_ALIGN_CENTER, 0, 10);

    /* La cuenta atras, en grande, en el lugar de la ficha. Solo se ve mientras
     * corre: pintar() las intercambia. */
    s_cuenta = lv_label_create(parent);
    lv_obj_set_style_text_font(s_cuenta, &lv_font_montserrat_48, 0);
    lv_label_set_text(s_cuenta, "");
    lv_obj_align(s_cuenta, LV_ALIGN_CENTER, 0, FILA_ARRIBA - 9);
    lv_obj_add_flag(s_cuenta, LV_OBJ_FLAG_HIDDEN);

    s_cuenta_pie = lv_label_create(parent);
    lv_obj_set_style_text_font(s_cuenta_pie, UI_FONT_TEXT, 0);
    lv_obj_set_style_text_color(s_cuenta_pie, lv_color_hex(UI_MUTED), 0);
    lv_label_set_text(s_cuenta_pie, "");
    lv_obj_align(s_cuenta_pie, LV_ALIGN_CENTER, 0, FILA_ARRIBA + 25);
    lv_obj_add_flag(s_cuenta_pie, LV_OBJ_FLAG_HIDDEN);

    /* La fila de abajo. Las cuatro baldosas comparten el lugar y nunca se ven
     * todas: encendido, candado + apagar; apagado, encender; en la cuenta,
     * cancelar. */
    baldosa_crear(&s_b_candado, parent, CANDADO_W, -(FILA_W - CANDADO_W) / 2,
                  NULL, candado_cb);
    candado_crear(s_b_candado.obj);
    baldosa_crear(&s_b_apagar, parent, APAGAR_W, (FILA_W - APAGAR_W) / 2,
                  LV_SYMBOL_POWER, apagar_cb);
    baldosa_crear(&s_b_encender, parent, FILA_W, 0, LV_SYMBOL_POWER, encender_cb);
    baldosa_crear(&s_b_cancelar, parent, FILA_W, 0, LV_SYMBOL_CLOSE, cancelar_cb);

    pintar();
    s_gen_vista = ha_generacion();
    s_ap_vista = ha_pc_apagado();
    s_en_vista = ha_pc_encender_estado();
    s_cand_vista = ha_pc_candado();
    s_timer = lv_timer_create(tick_cb, 100, NULL);   /* 100 ms: el anillo se dibuja suave */
}

static void pc_close(void)
{
    if (s_timer) { lv_timer_del(s_timer); s_timer = NULL; }
    cerrar_confirm();
    /* El apagado pendiente NO se toca: vive en ha_service justamente para
     * seguir vivo mientras esta vista no existe. */
    s_estado = s_anillo = s_tarjeta = s_arco = s_flecha = NULL;
    s_cuenta = s_cuenta_pie = NULL;
    memset(&s_b_candado, 0, sizeof(s_b_candado));
    memset(&s_b_apagar, 0, sizeof(s_b_apagar));
    memset(&s_b_encender, 0, sizeof(s_b_encender));
    memset(&s_b_cancelar, 0, sizeof(s_b_cancelar));

    /* Los colores cacheados apuntan a objetos que ya no existen: si no se
     * reinician, al volver a abrir la tool el primer pintado se saltea el
     * color por "ya lo tenia" y la ficha arranca del color equivocado. */
    s_col_estado = s_col_tarjeta = s_col_cuenta = 0;
    s_seg_vista = s_enc_vista = -1;
}

const tool_t tool_pc = {
    .name = "PC",
    .icon = LV_SYMBOL_POWER,
    .accent = 0xE74C3C,
    .open = pc_open,
    .close = pc_close,
};
