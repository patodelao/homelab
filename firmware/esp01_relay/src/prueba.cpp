// Prueba del modulo rele ESP-01S, ANTES de colgarle la lampara.
//
// Sin MQTT ni HA: solo el hardware y la red. Hace tres cosas:
//
//  1. Mueve el rele con un patron DESPAREJO que delata su nivel activo sin
//     necesidad del Serial (montado en la placa del rele no hay USB): GPIO0 en
//     HIGH 1 s y en LOW 3 s, una y otra vez. El LED azul del ESP-01S se prende
//     solo durante el HIGH, como referencia.
//       - el rele se activa 1 s de cada 4 (su LED rojo va JUNTO al azul)
//           -> activo en ALTO: RELE_ON = HIGH, que es lo que ya trae main.cpp
//       - el rele se activa 3 s de cada 4 (su LED va AL REVES del azul)
//           -> activo en BAJO: invertir RELE_ON/RELE_OFF en main.cpp
//       - el azul parpadea pero el rele nunca hace click
//           -> la placa no maneja el rele por GPIO0 (ver README)
//  2. Se conecta al WiFi con la IP fija y prueba que el broker conteste (TCP al
//     1883): si esto anda, el firmware de verdad tambien va a conectar.
//  3. Deja el OTA abierto con el mismo hostname y clave que el firmware, asi el
//     paso siguiente se sube por WiFi con el ESP ya montado en el rele:
//       pio run -e rele_ota -t upload
//
// Se flashea por cable (jumper IO0->GND, ver README):
//       pio run -e prueba -t upload
//       pio device monitor -e prueba

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ArduinoOTA.h>
#include "red_casa.h"

#ifndef WIFI_SSID
#define WIFI_SSID     "cambiame"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "cambiame"
#endif
#ifndef OTA_PASSWORD
#define OTA_PASSWORD  "cambiame"
#endif

#define NODE_ID   "rele"      // el mismo que main.cpp: el OTA lo busca por este nombre
#define RELE_PIN  0           // el rele cuelga de GPIO0 en el modulo para ESP-01S
#define LED_PIN   2           // LED azul de a bordo, activo en LOW

static const unsigned long ALTO_MS = 1000;   // patron desparejo: 1 s en HIGH...
static const unsigned long BAJO_MS = 3000;   // ...y 3 s en LOW

static bool          s_alto     = false;
static unsigned long s_cambioMs = 0;
static wl_status_t   s_wifiAntes = WL_IDLE_STATUS;
static unsigned long s_wifiDesde = 0;
static bool          s_avisoLento = false;

static void ponerGpio0(bool alto) {
  s_alto = alto;
  s_cambioMs = millis();
  digitalWrite(RELE_PIN, alto ? HIGH : LOW);
  digitalWrite(LED_PIN, alto ? LOW : HIGH);   // azul prendido = GPIO0 en HIGH
  Serial.printf("GPIO0 = %s\n", alto ? "HIGH (azul prendido, 1 s)" : "LOW  (azul apagado, 3 s)");
}

// Que significa cada estado del WiFi, en criollo, para no tener que buscarlo.
static const char *explicarWifi(wl_status_t s) {
  switch (s) {
    case WL_CONNECTED:      return "conectado";
    case WL_NO_SSID_AVAIL:  return "no ve la red: es la de 2,4 GHz? esta muy lejos del router?";
    case WL_CONNECT_FAILED: return "el router lo rechazo (clave mala?)";
    case WL_WRONG_PASSWORD: return "clave mala: revisa wifi_password en secrets.ini";
    case WL_DISCONNECTED:   return "desconectado (intentando)";
    case WL_IDLE_STATUS:    return "esperando";
    default:                return "estado raro";
  }
}

// TCP al broker: no habla MQTT, solo confirma que el servidor esta y escucha.
static void probarBroker() {
  WiFiClient c;
  c.setTimeout(3000);
  Serial.printf("Broker %s:%d: ", MQTT_BROKER, MQTT_PORT);
  if (c.connect(MQTT_BROKER, MQTT_PORT)) {
    Serial.println("contesta -> el firmware de verdad va a conectar");
    c.stop();
  } else {
    Serial.println("NO contesta: el servidor esta prendido? cambio de IP?");
  }
}

static void vigilarWifi() {
  wl_status_t s = WiFi.status();
  if (s == s_wifiAntes) {
    // Sin novedad: si a los 20 s sigue sin conectar, decirlo una vez.
    if (s != WL_CONNECTED && !s_avisoLento && millis() - s_wifiDesde > 20000) {
      s_avisoLento = true;
      Serial.printf("WiFi: 20 s sin conectar (%s)\n", explicarWifi(s));
    }
    return;
  }
  s_wifiAntes = s;
  s_wifiDesde = millis();
  s_avisoLento = false;
  if (s == WL_CONNECTED) {
    Serial.printf("WiFi: OK  IP %s  RSSI %d dBm  canal %d\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI(), WiFi.channel());
    probarBroker();
    Serial.println("OTA: listo para recibir el firmware (pio run -e rele_ota -t upload)");
  } else {
    Serial.printf("WiFi: %s\n", explicarWifi(s));
  }
}

void setup() {
  pinMode(RELE_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println("=== Prueba del rele ESP-01S ===");
  Serial.printf("Chip %06X   MAC %s   flash %u kB\n",
                ESP.getChipId(), WiFi.macAddress().c_str(), ESP.getFlashChipRealSize() / 1024);
  Serial.println("Mira el rele: si se activa 1 s de cada 4 es activo en ALTO; si 3 de cada 4, en BAJO.");

  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);   // si no, el OTA contesta tarde (ver main.cpp)
  WiFi.setPhyMode(WIFI_PHY_MODE_11G);   // el router WiFi 6 y el 11n no se entienden (ver main.cpp)
  WiFi.hostname(NODE_ID);
  bool fija = ipFijaSiEsLaCasa(WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("WiFi: conectando a \"%s\" con %s...\n", WIFI_SSID, fija ? "IP fija " STATIC_IP : "DHCP");
  s_wifiDesde = millis();

  // El OTA arranca con la red, no con nada mas (regla de la flota).
  ArduinoOTA.setHostname(NODE_ID);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() { Serial.println("OTA: recibiendo firmware nuevo"); });
  ArduinoOTA.onEnd([]()   { Serial.println("\nOTA: listo, reiniciando"); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("OTA: error %u\n", e); });
  ArduinoOTA.begin();

  ponerGpio0(true);
}

void loop() {
  ArduinoOTA.handle();
  vigilarWifi();
  if (millis() - s_cambioMs >= (s_alto ? ALTO_MS : BAJO_MS)) ponerGpio0(!s_alto);
}
