// red_casa.h - la red de la casa, compartida por el firmware (main.cpp) y la
// prueba del hardware (prueba.cpp), para que la IP del broker o la fija del
// nodo no se desincronicen entre los dos.
#pragma once
#include <ESP8266WiFi.h>

// Broker: la Mosquitto del servidor del home-lab (Mac mini, 192.168.1.104),
// anonima en la LAN. La IP del servidor es fija en el propio Debian, no depende
// del router (ver servidor/README.md).
#define MQTT_BROKER "192.168.1.104"
#define MQTT_PORT   1883

// --- IP fija en la red de la casa ------------------------------------------
//
// Igual que el HomeDeck (.60): tras un corte de luz el DHCP del router puede
// quedar mudo, y el nodo se asocia al WiFi pero nunca recibe IP (le paso al
// HomeDeck el 01-10-2026). Una lampara no puede quedar muerta hasta que alguien
// reinicie el router. Ademas el OTA tiene una direccion conocida: en Windows
// rele.local no siempre resuelve.
//
// La .61 esta FUERA del rango del DHCP del router (.81-.100), asi que nadie mas
// la va a recibir. Solo se aplica si la red se llama como la de la casa (se
// compara por prefijo, igual que en HA): compilado para otra red, va por DHCP.
#ifndef HOME_SSID_PREFIX
#define HOME_SSID_PREFIX "MOVISTAR-31A"
#endif
#ifndef STATIC_IP
#define STATIC_IP   "192.168.1.61"
#endif
#define STATIC_GW   "192.168.1.1"
#define STATIC_MASK "255.255.255.0"
#define STATIC_DNS2 "8.8.8.8"       // respaldo si el DNS del router falla

// Carga la IP fija si la red es la de la casa. Va despues de WiFi.mode() y
// ANTES de WiFi.begin(). Devuelve si la aplico (para el log).
static inline bool ipFijaSiEsLaCasa(const char *ssid) {
  if (strncmp(ssid, HOME_SSID_PREFIX, strlen(HOME_SSID_PREFIX)) != 0) return false;
  IPAddress ip, gw, mask, dns2;
  ip.fromString(STATIC_IP);
  gw.fromString(STATIC_GW);
  mask.fromString(STATIC_MASK);
  dns2.fromString(STATIC_DNS2);
  WiFi.config(ip, gw, mask, gw, dns2);   // DNS: el router, y Google de respaldo
  return true;
}
