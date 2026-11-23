// riego_logica.cpp - ver riego_logica.h.
#include "riego_logica.h"

namespace riego {

static uint16_t limitar(int v, int lo, int hi) {
  return (uint16_t)(v < lo ? lo : (v > hi ? hi : v));
}

Config config_de_fabrica() {
  Config c;
  c.auto_on = false;      // arranca apagado: primero calibrar, despues prender
  c.umbral = 35;
  c.dosis_s = 8;
  c.espera_min = 60;
  c.max_diario_s = 60;
  c.seco_raw = 780;
  c.mojado_raw = 370;
  return c;
}

Config sanear(Config c) {
  c.umbral = (uint8_t)limitar(c.umbral, 5, 90);
  c.dosis_s = limitar(c.dosis_s, 1, BOMBA_MAX_S);
  c.espera_min = limitar(c.espera_min, 10, 24 * 60);
  c.max_diario_s = limitar(c.max_diario_s, 0, 10 * 60);
  c.seco_raw = limitar(c.seco_raw, 0, 1024);
  c.mojado_raw = limitar(c.mojado_raw, 0, 1024);
  return c;
}

Estado estado_inicial(uint32_t ahora_s, int32_t dia) {
  Estado e;
  e.ultimo_fin_s = ahora_s;
  e.hoy_s = 0;
  e.dia = dia;
  e.suelo_antes = -1;
  e.verificar_en_s = 0;
  e.sin_subida = 0;
  e.bloqueado = false;
  return e;
}

void nuevo_dia(Estado &e, int32_t dia) {
  if (dia != e.dia) {
    e.dia = dia;
    e.hoy_s = 0;
  }
}

int suelo_pct(int raw, const Config &c) {
  // Pegado a los extremos del ADC: cable cortado o en corto.
  if (raw < 15 || raw > 1010) return -1;
  int span = (int)c.seco_raw - (int)c.mojado_raw;   // > 0 en los sensores comunes
  int ancho = span < 0 ? -span : span;
  if (ancho < 50) return -1;                       // calibracion sin sentido
  // Funciona en los dos sentidos: lo que importa es donde cae entre seco y
  // mojado, no si el numero sube o baja con el agua.
  int pct = ((int)c.seco_raw - raw) * 100 / span;
  // Un poco fuera de la calibracion es normal (tierra mas seca que la del dia
  // en que se calibro). Muy fuera es otra cosa: el sensor no esta en la tierra.
  if (pct < -25 || pct > 125) return -1;
  return pct < 0 ? 0 : (pct > 100 ? 100 : pct);
}

uint16_t decidir(const Estado &e, const Config &c, int suelo, uint32_t ahora_s,
                 const char **porque) {
  const char *dummy;
  if (!porque) porque = &dummy;
  if (!c.auto_on)       { *porque = "automatico apagado"; return 0; }
  if (e.bloqueado)      { *porque = "bloqueado: la tierra no se mojo al regar"; return 0; }
  if (suelo < 0)        { *porque = "sensor de tierra sin lectura valida"; return 0; }
  if (suelo >= c.umbral){ *porque = "la tierra esta humeda"; return 0; }
  if (e.verificar_en_s) { *porque = "esperando ver si el ultimo riego mojo"; return 0; }
  if (ahora_s - e.ultimo_fin_s < (uint32_t)c.espera_min * 60) {
    *porque = "muy poco desde el ultimo riego";
    return 0;
  }
  if (e.hoy_s >= c.max_diario_s) { *porque = "tope diario alcanzado"; return 0; }
  uint32_t s = c.dosis_s;
  if (s > c.max_diario_s - e.hoy_s) s = c.max_diario_s - e.hoy_s;
  if (s > BOMBA_MAX_S) s = BOMBA_MAX_S;
  *porque = "la tierra esta seca";
  return (uint16_t)s;
}

uint16_t manual(const Estado &e, const Config &c, uint16_t pedidos) {
  if (e.hoy_s >= c.max_diario_s) return 0;
  uint32_t s = pedidos;
  if (s > c.max_diario_s - e.hoy_s) s = c.max_diario_s - e.hoy_s;
  if (s > BOMBA_MAX_S) s = BOMBA_MAX_S;
  return (uint16_t)s;
}

void registrar(Estado &e, uint32_t segundos, int suelo_antes, uint32_t ahora_s) {
  e.hoy_s += segundos;
  e.ultimo_fin_s = ahora_s;
  if (segundos == 0) return;
  // Si ya habia una verificacion pendiente (un manual justo despues de un
  // automatico), la tanda se juzga junta: contra la humedad de ANTES del
  // primero, y 10 min despues del ultimo.
  bool pendiente = e.verificar_en_s != 0 && e.suelo_antes >= 0;
  if (!pendiente) e.suelo_antes = suelo_antes;
  e.verificar_en_s = e.suelo_antes < 0 ? 0 : ahora_s + VERIFICAR_S;
}

bool verificar(Estado &e, int suelo, uint32_t ahora_s) {
  if (e.verificar_en_s == 0 || (int32_t)(ahora_s - e.verificar_en_s) < 0) return false;
  e.verificar_en_s = 0;
  if (suelo < 0 || e.suelo_antes < 0) return false;   // sin lectura: no se juzga
  if (suelo - e.suelo_antes >= SUBIDA_MIN) {
    e.sin_subida = 0;
    return false;
  }
  if (e.sin_subida < 255) e.sin_subida++;
  if (e.sin_subida >= SIN_SUBIDA_BLOQUEA && !e.bloqueado) {
    e.bloqueado = true;
    return true;
  }
  return false;
}

void rearmar(Estado &e) {
  e.bloqueado = false;
  e.sin_subida = 0;
}

}  // namespace riego
