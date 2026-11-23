// riego_logica.h - cuando regar y, sobre todo, cuando NO.
//
// C++ puro, sin Arduino: el mismo archivo lo compila PlatformIO para la placa
// y g++ para las pruebas de host (test/). Todo lo que puede inundar algo pasa
// por aca, asi que esta probado aparte del hardware.
//
// Los tiempos van en segundos desde el arranque (no la hora del reloj): la
// decision no depende de que haya NTP. La hora solo decide cuando empieza un
// dia nuevo, para el tope diario.
#pragma once
#include <stdint.h>

namespace riego {

// Lo mas que la bomba puede estar prendida de una vez, pase lo que pase: manual,
// automatico o un numero mal puesto en HA. Esta en el codigo y no en la config
// a proposito: es el seguro, y no se cambia desde afuera.
const uint16_t BOMBA_MAX_S = 120;

// Despues de regar, esperar esto y mirar si la tierra se mojo.
const uint32_t VERIFICAR_S = 10 * 60;
// Cuanto tiene que subir la humedad (puntos de %) para contar como "se mojo".
const int SUBIDA_MIN = 3;
// Riegos seguidos sin subida que bloquean el automatico (tanque vacio,
// manguera suelta, bomba quemada o el sensor fuera de la maceta).
const uint8_t SIN_SUBIDA_BLOQUEA = 2;

struct Config {
  bool     auto_on;       // riego automatico prendido
  uint8_t  umbral;        // % de humedad de la tierra por debajo del cual riega
  uint16_t dosis_s;       // segundos de bomba por riego automatico
  uint16_t espera_min;    // minimo entre un riego y el siguiente
  uint16_t max_diario_s;  // tope de segundos de bomba por dia (manual + auto)
  uint16_t seco_raw;      // lectura del A0 con la tierra seca (o el sensor al aire)
  uint16_t mojado_raw;    // lectura del A0 con el sensor en agua
};

// Valores de fabrica: conservadores. Un riego corto por hora como mucho, y un
// minuto de bomba al dia en total. La calibracion es la tipica del sensor
// capacitivo v1.2 a 3,3 V; hay que medir la propia (ver README).
Config config_de_fabrica();

// Corrige una config que vino de la flash o de HA: todo dentro de rango.
Config sanear(Config c);

struct Estado {
  uint32_t ultimo_fin_s;     // cuando termino el ultimo riego (o el arranque)
  uint32_t hoy_s;            // segundos de bomba hoy
  int32_t  dia;              // clave del dia de hoy_s
  int      suelo_antes;      // % al empezar el ultimo riego, para verificarlo
  uint32_t verificar_en_s;   // 0 = nada que verificar
  uint8_t  sin_subida;       // riegos seguidos en que la tierra no subio
  bool     bloqueado;        // el automatico se freno solo (ver verificar)
};

// Estado al arrancar. El arranque cuenta como un riego recien hecho: si la
// placa entra en un bucle de reinicios, no riega en cada vuelta.
Estado estado_inicial(uint32_t ahora_s, int32_t dia);

// Si cambio el dia, pone el tope diario en cero.
void nuevo_dia(Estado &e, int32_t dia);

// Lectura cruda del A0 -> % de humedad (0 seco, 100 en agua), o -1 si la
// lectura no tiene sentido (sensor desconectado, en corto, o muy fuera de la
// calibracion). Con -1 el automatico no riega: regar a ciegas es lo peligroso.
int suelo_pct(int raw, const Config &c);

// Segundos que el AUTOMATICO deberia regar ahora (0 = nada). En *porque queda
// un texto corto para el log y para HA.
uint16_t decidir(const Estado &e, const Config &c, int suelo, uint32_t ahora_s,
                 const char **porque);

// Segundos que se le conceden a un riego MANUAL de `pedidos` segundos: ignora
// el umbral, la espera y el bloqueo (para eso es manual), pero no el tope
// diario ni BOMBA_MAX_S. Cualquiera en la LAN puede mandar la orden.
uint16_t manual(const Estado &e, const Config &c, uint16_t pedidos);

// Anota un riego terminado. suelo_antes: el % al empezar (-1 si no habia
// lectura valida: entonces no se verifica).
void registrar(Estado &e, uint32_t segundos, int suelo_antes, uint32_t ahora_s);

// Pasado VERIFICAR_S de un riego, compara la humedad. Devuelve true si
// acaba de bloquear el automatico (para avisar una sola vez).
bool verificar(Estado &e, int suelo, uint32_t ahora_s);

// Desbloquea a mano, despues de revisar el tanque.
void rearmar(Estado &e);

}  // namespace riego
