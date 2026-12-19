# riego — la planta, medida y regada desde HA

> **En progreso.** El firmware y las pruebas de la lógica están escritos y pasan
> en el CI; el hardware (sensores y bomba) todavía no está armado.

El NodeMCU ESP8266 con tres cosas:

- un **DHT22** para la temperatura y la humedad del aire,
- un **sensor de humedad de la tierra** en el A0 (capacitivo v1.2, o resistivo),
- una **bomba de agua** chica (5 V, sumergible) detrás de un MOSFET o un relé.

Se presenta solo en Home Assistant como el dispositivo **Riego**: los sensores,
la bomba, el riego automático y sus números. Para que aparezca, basta con
flashearlo; no hay YAML que tocar.

**El automático corre en la placa, no en HA.** HA cambia los números y puede
regar a mano, pero la decisión de regar, y sobre todo la de **apagar** la
bomba, es del nodo. Si se cae el WiFi, el broker o el Mac mini, la planta se
sigue regando y la bomba se sigue apagando. Una bomba que espera un "OFF" por
la red es una inundación esperando un corte.

## Comandos

```bash
cd firmware/riego
cp secrets.ini.example secrets.ini      # y completarlo (WiFi 2,4 GHz, clave OTA)
pio run -e nodemcu -t upload            # la 1ra vez, por USB
pio device monitor                      # ver las lecturas (115200)
pio run -e riego_ota -t upload          # despues, por WiFi
make -C test                            # las pruebas de la logica, sin placa
```

Al terminar, la copia de las credenciales al servidor, como la del relé:

```bash
scp secrets.ini homelab:~/homelab/firmware/riego-secrets.ini
ssh homelab chmod 600 homelab/firmware/riego-secrets.ini
```

## Cableado

| Qué | Pin del NodeMCU | Nota |
|---|---|---|
| DHT22 datos | **D5** (GPIO14) | VCC a 3V3, y una resistencia de 10 kΩ de datos a 3V3 (el módulo de 3 patas ya la trae) |
| Sensor de tierra, salida | **A0** | El A0 del NodeMCU lee 0–3,3 V. VCC a 3V3, **no a 5 V** |
| Sensor de tierra, VCC (solo resistivo) | **D6** (GPIO12) | Compilar con `-DSUELO_VCC_PIN=D6` (ver abajo) |
| Bomba, señal | **D1** (GPIO5) | Al gate del MOSFET, o al IN del relé |
| GND | GND | **Común a todo**, también a la fuente de la bomba |

**La bomba no se alimenta del NodeMCU.** Al arrancar pide varias veces su
corriente nominal y resetea la placa, o la quema. Va con su propia fuente de
5 V, y el NodeMCU solo la conmuta:

- **Con un MOSFET** de nivel lógico (IRLZ44N, AO3400; no el IRF520 de los
  módulos rojos, que con 3,3 V apenas conduce): gate a D1 con 220 Ω, una
  resistencia de 10 kΩ de gate a GND (así la bomba queda apagada mientras el
  ESP arranca), la bomba entre +5 V y el drain, y **un diodo 1N4007 en
  paralelo con la bomba** (cátodo al +5 V). Sin el diodo, el pico al apagarla
  mata el MOSFET tarde o temprano.
- **Con un módulo relé:** la mayoría se activan con LOW. Compilar con
  `-DBOMBA_ACTIVA_ALTO=0`. El firmware deja la bomba apagada lo primero que
  hace al arrancar, pero entre el encendido y ese momento pasan unos cientos de
  ms en que un relé activo en LOW puede chasquear. Con agua no importa; si
  molesta, el MOSFET no lo tiene.

D1 está elegido a propósito: D3, D4 y D8 deciden el modo de arranque del
ESP8266, y D0 y D4 se mueven solos al arrancar. Cualquiera de esos en la bomba
la prende un instante en cada reinicio.

Las opciones de compilación van en `build_flags` de `platformio.ini`:
`-DBOMBA_ACTIVA_ALTO=0`, `-DDHT_TIPO=DHT11` (el azul chico) y
`-DSUELO_VCC_PIN=D6`.

### ¿Capacitivo o resistivo?

El **capacitivo** (placa negra, "v1.2" o "v2.0") no tiene metal expuesto y dura
años. El **resistivo** (dos patas metálicas, con un modulito de comparador) se
corroe en semanas si tiene corriente todo el tiempo. Si es el resistivo, la VCC
del sensor va a D6 y no a 3V3: el firmware lo prende 150 ms solo al medir.

## Calibrar (antes de prender el automático)

El automático viene **apagado** de fábrica: con los números de otro sensor,
"35 %" no quiere decir nada.

1. En HA, dispositivo Riego, mirar **Tierra, lectura cruda** (diagnóstico).
2. Con el sensor **seco, al aire**, anotar la lectura: va en **Calibración seco**.
3. Con el sensor **en un vaso de agua** (hasta la línea, nunca la electrónica):
   va en **Calibración mojado**.
4. Plantarlo, regar a mano hasta que la tierra esté como le gusta a la planta,
   esperar media hora y mirar el %. **Regar bajo** se pone unos 10–15 puntos
   por debajo de eso.
5. Prender **Riego automático**.

Valores típicos del capacitivo v1.2 a 3,3 V: ~780 seco, ~370 en agua (son los
de fábrica). Da igual si el número sube o baja con el agua: se calcula en los
dos sentidos.

## Qué aparece en HA

| Entidad | Qué |
|---|---|
| Temperatura, Humedad del aire | del DHT22 |
| Humedad de la tierra | % según la calibración (0 seco, 100 en agua) |
| Bomba (interruptor) | Prenderla riega **una dosis** y se apaga sola. Apagarla corta el riego |
| Regar ahora (botón) | Lo mismo que prender la bomba |
| Riego automático (interruptor) | Si el nodo riega solo cuando la tierra baja de *Regar bajo* |
| Regar bajo, Dosis, Espera entre riegos, Tope diario | Los números del automático (config) |
| Calibración seco / mojado | Ver arriba |
| Bomba hoy, Último riego | Cuánto regó hoy, y cuándo |
| Problema | Encendido si algo frena el riego; el atributo `motivo` dice qué |
| Decisión | Por qué riega o no, ahora mismo (diagnóstico) |
| Rearmar automático (botón) | Destrabarlo después de un bloqueo (ver abajo) |

Todo cambio de número se guarda en la flash del nodo y sobrevive a un corte de
luz.

## Los seguros

Lo que puede salir mal con una bomba es que no se apague. Por eso, de afuera
hacia adentro:

- **120 s por riego, como mucho**, fijo en el código (`BOMBA_MAX_S`): ni HA ni
  un número mal puesto lo pasan.
- **Un timer del sistema** apaga la bomba 2 s después de su tiempo, aunque
  `loop()` esté trabado reconectando.
- **Tope diario** de segundos de bomba (de fábrica 60 s), y cuenta también lo
  manual: cualquiera en la LAN puede mandar la orden, así que un "ON" repetido
  no vacía el tanque.
- **Espera entre riegos** (de fábrica 60 min), para que el agua llegue al
  sensor antes de decidir de nuevo. **El arranque cuenta como riego**: una placa
  en un bucle de reinicios no riega en cada vuelta. (La cuenta del tope diario
  vive en RAM y vuelve a cero al reiniciar; la espera es lo que frena ahí.)
- **Si la tierra no se moja**, se frena. 10 minutos después de cada riego mira
  si la humedad subió al menos 3 puntos. Si dos riegos seguidos no la mueven
  (tanque vacío, manguera suelta, bomba trabada, o el sensor fuera de la
  maceta), el automático se bloquea y avisa al celular y al HomeDeck. Se
  destraba con **Rearmar automático**. Lo manual sigue andando.
- **Sensor roto, no se riega.** Una lectura pegada a 0 o a 1024, o muy fuera
  de la calibración, no cuenta como "seca": el automático no riega a ciegas.

La lógica de todo eso vive en [`src/riego_logica.cpp`](src/riego_logica.cpp),
C++ sin Arduino, y la prueban [`test/prueba.cpp`](test/prueba.cpp) en el
notebook y el CI.

## Topics

| Topic | Qué |
|---|---|
| `labo/nodo/riego/status`, `ip`, `version` | Los de toda la flota (LWT, retenidos) |
| `labo/sensor/riego/temp`, `hum`, `suelo`, `suelo_raw`, `rssi`, `uptime` | Lecturas cada 30 s, retenidas |
| `labo/riego/estado` | JSON `{bomba, auto, hoy_s, ultimo, problema, decision}`, retenido |
| `labo/riego/config` | JSON con los números vigentes, retenido |
| `labo/riego/bomba/set` | `ON` (una dosis) / `OFF` |
| `labo/riego/auto/set` | `ON` / `OFF` |
| `labo/riego/config/<clave>/set` | `umbral`, `dosis_s`, `espera_min`, `max_diario_s`, `seco_raw`, `mojado_raw` |
| `labo/riego/cmd` | `regar`, `rearmar`, `reset` |
| `labo/alerta/riego` | Los avisos, al celular (homelab-push) y al HomeDeck |

```bash
ssh homelab mosquitto_sub -h 127.0.0.1 -v -t 'labo/riego/#' -t 'labo/sensor/riego/#' -W 40
ssh homelab mosquitto_pub -h 127.0.0.1 -t labo/riego/cmd -m regar
```

## WiFi

Igual que el relé, y por lo mismo: 802.11g y 13 dBm. El router WiFi 6 de la
casa no se entiende con un ESP8266 en 802.11n a toda potencia (ver
[`../esp01_relay/README.md`](../esp01_relay/README.md#wifi-con-el-router-wifi-6)).
Si se le da una `ip_fija` en `secrets.ini`, que esté **fuera del rango del
DHCP del router**, como la del relé y la del HomeDeck.

## Lo que falta probar con la placa

Todo lo de arriba compila y la lógica está probada, pero el nodo nunca corrió
en una placa de verdad. Al armarlo, en este orden:

1. Sin la bomba conectada: que aparezca en HA y que las lecturas tengan
   sentido (monitor serie, o la tarjeta del dispositivo).
2. Calibrar.
3. La bomba **en un balde**, con **Regar ahora**: que corra la dosis y se apague
   sola. Después, sacarla del agua y regar dos veces seguidas (con *Espera* en
   10 min): a los 10 min del segundo tiene que avisar y bloquearse.
4. Recién ahí, la maceta y el automático.
