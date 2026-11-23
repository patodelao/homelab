// Nodo rele ESP-01S - interruptor/luz WiFi + MQTT + OTA para el home-lab.
//
// Expone el rele como LUZ on/off en Home Assistant (MQTT Discovery: se agrega
// solo) y queda en la flota siguiendo las convenciones del minitool:
//
//   labo/nodo/<NODE_ID>/set     <- comando: "ON" / "OFF" / "toggle"
//   labo/nodo/<NODE_ID>/state   -> estado real "ON" / "OFF"         [retain]
//   labo/nodo/<NODE_ID>/status  -> "online" / "offline" (LWT)       [retain]
//   labo/nodo/<NODE_ID>/ip      -> IP del nodo (para el OTA)         [retain]
//   labo/nodo/<NODE_ID>/version -> commit del firmware (version.py)   [retain]
//   labo/nodo/<NODE_ID>/cmd     <- "reset" / "estado"
//   labo/sensor/<NODE_ID>/rssi|uptime|heap  -> telemetria de salud  [retain]
//   labo/sensor/<NODE_ID>/directo -> JSON: lo que le llega al camino directo [retain]
//   labo/config/<NODE_ID>/tx_dbm <- potencia WiFi en dBm             [retain]
//   homeassistant/light/<HA_UID>/config     -> discovery para HA    [retain]
//
// Se resincroniza solo: si HA rearranca (publica homeassistant/status = online),
// el nodo re-anuncia su discovery + estado, para no quedar como "no disponible".
//
// Ademas escucha al HomeDeck DIRECTO, por ESP-NOW, sin router ni broker: si se
// cae el WiFi de la casa o el Mac mini, la lampara se sigue manejando desde el
// reloj. Ver "El camino directo" mas abajo.
//
// Estado al encender: configurable (POWER_ON_STATE): siempre OFF (default, seguro),
// siempre ON, o restaurar el ultimo estado (guardado en flash) — util para una
// lampara que "recuerda" tras un corte de luz.
//
// Broker: la Mosquitto del servidor del home-lab (Mac mini, 192.168.1.104),
// anonima en la LAN. HA corre en esa misma maquina, asi que el nodo se
// autoanuncia a HA publicando su discovery en homeassistant/. La IP del broker
// y la fija del nodo (.61) viven en include/red_casa.h.
//
// Hardware: en el modulo rele para ESP-01S el rele cuelga de GPIO0 (via un
// transistor). GPIO0 es TAMBIEN el pin de boot -> hay un "click" inevitable al
// arrancar; ponemos el rele en OFF apenas corre setup().
//
// Flasheo la 1ra vez por cable (jumper IO0->GND, ver README). Despues por OTA
// (pio run -e rele_ota -t upload), sin volver a tocar el hardware.

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ArduinoOTA.h>
#include <EEPROM.h>
#include <PubSubClient.h>
#include <espnow.h>
#include <user_interface.h>        // wifi_set_channel
#include <bearssl/bearssl_hmac.h>
#include "red_casa.h"
#include "rele_directo_trama.h"    // firmware/comun: el formato que comparte con el reloj

// --- Config: EDITAR ANTES DE FLASHEAR --------------------------------------
//
// Las credenciales NO van aca: viven en secrets.ini (ignorado por git) y
// PlatformIO las inyecta como -D al compilar (copia secrets.ini.example).
#ifndef WIFI_SSID
#define WIFI_SSID     "cambiame"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "cambiame"
#endif
#ifndef OTA_PASSWORD
#define OTA_PASSWORD  "cambiame"
#endif

// Identificador del nodo (sin espacios ni '/'). Define topics, hostname y OTA.
#define NODE_ID   "rele"
// Nombre lindo que se ve en Home Assistant (podes renombrarlo despues en HA).
// De el sale el entity_id: light.lampara_escritorio.
#define HA_NAME   "Lámpara escritorio"
// unique_id / identifiers en HA. Estable: NO lo cambies una vez creado.
#define HA_UID    "labo_rele"

// Que hace el rele al arrancar (o al volver la luz tras un corte):
//   0 = siempre OFF (seguro, por defecto)
//   1 = siempre ON
//   2 = restaurar el ultimo estado (se guarda en flash en cada cambio)
#define POWER_ON_STATE  0

// En la flash (EEPROM emulada) van dos cosas, cada una con su marca:
//   [0..1] el ultimo estado del rele, si POWER_ON_STATE == 2
//   [2..3] el canal del router, para esperar al reloj ahi aunque el nodo
//          arranque sin router (tras un corte de luz, por ejemplo)
// Se escriben solo cuando cambian, asi que la flash no se gasta.
#define EE_MAGIC        0xA5      // marca "hay un estado valido guardado"
#define EE_MAGIC_CANAL  0x5C      // marca "hay un canal guardado"
#define EE_SIZE         8

// --- Hardware --------------------------------------------------------------
// El rele cuelga de GPIO0 en el modulo para ESP-01S.
#define RELE_PIN  0
// Nivel activo del rele. La prueba (pio run -e prueba) lo dice antes de
// instalar; si aun asi al mandar "ON" el rele queda al REVES de lo que dice el
// Serial, invierte estos dos (RELE_ON = LOW, RELE_OFF = HIGH) y reflashea.
#define RELE_ON   HIGH
#define RELE_OFF  LOW

// LED azul de a bordo del ESP-01S (GPIO2, activo en LOW): senal de vida.
#define LED_PIN   2

// --- MQTT ------------------------------------------------------------------
// Broker (MQTT_BROKER / MQTT_PORT): en include/red_casa.h. Anonimo: alcanza para
// la luz, pero la ACL del broker le niega a los anonimos labo/nodo/+/cmd, asi
// que el "reset" remoto solo llega si se definen MQTT_USER/MQTT_PASS.
#ifndef MQTT_USER
#define MQTT_USER NULL     // anonimo
#endif
#ifndef MQTT_PASS
#define MQTT_PASS NULL
#endif

#define TOPIC_STATUS "labo/nodo/"   NODE_ID "/status"
#define TOPIC_IP     "labo/nodo/"   NODE_ID "/ip"
#define TOPIC_VER    "labo/nodo/"   NODE_ID "/version"
#ifndef FW_VERSION
#define FW_VERSION   "sin-version"
#endif
#define TOPIC_SET    "labo/nodo/"   NODE_ID "/set"
#define TOPIC_STATE  "labo/nodo/"   NODE_ID "/state"
#define TOPIC_CMD    "labo/nodo/"   NODE_ID "/cmd"
#define TOPIC_RSSI   "labo/sensor/" NODE_ID "/rssi"
#define TOPIC_UPTIME "labo/sensor/" NODE_ID "/uptime"
#define TOPIC_HEAP   "labo/sensor/" NODE_ID "/heap"
#define TOPIC_DIRECTO "labo/sensor/" NODE_ID "/directo"   // como anda el camino directo
#define TOPIC_DISC   "homeassistant/light/" HA_UID "/config"
#define TOPIC_HA     "homeassistant/status"   // HA avisa "online"/"offline" al (re)arrancar
#define TOPIC_TX     "labo/config/" NODE_ID "/tx_dbm"   // potencia WiFi, retenido (ver abajo)

// Potencia de transmision del WiFi, en dBm (el ESP8266 admite 0 a 20,5). A tope,
// pegado al router (-39 dBm), el router no le entendia bien. Barrido medido en
// la placa del rele (20-10-2026, 150 pings c/u): 8 y 11 dBm -> 0 % de perdida,
// 14 -> 0,7 %, 17 -> 12 %, 20,5 -> 63 %. Se ajusta sin flashear con un retenido
// en TOPIC_TX; borrarlo vuelve a este valor.
static const float TX_DBM_DEFAULT = 13.0f;   // 23-11-2026: el directo al HomeDeck (ver README)

// --- El camino directo (ESP-NOW) --------------------------------------------
// El formato de la trama y por que va firmada asi: firmware/comun/rele_directo_trama.h.
//
// La clave viene de secrets.ini (directo_clave) y es la misma del secrets.h del
// reloj. Vacia, el camino queda cerrado: sin clave cualquiera podria firmar.
#ifndef DIRECTO_CLAVE
#define DIRECTO_CLAVE ""
#endif

// Sin router, la radio se queda quieta en su canal. Si no, el ESP8266 recorre
// los 13 canales buscandolo, y el reloj -que lo espera en el de siempre- lo
// encuentra de vez en cuando. Asi que tras ESTACIONAR_MS sin red deja de
// buscar, y cada REINTENTO_MS sale a buscar el router durante BUSQUEDA_MS.
static const unsigned long ESTACIONAR_MS = 10000;
static const unsigned long REINTENTO_MS  = 60000;
static const unsigned long BUSQUEDA_MS   = 8000;

// Config de MQTT Discovery para HA (luz on/off). name:null -> la entidad hereda
// el nombre del device y NO se duplica el id (leccion del sensor del PC). Es todo
// literal de compilacion, asi que no necesita snprintf.
static const char DISCOVERY[] =
  "{"
    "\"name\":null,"
    "\"unique_id\":\"" HA_UID "\","
    "\"icon\":\"mdi:desk-lamp\","
    "\"command_topic\":\"" TOPIC_SET "\","
    "\"state_topic\":\"" TOPIC_STATE "\","
    "\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
    "\"availability_topic\":\"" TOPIC_STATUS "\","
    "\"payload_available\":\"online\",\"payload_not_available\":\"offline\","
    "\"device\":{\"identifiers\":[\"" HA_UID "\"],\"name\":\"" HA_NAME "\","
                "\"manufacturer\":\"ESP-01S\",\"model\":\"rele WiFi\"}"
  "}";

static const unsigned long TELEMETRIA_MS = 60000;
static const unsigned long RESCATE_MS    = 15UL * 60UL * 1000UL;

// --- Globales --------------------------------------------------------------
WiFiClient   wifiClient;
PubSubClient mqtt(wifiClient);

static bool          s_rele = false;             // estado logico del rele
static char          clientId[32];
static unsigned long ultimaTelemetria = 0;
static unsigned long s_sinWifiMs  = 0;
static unsigned long s_proxMqtt   = 0;
static unsigned long s_esperaMqtt = 3000;

static uint8_t       s_canal = 0;          // canal del router: el ultimo en que conecto
static bool          s_estacionado = false;
static bool          s_buscando = false;   // estacionado, pero saliendo a buscar el router
static unsigned long s_tEstacion = 0;

// Lo que llega por ESP-NOW se encola aca y se procesa en loop(): el callback
// corre en el contexto del SDK, donde no se puede publicar por MQTT. Son 4
// lugares; si se llenan se pierde la trama, y el reloj la reenvia.
#define RX_N 4
static directo_trama_t s_rx[RX_N];
static volatile uint8_t s_rxIn = 0, s_rxOut = 0;
static bool          s_directo = false;    // ESP-NOW arrancado, y con clave
static uint32_t      s_sesion = 0;         // se sortea al arrancar
static uint32_t      s_ultimaOrden = 0;    // contador de la ultima orden aceptada
static uint32_t      s_ultimoNonce = 0;    // y su nonce: asi se reconoce un reenvio
// Para la telemetria: sin monitor serie, es la unica forma de saber si al
// nodo le llega algo, y si la firma cierra.
static uint32_t      s_nRecibidas = 0, s_nFirmaMala = 0, s_nRespuestas = 0, s_nErrorEnvio = 0;
static uint8_t       DIFUSION[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

static void parpadeo() {   // senal de vida en el LED de a bordo
  digitalWrite(LED_PIN, LOW);
  delay(20);
  digitalWrite(LED_PIN, HIGH);
}

#if POWER_ON_STATE == 2
// Guarda el estado en flash para restaurarlo en el proximo arranque. Solo se
// llama cuando el estado CAMBIA, para no desgastar la flash de mas.
static void guardarEstado(bool on) {
  EEPROM.write(0, EE_MAGIC);
  EEPROM.write(1, on ? 1 : 0);
  EEPROM.commit();
}
#endif

static void guardarCanal(uint8_t c) {
  EEPROM.write(2, EE_MAGIC_CANAL);
  EEPROM.write(3, c);
  EEPROM.commit();
}

static uint8_t canalGuardado() {
  if (EEPROM.read(2) != EE_MAGIC_CANAL) return 0;
  uint8_t c = EEPROM.read(3);
  return (c >= 1 && c <= 13) ? c : 0;
}

// Estado con el que arranca el rele, segun POWER_ON_STATE.
static bool estadoInicial() {
#if POWER_ON_STATE == 1
  return true;
#elif POWER_ON_STATE == 2
  if (EEPROM.read(0) == EE_MAGIC) return EEPROM.read(1) != 0;
  return false;   // primera vez: sin dato guardado -> OFF
#else
  return false;   // 0 = siempre OFF
#endif
}

static void aplicarRele(bool on) {
  bool cambio = (on != s_rele);
  s_rele = on;
  digitalWrite(RELE_PIN, on ? RELE_ON : RELE_OFF);
#if POWER_ON_STATE == 2
  if (cambio) guardarEstado(on);   // recuerda el estado para el proximo arranque
#else
  (void)cambio;
#endif
}

static void publicarEstado() {
  mqtt.publish(TOPIC_STATE, s_rele ? "ON" : "OFF", true);
  Serial.printf("rele -> %s\n", s_rele ? "ON" : "OFF");
}

// Re-anuncia discovery + estado. Se usa al conectar y cuando HA reaparece.
static void anunciar() {
  mqtt.publish(TOPIC_DISC, DISCOVERY, true);   // HA agrega la luz sola
  publicarEstado();                            // estado actual, retenido
}

// --- El camino directo: el reloj sin router ni broker -----------------------

static void directoRecibir(uint8_t *mac, uint8_t *data, uint8_t len) {
  (void)mac;                                // se contesta por difusion: ver directoResponder
  s_nRecibidas++;
  if (len != sizeof(directo_trama_t)) return;
  uint8_t sig = (s_rxIn + 1) % RX_N;
  if (sig == s_rxOut) return;               // llena: el reloj reenvia
  memcpy(&s_rx[s_rxIn], data, sizeof(directo_trama_t));
  s_rxIn = sig;
}

static void directoFirmar(const directo_trama_t *t, uint8_t out[16]) {
  br_hmac_key_context kc;
  br_hmac_key_init(&kc, &br_sha256_vtable, DIRECTO_CLAVE, strlen(DIRECTO_CLAVE));
  br_hmac_context hc;
  br_hmac_init(&hc, &kc, 16);               // recortada a 16 bytes
  br_hmac_update(&hc, t, DIRECTO_FIRMADOS);
  br_hmac_out(&hc, out);
}

static bool directoFirmaOk(const directo_trama_t *t) {
  uint8_t f[16];
  directoFirmar(t, f);
  // Sin cortar en el primer byte distinto: asi el tiempo no delata cuantos acerto.
  uint8_t d = 0;
  for (int i = 0; i < 16; i++) d |= f[i] ^ t->firma[i];
  return d == 0;
}

static void directoResponder(const directo_trama_t *q, uint8_t resultado) {
  directo_trama_t r;
  memset(&r, 0, sizeof(r));
  r.version   = DIRECTO_VERSION;
  r.tipo      = DIRECTO_ESTADO;
  r.valor     = s_rele ? 1 : 0;
  r.resultado = resultado;
  r.sesion    = s_sesion;
  r.contador  = s_ultimaOrden;
  r.nonce     = q->nonce;
  directoFirmar(&r, r.firma);
  // Por difusion y no al reloj: de a uno, el ESP8266 pone la MAC de destino
  // tambien en la direccion 3 (la del BSSID), donde ESP-NOW lleva ff:ff:..., y
  // el ESP-IDF 5 del reloj descarta la trama. Se vio con el reloj escuchando el
  // aire (28-10-2026): las respuestas llegaban, dirigidas a el, y ESP-NOW no
  // las entregaba. La firma y el nonce protegen igual; el reloj reintenta solo.
  if (esp_now_send(DIFUSION, (uint8_t *)&r, sizeof(r)) != 0) s_nErrorEnvio++;
  s_nRespuestas++;
}

static void directoProcesar() {
  while (s_rxOut != s_rxIn) {
    directo_trama_t t = s_rx[s_rxOut];
    s_rxOut = (s_rxOut + 1) % RX_N;

    // Ajena o falsa: ni se contesta.
    if (t.version != DIRECTO_VERSION) continue;
    if (!directoFirmaOk(&t)) { s_nFirmaMala++; continue; }

    if (t.tipo == DIRECTO_CONSULTA) {
      directoResponder(&t, DIRECTO_RES_CONSULTA);
      continue;
    }
    if (t.tipo != DIRECTO_ORDEN) continue;

    // El reenvio de la ultima que se cumplio: se contesta sin volver a
    // aplicarla. Si entretanto HA cambio la lampara, repetirla la desharia.
    if (t.sesion == s_sesion && t.contador == s_ultimaOrden && t.nonce == s_ultimoNonce) {
      directoResponder(&t, DIRECTO_RES_APLICADA);
      continue;
    }
    // De otra sesion, o un numero ya visto: vieja o repetida por alguien.
    if (t.sesion != s_sesion || t.contador <= s_ultimaOrden) {
      Serial.printf("directo: orden desfasada (sesion %08X, n %u)\n", t.sesion, t.contador);
      directoResponder(&t, DIRECTO_RES_DESFASADA);
      continue;
    }

    s_ultimaOrden = t.contador;
    s_ultimoNonce = t.nonce;
    aplicarRele(t.valor != 0);
    Serial.printf("directo: orden n %u\n", t.contador);
    directoResponder(&t, DIRECTO_RES_APLICADA);
    publicarEstado();        // HA se entera ya si hay broker; si no, al reconectar
  }
}

// Va despues de WiFi.mode(): ESP-NOW necesita la radio en modo estacion.
static void directoIniciar() {
  s_sesion = ESP.random();
  if (!s_sesion) s_sesion = 1;              // 0 es "no la conozco" en el reloj
  if (!DIRECTO_CLAVE[0]) {
    Serial.println("directo: sin directo_clave en secrets.ini, camino cerrado");
    return;
  }
  if (esp_now_init() != 0) {
    Serial.println("directo: ESP-NOW no arranco");
    return;
  }
  esp_now_set_self_role(ESP_NOW_ROLE_COMBO);
  esp_now_register_recv_cb(directoRecibir);
  esp_now_add_peer(DIFUSION, ESP_NOW_ROLE_COMBO, 0, NULL, 0);
  s_directo = true;
  Serial.printf("directo: escuchando (sesion %08X)\n", s_sesion);
}

// --- Callback MQTT: comando de la luz + ordenes + resync con HA -------------
static void on_mqtt(char *topic, byte *payload, unsigned int len) {
  char b[16];
  unsigned int n = len < sizeof(b) - 1 ? len : sizeof(b) - 1;
  memcpy(b, payload, n);
  b[n] = '\0';

  if (strcmp(topic, TOPIC_SET) == 0) {
    if (!strcasecmp(b, "ON") || !strcmp(b, "1") || !strcasecmp(b, "true")) {
      aplicarRele(true);
    } else if (!strcasecmp(b, "OFF") || !strcmp(b, "0") || !strcasecmp(b, "false")) {
      aplicarRele(false);
    } else if (!strcasecmp(b, "toggle")) {
      aplicarRele(!s_rele);
    } else {
      return;                       // payload desconocido: ignorar
    }
    publicarEstado();
    return;
  }

  if (strcmp(topic, TOPIC_HA) == 0) {
    // HA (re)arranco: re-anunciamos para que la luz no quede "no disponible" ni
    // desincronizada tras un reinicio de Home Assistant.
    if (!strncmp(b, "online", 6)) {
      Serial.println("HA online: re-anunciando");
      anunciar();
    }
    return;
  }

  if (strcmp(topic, TOPIC_TX) == 0) {
    float dbm = n ? atof(b) : TX_DBM_DEFAULT;    // retenido borrado: el default
    if (dbm < 0.0f || dbm > 20.5f) return;
    WiFi.setOutputPower(dbm);
    Serial.printf("WiFi: potencia %.1f dBm\n", dbm);
    return;
  }

  if (strcmp(topic, TOPIC_CMD) == 0) {
    Serial.printf("CMD: %s\n", b);
    if (!strcmp(b, "reset") || !strcmp(b, "reiniciar")) {
      mqtt.loop();                  // dale tiempo a salir antes del reset
      delay(200);
      ESP.restart();
    } else if (!strcmp(b, "estado")) {
      publicarEstado();
    }
    return;
  }
}

// --- Conectividad (no bloqueante) ------------------------------------------
static void wifiIniciar() {
  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  // Sin ahorro de energia: con el modem sleep por defecto el radio duerme entre
  // beacons y lo que llega espera ahi. Medido con la prueba (20-10-2026): el OTA
  // contestaba con 2,5 s de atraso o nunca, y una orden de HA tardaria lo mismo.
  // Va enchufado a la corriente, asi que dormir no ahorra nada que importe.
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  // Solo 802.11g: el router de la casa (Mitrastar GPT-2742GX4X5, WiFi 6) y el
  // ESP8266 negociando 802.11n no se entienden: con -35 dBm perdia la mitad de
  // los paquetes, tardaba ~30 s en "ver" la red al arrancar y el broker lo
  // cortaba por keepalive cada 23 s (20-10-2026). Con el router viejo andaba.
  // Para un rele, la velocidad de 11g sobra.
  //   Ojo: en 11g a secas este ESP8266 NO OYE 802.11b, y ESP-NOW usa 11b por
  // defecto. Por eso el reloj le manda el camino directo a 6 Mbps. (Ademas, en
  // 11n y con la potencia baja de ahora, 320 pings dieron 0 % de perdida el
  // 28-10-2026: lo que rompia el 11n quiza era la potencia, no el 11n.)
  WiFi.setPhyMode(WIFI_PHY_MODE_11G);
  WiFi.setOutputPower(TX_DBM_DEFAULT);   // hasta que llegue el retenido de TOPIC_TX
  WiFi.hostname(NODE_ID);
  bool fija = ipFijaSiEsLaCasa(WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("WiFi: conectando a \"%s\" con %s...\n", WIFI_SSID, fija ? "IP fija " STATIC_IP : "DHCP");
}

// Deja la radio quieta en el canal del router, donde la busca el reloj.
static void estacionar() {
  WiFi.disconnect();                 // corta la busqueda en curso
  wifi_set_channel(s_canal);
  s_buscando = false;
  s_tEstacion = millis();
}

static void wifiMantener() {
  unsigned long ahora = millis();
  if (WiFi.status() == WL_CONNECTED) {
    if (s_sinWifiMs) {
      Serial.printf("WiFi: conectado. IP %s  RSSI %d dBm\n",
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
      s_sinWifiMs = 0;
    }
    if (s_estacionado) {             // volvio el router
      s_estacionado = s_buscando = false;
      WiFi.setAutoReconnect(true);
    }
    uint8_t c = WiFi.channel();
    if (c != s_canal) { s_canal = c; guardarCanal(c); }
    return;
  }
  if (!s_sinWifiMs) {
    s_sinWifiMs = ahora ? ahora : 1;
    Serial.println("WiFi: caida, reintentando en segundo plano");
  } else if (ahora - s_sinWifiMs >= RESCATE_MS && !s_rele) {
    // Solo con la lampara apagada: reiniciar la apaga, y sin router puede
    // ser justo que la esten usando por el camino directo.
    Serial.println("WiFi: sin red hace rato, reiniciando el nodo");
    delay(100);
    ESP.restart();
  }

  // Sin camino directo, o sin un canal donde esperar (nunca vio el router):
  // que el SDK lo busque sin parar, como siempre.
  if (!s_directo || !s_canal) return;
  if (!s_estacionado) {
    if (ahora - s_sinWifiMs < ESTACIONAR_MS) return;
    Serial.printf("WiFi: sin router; espero al reloj en el canal %u y lo busco cada %lu s\n",
                  s_canal, REINTENTO_MS / 1000);
    WiFi.setAutoReconnect(false);
    s_estacionado = true;
    estacionar();
  } else if (!s_buscando && ahora - s_tEstacion >= REINTENTO_MS) {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    s_buscando = true;
    s_tEstacion = ahora;
  } else if (s_buscando && ahora - s_tEstacion >= BUSQUEDA_MS) {
    estacionar();                    // no aparecio: de vuelta a esperar
  }
}

// Se suscribe, saluda y se anuncia; se llama en cada (re)conexion al broker.
static void mqttAlConectar() {
  Serial.println("MQTT: conectado");
  mqtt.publish(TOPIC_STATUS, "online", true);
  mqtt.publish(TOPIC_IP, WiFi.localIP().toString().c_str(), true);
  mqtt.publish(TOPIC_VER, FW_VERSION, true);
  anunciar();                     // discovery + estado
  mqtt.subscribe(TOPIC_SET);
  mqtt.subscribe(TOPIC_CMD);
  mqtt.subscribe(TOPIC_HA);       // para resincronizar si HA rearranca
  mqtt.subscribe(TOPIC_TX);       // potencia WiFi (retenido)
}

static void mqttMantener() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (mqtt.connected()) { s_esperaMqtt = 3000; return; }

  unsigned long ahora = millis();
  if (s_proxMqtt && ahora - s_proxMqtt < s_esperaMqtt) return;
  s_proxMqtt = ahora ? ahora : 1;

  Serial.printf("MQTT: conectando a %s:%d como %s ...\n", MQTT_BROKER, MQTT_PORT, clientId);
  // LWT: deja "offline" retenido si el nodo cae sin avisar. user/pass NULL = anonimo.
  if (mqtt.connect(clientId, MQTT_USER, MQTT_PASS, TOPIC_STATUS, 1, true, "offline")) {
    mqttAlConectar();
    s_esperaMqtt = 3000;
  } else {
    s_esperaMqtt = s_esperaMqtt < 60000 ? s_esperaMqtt * 2 : 60000;
    Serial.printf("MQTT: fallo (rc=%d), reintento en %lu s\n", mqtt.state(), s_esperaMqtt / 1000);
  }
}

// --- OTA: actualizar por WiFi, sin desmontar el nodo ------------------------
static void otaIniciar() {
  ArduinoOTA.setHostname(NODE_ID);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { Serial.println("OTA: recibiendo firmware nuevo"); });
  ArduinoOTA.onEnd([]()   { Serial.println("\nOTA: listo, reiniciando"); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("OTA: error %u\n", e); });
  ArduinoOTA.begin();
  Serial.println("OTA: activo (pio run -e " NODE_ID "_ota -t upload)");
}

static void publicarTelemetria() {
  char buf[16];
  snprintf(buf, sizeof(buf), "%d", WiFi.RSSI());                mqtt.publish(TOPIC_RSSI, buf, true);
  snprintf(buf, sizeof(buf), "%lu", millis() / 60000UL);        mqtt.publish(TOPIC_UPTIME, buf, true);
  snprintf(buf, sizeof(buf), "%.1f", ESP.getFreeHeap() / 1024.0f); mqtt.publish(TOPIC_HEAP, buf, true);
  char dir[160];
  snprintf(dir, sizeof(dir),
           "{\"activo\":%s,\"canal\":%u,\"recibidas\":%u,\"firma_mala\":%u,\"respuestas\":%u,"
           "\"error_envio\":%u}",
           s_directo ? "true" : "false", WiFi.channel(), s_nRecibidas, s_nFirmaMala, s_nRespuestas,
           s_nErrorEnvio);
  mqtt.publish(TOPIC_DIRECTO, dir, true);
  Serial.printf("Salud -> RSSI %d dBm   uptime %lu min   heap %.1f kB\n",
                WiFi.RSSI(), millis() / 60000UL, ESP.getFreeHeap() / 1024.0f);
}

void setup() {
  // Rele en OFF lo ANTES posible: GPIO0 es pin de boot y arranca en HIGH, asi que
  // con rele activo-en-alto hay un "click" breve inevitable; lo cortamos ya.
  pinMode(RELE_PIN, OUTPUT);
  digitalWrite(RELE_PIN, RELE_OFF);
  s_rele = false;

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);       // LED apagado (activo en LOW)

  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println("=== ESP-01S rele: WiFi + MQTT + OTA ===");
  Serial.printf("Nodo: %s   set:%s   state:%s\n", NODE_ID, TOPIC_SET, TOPIC_STATE);

  EEPROM.begin(EE_SIZE);
  s_canal = canalGuardado();
  // Estado inicial segun POWER_ON_STATE (por defecto OFF). Si toca ON, lo ponemos
  // ahora (tras el OFF de arranque): el rele hace off->on una vez, sin loops.
  if (estadoInicial()) {
    s_rele = true;
    digitalWrite(RELE_PIN, RELE_ON);
    Serial.println("Estado inicial: ON");
  }

  snprintf(clientId, sizeof(clientId), "esp8266-%s-%06X", NODE_ID, ESP.getChipId());

  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  mqtt.setCallback(on_mqtt);
  mqtt.setBufferSize(512);           // la discovery de HA supera los 256 B por defecto
  mqtt.setSocketTimeout(8);          // no colgar el loop/OTA 15 s si el broker esta caido
  // Con el Mac mini apagado, cada intento de conectar al broker esperaba 5 s el
  // TCP, y en ese rato el loop no atendia al reloj: la orden directa llegaba
  // tarde justo cuando hacia falta. En la LAN, 1,5 s sobra.
  wifiClient.setTimeout(1500);

  wifiIniciar();
  directoIniciar();
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) {
    delay(250);
    Serial.print('.');
  }
  Serial.println();

  otaIniciar();
  wifiMantener();
  mqttMantener();
}

void loop() {
  wifiMantener();
  mqttMantener();
  ArduinoOTA.handle();
  mqtt.loop();
  directoProcesar();

  unsigned long ahora = millis();
  if (mqtt.connected() && ahora - ultimaTelemetria >= TELEMETRIA_MS) {
    ultimaTelemetria = ahora;
    publicarTelemetria();
    parpadeo();
  }
}
