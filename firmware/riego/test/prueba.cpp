// Pruebas de host de riego_logica.cpp: g++ de la maquina, sin placa.
//
//     make -C firmware/riego/test
//
// Cubren lo que puede inundar algo o dejar la planta sin agua: el tope diario,
// la espera, el bloqueo cuando la tierra no se moja, y que una lectura rota del
// sensor nunca se lea como "seca".
#include <cstdio>
#include <cstring>
#include "riego_logica.h"

using namespace riego;

static int fallas = 0, casos = 0;
#define ESPERO(cond) do { casos++; if (!(cond)) { fallas++; \
  std::printf("FALLA %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static Config cfg() {
  Config c = config_de_fabrica();
  c.auto_on = true;
  return c;
}

static void lecturas() {
  Config c = config_de_fabrica();           // seco 780, mojado 370
  ESPERO(suelo_pct(780, c) == 0);
  ESPERO(suelo_pct(370, c) == 100);
  ESPERO(suelo_pct(575, c) == 50);
  ESPERO(suelo_pct(820, c) == 0);           // algo mas seco que la calibracion
  ESPERO(suelo_pct(340, c) == 100);
  // Rotas: nunca "seca", siempre -1.
  ESPERO(suelo_pct(0, c) == -1);
  ESPERO(suelo_pct(1024, c) == -1);
  ESPERO(suelo_pct(1000, c) == -1);         // muy fuera: el sensor al aire de otro modo
  // Calibracion invertida (sensor resistivo cableado al reves): sigue andando.
  Config r = c; r.seco_raw = 300; r.mojado_raw = 800;
  ESPERO(suelo_pct(300, r) == 0);
  ESPERO(suelo_pct(800, r) == 100);
  // Calibracion sin sentido.
  Config m = c; m.seco_raw = 500; m.mojado_raw = 480;
  ESPERO(suelo_pct(490, m) == -1);
}

static void saneo() {
  Config c = config_de_fabrica();
  c.dosis_s = 9999; c.umbral = 0; c.espera_min = 1; c.max_diario_s = 60000;
  c = sanear(c);
  ESPERO(c.dosis_s == BOMBA_MAX_S);
  ESPERO(c.umbral == 5);
  ESPERO(c.espera_min == 10);
  ESPERO(c.max_diario_s == 600);
  ESPERO(!config_de_fabrica().auto_on);     // de fabrica no riega solo
}

static void decide() {
  Config c = cfg();
  const char *p = nullptr;
  uint32_t t = 0;
  Estado e = estado_inicial(t, 1);
  // Recien arrancado: no riega aunque este seca (bucle de reinicios).
  ESPERO(decidir(e, c, 10, t + 60, &p) == 0);
  t += 61 * 60;
  ESPERO(decidir(e, c, 10, t, &p) == c.dosis_s);
  ESPERO(decidir(e, c, 50, t, &p) == 0);    // humeda
  ESPERO(decidir(e, c, -1, t, &p) == 0);    // sensor roto: no riega a ciegas
  Config apagado = c; apagado.auto_on = false;
  ESPERO(decidir(e, apagado, 10, t, &p) == 0);
  ESPERO(std::strcmp(p, "automatico apagado") == 0);

  // Riega, y no repite hasta verificar y cumplir la espera.
  registrar(e, 8, 10, t);
  ESPERO(decidir(e, c, 10, t + 5 * 60, &p) == 0);
  ESPERO(verificar(e, 20, t + VERIFICAR_S) == false);   // subio 10: bien
  ESPERO(e.sin_subida == 0);
  ESPERO(decidir(e, c, 10, t + 30 * 60, &p) == 0);      // espera de 60 min
  ESPERO(decidir(e, c, 10, t + 60 * 60, &p) == 8);
}

static void tope_diario() {
  Config c = cfg();
  c.max_diario_s = 20; c.dosis_s = 8;
  uint32_t t = 100000;
  Estado e = estado_inicial(0, 7);
  ESPERO(decidir(e, c, 10, t, nullptr) == 8);
  registrar(e, 8, 10, t); verificar(e, 30, t += VERIFICAR_S);
  t += 3600;
  registrar(e, 8, 10, t); verificar(e, 30, t += VERIFICAR_S);
  t += 3600;
  ESPERO(decidir(e, c, 10, t, nullptr) == 4);           // quedan 4 s del dia
  registrar(e, 4, 10, t); verificar(e, 30, t += VERIFICAR_S);
  t += 3600;
  ESPERO(decidir(e, c, 10, t, nullptr) == 0);
  ESPERO(manual(e, c, 30) == 0);                         // el manual tambien respeta el tope
  nuevo_dia(e, 8);
  ESPERO(e.hoy_s == 0);
  ESPERO(decidir(e, c, 10, t, nullptr) == 8);
  ESPERO(manual(e, c, 500) == 20);                       // y BOMBA_MAX_S / el tope
  c.max_diario_s = 600;
  ESPERO(manual(e, c, 500) == BOMBA_MAX_S);
}

static void bloqueo() {
  Config c = cfg();
  uint32_t t = 0;
  Estado e = estado_inicial(t, 1);
  t += 3600;
  // Dos riegos sin que la tierra suba: tanque vacio.
  registrar(e, 8, 10, t);
  ESPERO(verificar(e, 11, t + VERIFICAR_S) == false);
  ESPERO(e.sin_subida == 1 && !e.bloqueado);
  t += 2 * 3600;
  registrar(e, 8, 10, t);
  ESPERO(verificar(e, 10, t + VERIFICAR_S - 1) == false); // todavia no toca
  ESPERO(verificar(e, 10, t + VERIFICAR_S) == true);      // bloquea, una vez
  ESPERO(e.bloqueado);
  ESPERO(decidir(e, c, 10, t + 5 * 3600, nullptr) == 0);
  ESPERO(manual(e, c, 5) == 5);                           // el manual sigue andando
  rearmar(e);
  ESPERO(!e.bloqueado && e.sin_subida == 0);
  ESPERO(decidir(e, c, 10, t + 5 * 3600, nullptr) == 8);

  // Sin lectura al verificar: no juzga, ni a favor ni en contra.
  Estado f = estado_inicial(0, 1);
  registrar(f, 8, 10, 4000);
  ESPERO(verificar(f, -1, 4000 + VERIFICAR_S) == false);
  ESPERO(f.sin_subida == 0 && f.verificar_en_s == 0);
  // Riego sin lectura previa: no queda verificacion colgada que frene todo.
  Estado g = estado_inicial(0, 1);
  registrar(g, 8, -1, 4000);
  ESPERO(g.verificar_en_s == 0);

  // Manual justo despues de un automatico: se juzga la tanda contra la
  // humedad de antes del primero.
  Estado h = estado_inicial(0, 1);
  registrar(h, 8, 10, 4000);
  registrar(h, 5, 12, 4100);
  ESPERO(h.suelo_antes == 10);
  ESPERO(h.verificar_en_s == 4100 + VERIFICAR_S);
  ESPERO(verificar(h, 14, 4100 + VERIFICAR_S) == false && h.sin_subida == 0);
}

int main() {
  lecturas();
  saneo();
  decide();
  tope_diario();
  bloqueo();
  std::printf("%d casos, %d fallas\n", casos, fallas);
  return fallas ? 1 : 0;
}
