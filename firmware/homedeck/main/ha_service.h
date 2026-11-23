/*
 * ha_service.h — La casa, vista desde el HomeDeck.
 *
 * Mantiene en memoria el estado de las luces y del servidor escuchando los
 * mismos topics MQTT que usa Home Assistant, y publica los comandos en el
 * topic de cada actuador. Es decir: el HomeDeck le habla DIRECTO a los puentes
 * del servidor, no a la API de HA. Ventajas de hacerlo así:
 *
 *   - no hace falta un token de HA compilado en el firmware;
 *   - si HA se cae, las luces siguen respondiendo (los puentes son autónomos);
 *   - el estado llega solo, retenido: apenas conecta ya sabe cómo está todo.
 *
 * Las escenas sí pasan por HA (son scripts suyos): se piden publicando el
 * nombre en labo/escena/set, que una automatización traduce a script.turn_on.
 *
 * Los callbacks de MQTT corren en la tarea del cliente: acá solo se copian
 * datos a memoria y se sube un contador de generación. La UI compara ese
 * contador en su propio timer y se redibuja cuando cambió.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HA_LUZ_AMPOLLETA = 0,   /* living, Tuya RGB+blanco: brillo y temperatura */
    HA_LUZ_PIEZA,           /* interruptor de techo: solo on/off */
    HA_LUZ_TIRA,            /* tira LED del escritorio: brillo y color */
    HA_LUZ_LAMPARA,         /* lámpara del escritorio, por el relé ESP-01S: on/off */
    HA_LUZ_COUNT
} ha_luz_t;

typedef struct {
    bool online;            /* el puente la alcanza (avail = online) */
    bool on;
    uint8_t brillo;         /* 1..255; 0 si la luz no tiene regulación */
    uint16_t temp_mired;    /* 153 (fría) .. 500 (cálida); 0 si no aplica */
    uint8_t r, g, b;        /* color actual, si la luz es de color */
    bool modo_color;        /* true = está en color; false = blanco/temperatura */
} ha_luz_state_t;

typedef struct {
    bool online;
    float temp_c;
    float cpu_pct;
    float disco_pct;
    uint32_t encendido_min;
} ha_servidor_t;

/* Arranca las suscripciones. Llamar DESPUÉS de mqtt_hub_init(). */
void ha_service_init(void);

/* Nombre para mostrar de cada luz ("Ampolleta", "Luz de techo", "Tira LED",
 * "Lámpara"). */
const char *ha_luz_nombre(ha_luz_t luz);

/* Qué sabe hacer cada luz, para que la UI no dibuje controles inútiles. */
bool ha_luz_tiene_brillo(ha_luz_t luz);
bool ha_luz_tiene_color(ha_luz_t luz);
bool ha_luz_tiene_temperatura(ha_luz_t luz);

/* Copia el estado actual. Devuelve false si el índice no existe. */
bool ha_luz_get(ha_luz_t luz, ha_luz_state_t *out);

/* true si una orden a esa luz puede llegar, y por lo tanto su estado es de
 * fiar: hay broker y su puente está en línea, o -solo la lámpara- el relé
 * contesta por el camino directo (rele_directo.h), aunque no haya ni router
 * ni broker. La UI la usa en vez de mirar el bus: sin ella, con el broker
 * caído la lámpara figuraba "sin señal" aunque se pudiera manejar. */
bool ha_luz_alcanzable(ha_luz_t luz);

/* Comandos. Son "dispara y olvida": el estado real vuelve por MQTT cuando el
 * puente confirma, así que la UI no debe asumir que el cambio ya ocurrió.
 * Mientras tanto, ha_luz_orden() dice si la orden sigue en camino. */
void ha_luz_set_on(ha_luz_t luz, bool on);
void ha_luz_toggle(ha_luz_t luz);
void ha_luz_set_brillo(ha_luz_t luz, uint8_t brillo);        /* 1..255 */
void ha_luz_set_temperatura(ha_luz_t luz, uint16_t mired);   /* 153..500 */
void ha_luz_set_rgb(ha_luz_t luz, uint8_t r, uint8_t g, uint8_t b);

/* --- La orden en camino ---------------------------------------------------
 * Una orden que se manda por el bus no vuelve con un "listo": vuelve con el
 * estado que cambió. Sin seguir esa vuelta, un toque que se perdía se veía
 * igual que uno que todavía no llegaba, y no había forma de saber si esperar o
 * volver a tocar. Lo usan las luces y el candado de la sesión del PC.
 *
 * En las luces la confirmación es el eco: cada puente republica el estado
 * apenas ejecuta una orden (los tres de Python y el relé). Con el relé, que en
 * el WiFi 6 llegó a perder la mitad de los paquetes, perder una pasaba de
 * verdad. Cualquier estado que llegue de esa luz cierra la espera, aunque no
 * sea el pedido: lo que se muestra después es lo real, que es lo que importa. */

typedef enum {
    HA_ORDEN_NADA = 0,        /* nada pendiente: lo que se ve es lo real */
    HA_ORDEN_ENVIANDO,        /* orden enviada, todavía sin confirmar */
    HA_ORDEN_SIN_RESPUESTA,   /* pasó el plazo sin confirmar: se perdió */
} ha_orden_t;

/* Cuánto se espera el eco de una luz. Los puentes contestan en décimas de
 * segundo; el margen es para el relé, que puede tardar en recuperar el WiFi. */
#define HA_LUZ_ACK_TIMEOUT_MS 3000
/* Cuánto queda a la vista el "no llegó" antes de volver al estado a secas. */
#define HA_ORDEN_FALLO_MS     8000

/* En qué anda la última orden a esa luz. */
ha_orden_t ha_luz_orden(ha_luz_t luz);

/* Cuántas luces están encendidas ahora (para el resumen de la casa). */
int ha_luces_encendidas(void);

/* Escenas de HA: "buenas_noches", "modo_peli", "modo_escritorio". */
void ha_escena(const char *nombre);

/* Salud del servidor (topics labo/sensor/macmini). */
bool ha_servidor_get(ha_servidor_t *out);

/* --- PC de escritorio -----------------------------------------------------
 * El PC corre pc_agente.py, que publica su presencia con Last Will y escucha
 * ordenes en labo/nodo/pc/cmd. El apagado se manda con 20 s de gracia: Windows
 * muestra su cartel y todavia se puede cancelar desde aca. */

/* true si el PC esta encendido (presencia por MQTT, no por ping). */
bool ha_pc_encendido(void);

/* "apagar", "cancelar", "bloquear". Ver COMANDOS en pc_agente.py. */
void ha_pc_comando(const char *cmd);

/* Pide el apagado con la gracia dada, en segundos. Viaja en la propia orden
 * ("apagar:600"), y la cuenta la lleva WINDOWS: sobrevive a que el reloj se
 * reinicie o se quede sin red, y "cancelar" la aborta en cualquier momento.
 * Un agente viejo, que no entienda el numero, contesta "desconocido" en vez
 * de apagarse a destiempo. */
void ha_pc_apagar(int segundos);

/* Gracia del apagado en curso, en segundos. Es la que se pidio, no la
 * constante: sirve para dibujar cuanto queda en proporcion. */
int ha_pc_gracia(void);

/* --- El apagado pendiente --------------------------------------------------
 * El agente confirma cada orden en labo/nodo/pc/ack, y escuchar esa
 * confirmacion no es un lujo: el ACL del broker le niega el topic de ordenes a
 * los clientes anonimos, y cuando eso pasa el PC no recibe nada y NO hay error
 * — el broker acepta la suscripcion y despues se queda callado. Sin el ack, el
 * reloj anunciaba "apagando" con la misma cara tanto si el PC habia obedecido
 * como si nunca se habia enterado.
 *
 * Vive aca y no en la vista a proposito: si sales al menu durante los segundos
 * de gracia y volves, el boton de cancelar tiene que seguir estando. */

typedef enum {
    HA_PC_NADA = 0,       /* no hay nada pendiente */
    HA_PC_ESPERANDO,      /* orden enviada, todavia sin confirmar */
    HA_PC_EN_CURSO,       /* el PC confirmo: corre la cuenta regresiva */
    HA_PC_SIN_RESPUESTA,  /* nadie contesto: la orden no le llego */
    HA_PC_RECHAZADO,      /* contesto que no pudo ejecutarla */
    /* Pedimos cancelar y Windows se nego: el apagado ya habia pasado su punto
     * de no retorno (codigo 1116). La cuenta SIGUE corriendo, asi que este no
     * es un estado de reposo: se sigue mostrando el tiempo que queda.
     * Sin este caso, un cancelar rechazado se quedaba en ESPERANDO y a los
     * 3 s degradaba a SIN_RESPUESTA -"El PC no contesto"-, que es justo al
     * reves de lo que paso: el PC contesto, y contesto que no. */
    HA_PC_CANCELAR_FALLO,
    /* El PC contesto "desconocido": recibio la orden y no supo que hacer con
     * ella. En la practica significa una sola cosa -el agente de esa maquina
     * es viejo y no entiende el formato con el tiempo a medida ("apagar:300")-
     * y por eso el mensaje apunta ahi en vez de quedarse en un generico.
     *
     * Mismo caso que CANCELAR_FALLO: sin este estado se quedaba en ESPERANDO y
     * degradaba a SIN_RESPUESTA, diciendo "El PC no contesto" cuando el PC
     * contesto perfectamente. Costo dos rondas de diagnostico descubrirlo. */
    HA_PC_NO_ENTENDIDO,
} ha_pc_apagado_t;

/* Gracia que da pc_agente.py antes de apagar. Si cambias GRACIA_S alla,
 * cambialo aca tambien: es lo que cuenta la pantalla. */
#define HA_PC_GRACIA_S 20

/* Cuanto se espera el ack antes de dar la orden por perdida. */
#define HA_PC_ACK_TIMEOUT_MS 3000

/* En que anda el apagado pedido desde el reloj. */
ha_pc_apagado_t ha_pc_apagado(void);

/* Segundos que faltan para que el PC se apague; 0 si no hay cuenta corriendo. */
int ha_pc_apagado_restante(void);

/* Lo mismo en milisegundos. Existe solo para dibujar: en segundos el anillo
 * de la cuenta avanza a los tirones, y en una cuenta de 20 s se nota. */
int ha_pc_apagado_restante_ms(void);

/* --- Encender el PC ----------------------------------------------------------
 * El reloj no manda el paquete magico: se lo pide a HA (script.encender_pc,
 * por labo/escena/set), que es el que tiene la MAC y esta en la red cableada.
 * HA cuenta lo que va pasando en labo/nodo/pc/wol, y eso es lo que se muestra.
 *
 * Ojo con SIN_AVISO: pc_agente.py arranca al INICIAR SESION, asi que un PC que
 * quedo en la pantalla de login prendio igual y sigue viendose apagado. */

typedef enum {
    HA_PC_ENC_NADA = 0,       /* nada en curso */
    HA_PC_ENC_PEDIDO,         /* pedido a HA, todavia sin respuesta */
    HA_PC_ENC_DESPERTANDO,    /* HA mando el paquete: esperando al agente */
    HA_PC_ENC_HA_NO_CONTESTO, /* HA no acuso recibo: el paquete no salio */
    HA_PC_ENC_SIN_AVISO,      /* salio el paquete y el agente no aparecio */
} ha_pc_encender_t;

/* Cuanto se espera el "enviado" de HA. */
#define HA_PC_WOL_ACK_TIMEOUT_MS 3000
/* Los 3 min de HA mas margen: si HA se cae a mitad de la espera, el reloj no
 * se queda "encendiendo" para siempre. */
#define HA_PC_WOL_ESPERA_MS 200000
/* Cuanto queda a la vista un fallo antes de volver a "apagado". */
#define HA_PC_WOL_FALLO_MS 60000

/* Pide a HA que despierte el PC, y antes deja el permiso firmado para que
 * pc/guardia.py no bloquee la sesion. Devuelve false si el permiso no salio
 * (sin PC_PERMISO_KEY en secrets.h, o sin hora): prende igual, pero pide PIN. */
bool ha_pc_encender(void);

/* En que anda el encendido. Da lo mismo quien lo haya pedido: si fue el panel
 * de HA, el reloj tambien lo muestra. */
ha_pc_encender_t ha_pc_encender_estado(void);

/* Segundos desde que salio el paquete; 0 si no se esta despertando. */
int ha_pc_encender_segundos(void);

/* --- Bloquear y desbloquear --------------------------------------------------
 * El agente cuenta si la sesion esta bloqueada (labo/nodo/pc/bloqueado, lo mira
 * cada 2 s). Bloquear es una orden mas por labo/nodo/pc/cmd. Desbloquear no:
 * va firmado a labo/nodo/pc/desbloquear, con la misma clave que el permiso de
 * entrada y otro texto, y lo hace una tarea SYSTEM del PC que reconecta la
 * sesion a la consola sin pedir el PIN (pc/desbloquear.cmd).
 *
 * El desbloqueo no tiene ack: la unica prueba de que salio bien es que el
 * bloqueo pase a OFF. Por eso los dos esperan eso, y no el ack, cada uno con
 * su plazo. */

/* true si la sesion del PC esta bloqueada (lo ultimo que conto el agente). */
bool ha_pc_bloqueado(void);

void ha_pc_bloquear(void);

/* Devuelve false si el pedido no salio: sin PC_PERMISO_KEY en secrets.h, sin
 * hora (el agente rechaza un pedido de mas de 30 s) o sin bus. */
bool ha_pc_desbloquear(void);

/* En que anda el ultimo bloquear o desbloquear pedido desde el reloj. */
ha_orden_t ha_pc_candado(void);

/* Bloquear tarda lo que el agente en volver a mirar (2 s). Desbloquear, mucho
 * mas: la tarea desconecta la sesion, espera 8 s y la reconecta. */
#define HA_PC_BLOQUEO_TIMEOUT_MS     8000
#define HA_PC_DESBLOQUEO_TIMEOUT_MS 20000

/* --- El monitor de recursos --------------------------------------------------
 * pc_agente.py mide lo del Administrador de tareas, mas los FPS, y lo manda en
 * labo/nodo/pc/monitor una vez por segundo, pero solo mientras alguien mira:
 * la pantalla Rendimiento llama a ha_pc_monitor_pedir() cada 5 s, y sin ese
 * pedido el PC no mide nada. Lo que no se pudo medir llega como NAN (los
 * enteros, -1), y la pantalla muestra "--" en vez de un cero que mentiria. */

typedef struct {
    float cpu, cpu_mhz;             /* %, MHz */
    float ram, ram_usada, ram_total;    /* %, GB, GB */
    float disco;                    /* % de tiempo activo, el disco mas ocupado */
    float red_rx, red_tx;           /* bytes/s, la placa con mas trafico */
    float gpu, gpu_temp;            /* %, °C */
    float vram, vram_total;         /* GB */
    int fps;                        /* -1: nada al frente que RTSS cuente */
    bool rtss;                      /* RTSS abierto: sin el no hay FPS */
    int procesos;
    int encendido_min;
    char app[32];                   /* la que da los FPS, sin el .exe */
    char gpu_nombre[48];
} ha_pc_monitor_t;

/* Mas viejo que esto, el dato ya no vale: el PC se apago, se fue de la red o
 * su agente no sabe medir (uno anterior al 28-10-2026 no contesta). */
#define HA_PC_MONITOR_VIGENTE_MS 3500
/* Cada cuanto se avisa que alguien mira. El agente sigue midiendo 12 s
 * despues del ultimo aviso. */
#define HA_PC_MONITOR_PEDIR_MS   5000

/* Copia lo ultimo medido. false si no hay nada vigente. */
bool ha_pc_monitor_get(ha_pc_monitor_t *out);

/* Avisa al agente que alguien esta mirando (labo/nodo/pc/monitor/ver). */
void ha_pc_monitor_pedir(void);

/* El juego al frente en el PC (labo/nodo/pc/juego, retenido): lo publica
 * pc_agente.py cuando RTSS le cuenta cuadros por mas de 6 s, y lo saca tras
 * 20 s sin juego. true y su nombre en 'app' si hay uno y el PC esta
 * encendido; un "jugando" retenido de un PC que se apago no cuenta. */
bool ha_pc_jugando(char *app, size_t n);

/* -------------------------------------------------- historial del servidor
 * Las ultimas 24 h de temperatura, CPU y disco, en tramos de 10 min. Las arma
 * el monitor del servidor desde los CSV del logger y las publica retenidas en
 * labo/historial/macmini/<temp|cpu|disco> cada 10 min (pi_monitor.py). Las
 * dibuja Historial, que se abre tocando un aro en Casa. */
typedef enum {
    HA_HIST_TEMP = 0,
    HA_HIST_CPU,
    HA_HIST_DISCO,
    HA_HIST_COUNT
} ha_hist_t;

#define HA_HIST_TRAMOS   144
#define HA_HIST_SIN_DATO INT16_MIN      /* un tramo sin lecturas */

typedef struct {
    int16_t v[HA_HIST_TRAMOS];      /* el promedio de cada tramo, del mas viejo al de ahora */
    int16_t min, max;               /* de las lecturas, no de los promedios */
    uint16_t paso_min;
    uint32_t hasta;                 /* epoch del fin del ultimo tramo */
} ha_historial_t;

/* Copia el ultimo historial de 'que'. false si todavia no llego ninguno. */
bool ha_historial_get(ha_hist_t que, ha_historial_t *out);

/* Presencia, publicada por HA en labo/estado/presencia. */
bool ha_hay_alguien(void);

/* El sol, publicado por HA en labo/estado/sol ("arriba" / "abajo", retenido;
 * automatizacion publicar_sol). Es lo que ya manda en las luces de la casa: en
 * Chile el atardecer se mueve tres horas entre junio y enero, y una hora fija
 * acierta pocos meses al año.
 *   HA_SOL_NS     todavia no llego (HA caido, recien arrancado): quien lo use
 *                 tiene que tener un plan B, normalmente la hora de siempre
 *   HA_SOL_ARRIBA / HA_SOL_ABAJO */
typedef enum { HA_SOL_NS = 0, HA_SOL_ARRIBA, HA_SOL_ABAJO } ha_sol_t;
ha_sol_t ha_sol(void);

/* --- El clima ---------------------------------------------------------------
 * Lo publica HA retenido en labo/estado/clima, y lo republica cada hora:
 *   {"t":12.3,"max":19,"min":8,"cond":"cloudy","lluvia":"15:00","ts":1795412345}
 * 'cond' es la condicion de HA tal cual, en ingles (sunny, cloudy, rainy...);
 * 'lluvia' la hora de la primera hora con lluvia en las proximas 12 h, o "" si
 * no llueve; 'ts' cuando lo publico HA. Lo usa el "Buenos dias" (buenos_dias.c).
 *
 * t, cond y ts son obligatorios: sin ts no hay como saber si el dato sirve, y
 * sin los otros no hay nada que decir. max y min pueden faltar. */

#define HA_CLIMA_NS INT16_MIN       /* max o min que no vino */

typedef struct {
    float t;                        /* °C, ahora */
    int max, min;                   /* °C, del dia; HA_CLIMA_NS si no vino */
    char cond[24];                  /* la de HA, en ingles */
    char lluvia[6];                 /* "HH:MM", o "" si no llueve */
    uint32_t ts;                    /* epoch de cuando lo publico HA */
} ha_clima_t;

/* Mas viejo que esto, ya no se anuncia: HA lo republica cada hora, asi que
 * tres sin llegar quieren decir que HA no esta publicando. */
#define HA_CLIMA_VIGENTE_S (3 * 3600)

/* Copia el ultimo clima. false si nunca llego, o si HA borro el retenido. */
bool ha_clima(ha_clima_t *out);

/* true si 'c' sirve para anunciarlo a la hora 'ahora' (epoch): hay hora de
 * verdad (SNTP, o la guardada en NVS) y el dato tiene menos de
 * HA_CLIMA_VIGENTE_S. Se acepta igual uno "del futuro" dentro del mismo margen:
 * es el reloj atrasado de recien arrancado, no un dato raro. */
bool ha_clima_vigente(const ha_clima_t *c, int64_t ahora);

/* --- Las horas de juego -------------------------------------------------------
 * HA cuenta cuanto se jugo, con el mismo labo/nodo/pc/juego del modo juego, y
 * lo publica retenido en labo/estado/juego cuando cambia:
 *   {"hoy_min":135,"semana_min":540}       (la semana, desde el lunes)
 * Lo muestra Rendimiento. */

/* Los minutos de hoy y de la semana. false si nunca llego (y entonces no se
 * toca nada). Cualquiera de los dos punteros puede ser NULL. */
bool ha_juego_tiempo(int *hoy_min, int *semana_min);

/* Sube cada vez que cambia CUALQUIER dato. La UI guarda el valor y se redibuja
 * solo cuando cambió, en vez de repintar en cada vuelta del timer. */
uint32_t ha_generacion(void);

#ifdef __cplusplus
}
#endif
