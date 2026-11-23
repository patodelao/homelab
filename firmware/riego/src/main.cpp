// Nodo riego - NodeMCU ESP8266: aire, tierra y una bomba, por MQTT para HA.
//
// Mide la temperatura y humedad del aire (DHT22) y la humedad de la tierra
// (sensor capacitivo al A0), y maneja una bomba de agua. Se anuncia solo en
// Home Assistant (MQTT Discovery) como el dispositivo "Riego".
//
// QUIEN DECIDE REGAR ES EL NODO, no HA. HA cambia los numeros (umbral, dosis,
// espera, tope diario) y puede regar a mano, pero el automatico corre aca: si
// se cae el WiFi, el broker o el Mac mini, la planta se sigue regando, y sobre
// todo la bomba se sigue APAGANDO. Una bomba que depende de que llegue un "OFF"
// por la red es una inundacion esperando un corte.
//
// Los seguros, de afuera hacia adentro (detalle en src/riego_logica.h):
//   - BOMBA_MAX_S (120 s) por riego, fijo en el codigo.
//   - Un Ticker apaga la bomba aunque loop() se cuelgue.
//   - Tope diario de segundos de bomba, manual incluido.
//   - Espera minima entre riegos, y el arranque cuenta como riego (un bucle de
//     reinicios no riega en cada vuelta).
//   - Si tras dos riegos la tierra no se mojo, el automatico se bloquea y avisa
//     (tanque vacio, manguera suelta). Se rearma desde HA.
//   - Con el sensor de tierra roto o desconectado, el automatico no riega.
//   - De fabrica el automatico viene APAGADO: primero se calibra.
//
// Topics:
//   labo/nodo/riego/status|ip|version          fleet (LWT, retenidos)
//   labo/sensor/riego/temp|hum|suelo|suelo_raw|rssi|uptime   [retain]
//   labo/riego/estado     -> JSON {bomba, auto, hoy_s, ultimo, problema, decision} [retain]
//   labo/riego/config     -> JSON con la config vigente               [retain]
//   labo/riego/bomba/set  <- ON (riega dosis_s) / OFF
//   labo/riego/auto/set   <- ON / OFF
//   labo/riego/config/<clave>/set <- numero (umbral, dosis_s, espera_min,
//                                    max_diario_s, seco_raw, mojado_raw)
//   labo/riego/cmd        <- "regar" / "rearmar" / "reset"
//   labo/alerta/riego     -> {origen, nivel, msg}: al celular y al HomeDeck
//
// Flasheo: la 1ra vez por USB (pio run -e nodemcu -t upload), despues OTA.

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ArduinoOTA.h>
#include <EEPROM.h>
#include <PubSubClient.h>
#include <Ticker.h>
#include <DHT.h>
#include <time.h>
#include "riego_logica.h"

// --- Credenciales: de secrets.ini, via build_flags -------------------------
#ifndef WIFI_SSID
#define WIFI_SSID     "cambiame"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "cambiame"
#endif
#ifndef OTA_PASSWORD
#define OTA_PASSWORD  "cambiame"
#endif
#ifndef IP_FIJA
#define IP_FIJA       ""
#endif
#ifndef FW_VERSION
#define FW_VERSION    "sin-version"
#endif

#define NODE_ID  "riego"
#define HA_UID   "labo_riego"     // estable: NO cambiar una vez creado en HA

// --- Hardware (NodeMCU v2/v3) -----------------------------------------------
// D1 (GPIO5) no se mueve al arrancar: es el pin seguro para la bomba. D3, D4 y
// D8 deciden el modo de boot y D0/D4 parpadean al arrancar: ninguno sirve.
#define BOMBA_PIN    D1
// 1 = la bomba se prende con HIGH (MOSFET de nivel logico, o modulo rele
// "high trigger"). 0 = con LOW (la mayoria de los modulos rele baratos).
#ifndef BOMBA_ACTIVA_ALTO
#define BOMBA_ACTIVA_ALTO 1
#endif
#define DHT_PIN      D5
#ifndef DHT_TIPO
#define DHT_TIPO     DHT22        // DHT11 si es el azul chico
#endif
// Alimentar el sensor de tierra desde un pin, solo al medir: a un sensor
// RESISTIVO le evita la corrosion (con corriente continua se come en semanas).
// Al capacitivo no le hace falta. -1 = el sensor va directo a 3V3.
#ifndef SUELO_VCC_PIN
#define SUELO_VCC_PIN -1          // D6 para el resistivo
#endif
#define LED_PIN      LED_BUILTIN  // D4, activo en LOW

#define MQTT_BROKER  "192.168.1.104"
#define MQTT_PORT    1883

static const uint32_t MEDIR_CADA_MS = 30000;
// Potencia WiFi: el router WiFi 6 de la casa no le entiende bien a un ESP8266 a
// tope (ver firmware/esp01_relay/README.md). 13 dBm y 802.11g, como el rele.
static const float TX_DBM = 13.0f;
// America/Santiago, para que el tope diario empiece a medianoche de aca.
static const char *TZ_CASA = "<-04>4<-03>,M9.1.6/24,M4.1.6/24";

#define T_STATUS  "labo/nodo/" NODE_ID "/status"
#define T_IP      "labo/nodo/" NODE_ID "/ip"
#define T_VER     "labo/nodo/" NODE_ID "/version"
#define T_SENSOR  "labo/sensor/" NODE_ID "/"
#define T_ESTADO  "labo/riego/estado"
#define T_CONFIG  "labo/riego/config"
#define T_BOMBA   "labo/riego/bomba/set"
#define T_AUTO    "labo/riego/auto/set"
#define T_CFGSET  "labo/riego/config/+/set"
#define T_CMD     "labo/riego/cmd"
#define T_ALERTA  "labo/alerta/riego"
#define T_HA      "homeassistant/status"

WiFiClient red;
PubSubClient mqtt(red);
DHT dht(DHT_PIN, DHT_TIPO);
Ticker seguro;

riego::Config cfg;
riego::Estado est;

void anunciar();   // la discovery de HA, mas abajo

// --- Estado de la bomba -----------------------------------------------------
static bool     bomba = false;
static uint32_t bomba_desde_ms = 0;
static uint32_t bomba_dura_ms = 0;
static int      bomba_suelo_antes = -1;

// --- Ultimas lecturas -------------------------------------------------------
static int   suelo = -1, suelo_raw = -1;
static float temp = NAN, hum = NAN;
static uint8_t dht_fallas = 0;
static const char *decision = "arrancando";
static char  ultimo_iso[32] = "";
static bool  avisado_sensor = false, avisado_aire = false;

// --- Reloj ------------------------------------------------------------------
// Segundos desde el arranque, sin el desborde de millis() a los 49 dias.
static uint32_t ahora_s() {
  static uint32_t ult_ms = 0, seg = 0, resto = 0;
  uint32_t m = millis();
  resto += m - ult_ms;
  ult_ms = m;
  seg += resto / 1000;
  resto %= 1000;
  return seg;
}

static bool hora_valida() { return time(nullptr) > 1700000000; }

// La clave del dia, para el tope diario. Sin NTP, cuenta dias de encendido:
// el tope sigue valiendo, solo que no empieza a medianoche.
static int32_t dia_hoy() {
  if (!hora_valida()) return -1 - (int32_t)(ahora_s() / 86400);
  time_t t = time(nullptr);
  struct tm l;
  localtime_r(&t, &l);
  return (l.tm_year + 1900) * 1000 + l.tm_yday;
}

// --- Flash: la config sobrevive a un corte de luz ---------------------------
// [0] marca, [1] version del formato, [2..] Config, [ultimo] suma de control.
#define EE_MAGIC  0x7A
#define EE_VER    1
#define EE_SIZE   64
static uint32_t guardar_en_ms = 0;   // 0 = nada pendiente

static uint8_t suma(const uint8_t *p, size_t n) {
  uint8_t s = 0x5A;
  while (n--) s = (uint8_t)((s << 1 | s >> 7) ^ *p++);
  return s;
}

static void cargar_config() {
  EEPROM.begin(EE_SIZE);
  riego::Config c;
  uint8_t buf[sizeof(c)];
  for (size_t i = 0; i < sizeof(c); i++) buf[i] = EEPROM.read(2 + i);
  if (EEPROM.read(0) == EE_MAGIC && EEPROM.read(1) == EE_VER &&
      EEPROM.read(2 + sizeof(c)) == suma(buf, sizeof(c))) {
    memcpy(&c, buf, sizeof(c));
    cfg = riego::sanear(c);
    Serial.println("config: de la flash");
  } else {
    cfg = riego::config_de_fabrica();
    Serial.println("config: de fabrica (automatico apagado)");
  }
}

static void guardar_config() {
  uint8_t buf[sizeof(cfg)];
  memcpy(buf, &cfg, sizeof(cfg));
  EEPROM.write(0, EE_MAGIC);
  EEPROM.write(1, EE_VER);
  for (size_t i = 0; i < sizeof(cfg); i++) EEPROM.write(2 + i, buf[i]);
  EEPROM.write(2 + sizeof(cfg), suma(buf, sizeof(cfg)));
  EEPROM.commit();
  Serial.println("config: guardada");
}

// --- MQTT: publicar ---------------------------------------------------------
static void pub(const char *t, const String &v, bool ret = true) {
  if (mqtt.connected()) mqtt.publish(t, v.c_str(), ret);
}

static void alerta(const char *nivel, const String &msg) {
  Serial.printf("ALERTA [%s] %s\n", nivel, msg.c_str());
  pub(T_ALERTA, String("{\"origen\":\"Riego\",\"nivel\":\"") + nivel +
                "\",\"msg\":\"" + msg + "\"}", false);
}

static const char *problema() {
  if (est.bloqueado) return "Regue y la tierra no se mojo: revisar el tanque y la manguera";
  if (suelo < 0) return "El sensor de tierra no da una lectura valida";
  if (dht_fallas >= 10) return "El sensor del aire no responde";
  return "";
}

static void publicar_estado() {
  String j = String("{\"bomba\":\"") + (bomba ? "ON" : "OFF") +
             "\",\"auto\":\"" + (cfg.auto_on ? "ON" : "OFF") +
             "\",\"hoy_s\":" + est.hoy_s +
             ",\"ultimo\":\"" + ultimo_iso +
             "\",\"problema\":\"" + problema() +
             "\",\"decision\":\"" + decision + "\"}";
  pub(T_ESTADO, j);
}

static void publicar_config() {
  String j = String("{\"umbral\":") + cfg.umbral +
             ",\"dosis_s\":" + cfg.dosis_s +
             ",\"espera_min\":" + cfg.espera_min +
             ",\"max_diario_s\":" + cfg.max_diario_s +
             ",\"seco_raw\":" + cfg.seco_raw +
             ",\"mojado_raw\":" + cfg.mojado_raw + "}";
  pub(T_CONFIG, j);
}

// --- La bomba ---------------------------------------------------------------
static void bomba_pin(bool on) {
  digitalWrite(BOMBA_PIN, (on == (BOMBA_ACTIVA_ALTO == 1)) ? HIGH : LOW);
}

static void apagar_bomba(const char *por);

// El seguro: corre por timer del sistema, aunque loop() este trabado
// (reconectando, un OTA a medias). Solo baja el pin; lo demas lo anota loop().
static void seguro_isr() { bomba_pin(false); }

static void prender_bomba(uint16_t s, const char *por) {
  if (s == 0 || bomba) return;
  bomba = true;
  bomba_desde_ms = millis();
  bomba_dura_ms = (uint32_t)s * 1000;
  bomba_suelo_antes = suelo;
  bomba_pin(true);
  seguro.once_ms(bomba_dura_ms + 2000, seguro_isr);
  digitalWrite(LED_PIN, LOW);
  Serial.printf("bomba: ON %u s (%s)\n", s, por);
  publicar_estado();
}

static void apagar_bomba(const char *por) {
  if (!bomba) return;
  bomba_pin(false);
  seguro.detach();
  digitalWrite(LED_PIN, HIGH);
  bomba = false;
  uint32_t s = (millis() - bomba_desde_ms + 500) / 1000;
  riego::registrar(est, s, bomba_suelo_antes, ahora_s());
  if (hora_valida()) {
    time_t t = time(nullptr);
    struct tm l;
    localtime_r(&t, &l);
    strftime(ultimo_iso, sizeof(ultimo_iso), "%Y-%m-%dT%H:%M:%S%z", &l);
    // %z da -0300; HA quiere -03:00.
    size_t n = strlen(ultimo_iso);
    if (n >= 5) {
      memmove(ultimo_iso + n - 1, ultimo_iso + n - 2, 3);
      ultimo_iso[n - 2] = ':';
    }
  }
  Serial.printf("bomba: OFF tras %lu s (%s); hoy %lu s\n", (unsigned long)s, por,
                (unsigned long)est.hoy_s);
  publicar_estado();
}

// --- Sensores ---------------------------------------------------------------
static int leer_a0() {
  if (SUELO_VCC_PIN >= 0) {
    digitalWrite(SUELO_VCC_PIN, HIGH);
    delay(150);
  }
  // Promedio de 16: el A0 del ESP8266 tiene unos cuantos puntos de ruido.
  uint32_t acc = 0;
  for (int i = 0; i < 16; i++) {
    acc += analogRead(A0);
    delay(2);
  }
  if (SUELO_VCC_PIN >= 0) digitalWrite(SUELO_VCC_PIN, LOW);
  return (int)(acc / 16);
}

static void medir() {
  suelo_raw = leer_a0();
  suelo = riego::suelo_pct(suelo_raw, cfg);
  float t = dht.readTemperature(), h = dht.readHumidity();
  if (isnan(t) || isnan(h)) {
    if (dht_fallas < 255) dht_fallas++;
  } else {
    dht_fallas = 0;
    temp = t;
    hum = h;
  }
  Serial.printf("tierra %d %% (raw %d)  aire %.1f C %.0f %%\n", suelo, suelo_raw,
                temp, hum);

  pub(T_SENSOR "suelo_raw", String(suelo_raw));
  if (suelo >= 0) pub(T_SENSOR "suelo", String(suelo));
  if (dht_fallas == 0) {
    pub(T_SENSOR "temp", String(temp, 1));
    pub(T_SENSOR "hum", String(hum, 0));
  }
  pub(T_SENSOR "rssi", String(WiFi.RSSI()));
  pub(T_SENSOR "uptime", String(ahora_s() / 60));

  // Avisos, una vez por problema (y otra cuando se arregla).
  if ((suelo < 0) != avisado_sensor) {
    avisado_sensor = suelo < 0;
    alerta(avisado_sensor ? "aviso" : "ok",
           avisado_sensor ? "El sensor de tierra no da una lectura valida: el automatico no riega"
                          : "El sensor de tierra volvio a leer bien");
  }
  if ((dht_fallas >= 10) != avisado_aire) {
    avisado_aire = dht_fallas >= 10;
    alerta(avisado_aire ? "aviso" : "ok",
           avisado_aire ? "El sensor del aire (DHT) no responde" : "El sensor del aire volvio");
  }
}

// --- El automatico, una vez por medicion -------------------------------------
static void pensar() {
  riego::nuevo_dia(est, dia_hoy());
  if (riego::verificar(est, suelo, ahora_s())) {
    alerta("aviso", "Regue dos veces y la tierra no se mojo: el automatico queda frenado. "
                    "Revisar el tanque y la manguera, y rearmar desde HA");
  }
  uint16_t s = riego::decidir(est, cfg, suelo, ahora_s(), &decision);
  if (s) prender_bomba(s, "automatico");
  publicar_estado();
}

// --- MQTT: recibir ----------------------------------------------------------
static bool es_on(const String &v) { return v == "ON" || v == "on" || v == "1"; }

static void al_llegar(char *topic, byte *payload, unsigned int len) {
  String t(topic), v;
  v.reserve(len);
  for (unsigned int i = 0; i < len; i++) v += (char)payload[i];
  v.trim();

  if (t == T_HA) {
    if (v == "online") anunciar();   // HA rearranco: re-anunciarse
    return;
  }
  if (t == T_BOMBA) {
    if (es_on(v)) {
      uint16_t s = riego::manual(est, cfg, cfg.dosis_s);
      if (s) prender_bomba(s, "manual");
      else alerta("aviso", "No riego: ya se alcanzo el tope diario");
    } else {
      apagar_bomba("manual");
    }
    publicar_estado();
    return;
  }
  if (t == T_AUTO) {
    cfg.auto_on = es_on(v);
    guardar_en_ms = millis() | 1;
    publicar_estado();
    return;
  }
  if (t == T_CMD) {
    if (v == "regar") {
      uint16_t s = riego::manual(est, cfg, cfg.dosis_s);
      if (s) prender_bomba(s, "manual");
      else alerta("aviso", "No riego: ya se alcanzo el tope diario");
    } else if (v == "rearmar") {
      riego::rearmar(est);
      alerta("ok", "Automatico rearmado");
    } else if (v == "reset") {
      apagar_bomba("reset");
      delay(200);
      ESP.restart();
    }
    publicar_estado();
    return;
  }
  // labo/riego/config/<clave>/set
  const String pre = "labo/riego/config/";
  if (t.startsWith(pre) && t.endsWith("/set")) {
    String k = t.substring(pre.length(), t.length() - 4);
    long n = v.toInt();
    riego::Config c = cfg;
    if      (k == "umbral")       c.umbral = (uint8_t)constrain(n, 0, 255);
    else if (k == "dosis_s")      c.dosis_s = (uint16_t)constrain(n, 0, 65535);
    else if (k == "espera_min")   c.espera_min = (uint16_t)constrain(n, 0, 65535);
    else if (k == "max_diario_s") c.max_diario_s = (uint16_t)constrain(n, 0, 65535);
    else if (k == "seco_raw")     c.seco_raw = (uint16_t)constrain(n, 0, 1024);
    else if (k == "mojado_raw")   c.mojado_raw = (uint16_t)constrain(n, 0, 1024);
    else return;
    cfg = riego::sanear(c);
    // Se guarda 5 s despues del ultimo cambio: un deslizador de HA manda
    // varios valores seguidos, y la flash no tiene escrituras infinitas.
    guardar_en_ms = millis() | 1;
    suelo = riego::suelo_pct(suelo_raw, cfg);   // por si cambio la calibracion
    publicar_config();
    publicar_estado();
  }
}

// --- Discovery de HA --------------------------------------------------------
#define DEV "{\"identifiers\":[\"" HA_UID "\"],\"name\":\"Riego\"," \
            "\"manufacturer\":\"home-lab\",\"model\":\"NodeMCU ESP8266\"," \
            "\"sw_version\":\"" FW_VERSION "\"}"

static void disc(const char *comp, const char *clave, const String &resto) {
  String t = String("homeassistant/") + comp + "/" HA_UID "_" + clave + "/config";
  String p = String("{\"unique_id\":\"" HA_UID "_") + clave +
             "\",\"availability_topic\":\"" T_STATUS "\",\"has_entity_name\":true," +
             resto + ",\"device\":" DEV "}";
  if (!mqtt.publish(t.c_str(), p.c_str(), true))
    Serial.printf("discovery: no entro %s (%u B)\n", clave, p.length());
}

static String sensor(const char *nombre, const char *topic, const char *extra) {
  return String("\"name\":\"") + nombre + "\",\"state_topic\":\"" + topic + "\"," + extra;
}

static String numero(const char *nombre, const char *clave, int min, int max,
                     const char *unidad, const char *icono) {
  return String("\"name\":\"") + nombre + "\",\"command_topic\":\"labo/riego/config/" +
         clave + "/set\",\"state_topic\":\"" T_CONFIG "\",\"value_template\":\"{{ value_json." +
         clave + " }}\",\"min\":" + min + ",\"max\":" + max + ",\"step\":1,\"mode\":\"box\"," +
         "\"unit_of_measurement\":\"" + unidad + "\",\"icon\":\"" + icono +
         "\",\"entity_category\":\"config\"";
}

void anunciar() {
  disc("sensor", "temp", sensor("Temperatura", T_SENSOR "temp",
       "\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\",\"state_class\":\"measurement\""));
  disc("sensor", "hum", sensor("Humedad del aire", T_SENSOR "hum",
       "\"device_class\":\"humidity\",\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\""));
  disc("sensor", "suelo", sensor("Humedad de la tierra", T_SENSOR "suelo",
       "\"device_class\":\"moisture\",\"unit_of_measurement\":\"%\",\"state_class\":\"measurement\""));
  disc("sensor", "suelo_raw", sensor("Tierra, lectura cruda", T_SENSOR "suelo_raw",
       "\"icon\":\"mdi:sine-wave\",\"state_class\":\"measurement\",\"entity_category\":\"diagnostic\""));
  disc("sensor", "rssi", sensor("Señal WiFi", T_SENSOR "rssi",
       "\"device_class\":\"signal_strength\",\"unit_of_measurement\":\"dBm\",\"entity_category\":\"diagnostic\""));
  disc("sensor", "hoy", sensor("Bomba hoy", T_ESTADO,
       "\"value_template\":\"{{ value_json.hoy_s }}\",\"unit_of_measurement\":\"s\",\"icon\":\"mdi:timer-sand\""));
  disc("sensor", "ultimo", sensor("Último riego", T_ESTADO,
       "\"value_template\":\"{{ value_json.ultimo if value_json.ultimo else None }}\",\"device_class\":\"timestamp\""));
  disc("sensor", "decision", sensor("Decisión", T_ESTADO,
       "\"value_template\":\"{{ value_json.decision }}\",\"icon\":\"mdi:head-cog\",\"entity_category\":\"diagnostic\""));
  disc("binary_sensor", "problema", sensor("Problema", T_ESTADO,
       "\"value_template\":\"{{ 'ON' if value_json.problema else 'OFF' }}\","
       "\"json_attributes_topic\":\"" T_ESTADO "\","
       "\"json_attributes_template\":\"{{ {'motivo': value_json.problema} | tojson }}\","
       "\"device_class\":\"problem\""));
  disc("switch", "bomba", String("\"name\":\"Bomba\",\"command_topic\":\"" T_BOMBA "\","
       "\"state_topic\":\"" T_ESTADO "\",\"value_template\":\"{{ value_json.bomba }}\",\"icon\":\"mdi:water-pump\""));
  disc("switch", "auto", String("\"name\":\"Riego automático\",\"command_topic\":\"" T_AUTO "\","
       "\"state_topic\":\"" T_ESTADO "\",\"value_template\":\"{{ value_json.auto }}\",\"icon\":\"mdi:sprinkler-variant\""));
  disc("button", "regar", String("\"name\":\"Regar ahora\",\"command_topic\":\"" T_CMD "\","
       "\"payload_press\":\"regar\",\"icon\":\"mdi:watering-can\""));
  disc("button", "rearmar", String("\"name\":\"Rearmar automático\",\"command_topic\":\"" T_CMD "\","
       "\"payload_press\":\"rearmar\",\"icon\":\"mdi:restart\",\"entity_category\":\"config\""));
  disc("number", "umbral", numero("Regar bajo", "umbral", 5, 90, "%", "mdi:water-percent-alert"));
  disc("number", "dosis_s", numero("Dosis", "dosis_s", 1, riego::BOMBA_MAX_S, "s", "mdi:timer-outline"));
  disc("number", "espera_min", numero("Espera entre riegos", "espera_min", 10, 1440, "min", "mdi:timer-pause-outline"));
  disc("number", "max_diario_s", numero("Tope diario", "max_diario_s", 0, 600, "s", "mdi:cup-water"));
  disc("number", "seco_raw", numero("Calibración seco", "seco_raw", 0, 1024, "", "mdi:water-off"));
  disc("number", "mojado_raw", numero("Calibración mojado", "mojado_raw", 0, 1024, "", "mdi:water"));
  publicar_config();
  publicar_estado();
}

// --- Red --------------------------------------------------------------------
static void wifi_empezar() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
  WiFi.setPhyMode(WIFI_PHY_MODE_11G);
  WiFi.setOutputPower(TX_DBM);
  WiFi.hostname(NODE_ID);
  IPAddress ip;
  if (strlen(IP_FIJA) && ip.fromString(IP_FIJA)) {
    // La puerta de enlace es la .1 de la misma red, como en la casa.
    IPAddress gw(ip[0], ip[1], ip[2], 1), mask(255, 255, 255, 0), dns2(8, 8, 8, 8);
    WiFi.config(ip, gw, mask, gw, dns2);
    Serial.printf("wifi: ip fija %s\n", IP_FIJA);
  }
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

static void mqtt_conectar() {
  static uint32_t ult = 0;
  if (millis() - ult < 5000) return;
  ult = millis();
  // Con la bomba andando no se reconecta: connect() puede bloquear varios
  // segundos, y la bomba se apaga desde loop(). El Ticker cubre igual.
  if (bomba) return;
  String id = String(NODE_ID "-") + String(ESP.getChipId(), HEX);
  if (!mqtt.connect(id.c_str(), nullptr, nullptr, T_STATUS, 1, true, "offline")) {
    Serial.printf("mqtt: no conecta (%d)\n", mqtt.state());
    return;
  }
  Serial.println("mqtt: conectado");
  pub(T_STATUS, "online");
  pub(T_IP, WiFi.localIP().toString());
  pub(T_VER, FW_VERSION);
  mqtt.subscribe(T_BOMBA);
  mqtt.subscribe(T_AUTO);
  mqtt.subscribe(T_CFGSET);
  mqtt.subscribe(T_CMD);
  mqtt.subscribe(T_HA);
  anunciar();
}

// ---------------------------------------------------------------------------
void setup() {
  pinMode(BOMBA_PIN, OUTPUT);
  bomba_pin(false);                 // lo primero: la bomba apagada
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  if (SUELO_VCC_PIN >= 0) {
    pinMode(SUELO_VCC_PIN, OUTPUT);
    digitalWrite(SUELO_VCC_PIN, LOW);
  }
  Serial.begin(115200);
  Serial.printf("\n\nriego %s\n", FW_VERSION);

  cargar_config();
  est = riego::estado_inicial(ahora_s(), dia_hoy());
  dht.begin();

  wifi_empezar();
  configTime(TZ_CASA, "pool.ntp.org", "time.google.com");

  ArduinoOTA.setHostname(NODE_ID);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { apagar_bomba("OTA"); Serial.println("OTA: recibiendo"); });
  ArduinoOTA.onEnd([]() { Serial.println("\nOTA: listo"); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("OTA: error %u\n", e); });
  ArduinoOTA.begin();

  mqtt.setServer(MQTT_BROKER, MQTT_PORT);
  mqtt.setCallback(al_llegar);
  mqtt.setBufferSize(1024);         // la discovery de un number pasa los 600 B
  mqtt.setKeepAlive(30);
}

void loop() {
  ArduinoOTA.handle();

  // La bomba primero: apagarla a tiempo es lo unico que no puede esperar.
  if (bomba && millis() - bomba_desde_ms >= bomba_dura_ms) apagar_bomba("tiempo cumplido");

  if (WiFi.status() == WL_CONNECTED) {
    if (!mqtt.connected()) mqtt_conectar();
    mqtt.loop();
  }

  static uint32_t ult_medida = 0;
  static bool primera = true;
  if (primera || millis() - ult_medida >= MEDIR_CADA_MS) {
    primera = false;
    ult_medida = millis();
    if (!bomba) {                   // con la bomba andando el A0 lee ruido
      medir();
      pensar();
    }
  }

  if (guardar_en_ms && millis() - guardar_en_ms >= 5000) {
    guardar_en_ms = 0;
    guardar_config();
  }
  delay(10);
}
