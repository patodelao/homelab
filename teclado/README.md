# teclado/ — el MK-16, teclas físicas que le hablan al servidor

El MK-16 es un teclado casero de 16 teclas con pantalla, armado sobre un Arduino
Uno. Vive en la pieza, a metros del Mac mini, así que le habla **directo al
servidor por Bluetooth**: sin PC de por medio, sin WiFi, sin nube.

Es lo que le faltaba al escritorio. El HomeDeck es para mirar y ajustar con
calma; el MK-16 es para lo que se hace **sin mirar**: una tecla, una acción, y
la confirmación en la pantalla.

| | |
|---|---|
| Hardware | Arduino Uno, matriz 4×4 con diodos, OLED SSD1306 128×64, Bluetooth **HC-06**, receptor y LED **infrarrojos** |
| Firmware | en el proyecto de KiCad: `Documents\KiCad\teclado custom\firmware\mk16_v2` (v2.6.0, en git). La mascota se elige al compilar: amebas o capibara |
| Se conecta a | el Mac mini, por **RFCOMM** (el "puerto serie" del HC-06), MAC `98:D3:32:70:C8:BE` |
| Puente | [`teclado_mk16.py`](teclado_mk16.py) → servicio `homelab-teclado` |
| Mapa de teclas | [`teclado.toml`](teclado.toml), se recarga solo |
| Aparece en HA | como el dispositivo **MK-16**: enlace, modo, pulsaciones y un disparador por tecla |

## Cómo se usa

Dos **modos**: **Casa**, solo con la casa, y **Media**, solo con
multimedia. Se cambia de uno a otro con **un toque a ESC**, y el nombre del
modo va en la barra de arriba de la pantalla.

```
      Casa                        Media
[ESC] [LIV] [PZA] [LED]     [ESC] [ TV] [VL-] [VL+]
[NOC] [PEL] [TRB] [OFF]     [MUT] [ANT] [PLY] [SIG]
[ L-] [ L+] [ T-] [ T+]     [FTE] [ FS] [SUB] [ - ]
[ PC] [BLQ] [APG] [ - ]     [ ^ ] [ < ] [ v ] [ > ]
                                                       - = libre
```

- **ESC:** un toque cambia de modo. Mantenida muestra el **mapa** mientras se
  sostiene, y a los 3 s los **datos del equipo**.
- **Combinaciones:** ESC + otra tecla mantenidas **medio segundo**, en
  cualquier orden (una barra muestra el avance). Con ESC apretada, la otra
  tecla no hace lo suyo. Hoy están **ESC + PC**: la tele sola, en cualquier
  modo, y en Media **ESC + →**: el snake. Las demás se asignan en `[combos]`
  del `teclado.toml` (o en `[modos.<modo>.combos]`, solo para un modo) y,
  mientras tanto, dicen *Sin combo*.
- **PC** (en Casa) prende el PC **y la tele**: la tele solo si estaba
  apagada. Cuando el PC se apaga, la tele se apaga sola 2 s después (ver
  [La pantalla se apaga con el PC](#la-pantalla-se-apaga-con-el-pc)).

**Media sigue los dibujos de las teclas físicas**: volumen arriba a la
derecha; silencio, anterior, pausa y siguiente en la segunda fila; la última
fila tiene flechas (↑ ← ↓ →) y manda **flechas de verdad** al PC, que se
repiten al mantenerlas (en YouTube o VLC: adelantar, retroceder, volumen del
reproductor; van a la ventana que tenga el foco). La fila de Bloq Num, Z, C y
V, que son decoración, quedó para la tele y el reproductor: entrada de la tele
(FTE), pantalla completa (FS, la tecla F) y subtítulos (SUB, la C de YouTube).
En la pantalla las flechas se ven como `^ < v >`, que es lo que traen sus
fuentes.

Media no tiene teclas de la casa: las que no nombra heredarían las de Casa,
así que las libres se declaran `nada` en `teclado.toml`.

Si el orden de las flechas no es ese, se cambia en `teclado.toml` (teclas 12 a
15 de `[modos.Media]`).

- **Cada tecla confirma lo que pasó de verdad.** La caja grande muestra la
  etiqueta al instante; un momento después la línea de abajo dice *Pieza ON*,
  *Living 40%*, *Vol +* o *PC apaga* — recién cuando el puente de la luz o el
  agente del PC contestaron. Si nadie contesta dice *Pieza ?* o *PC no resp*;
  si la luz está desconectada, *Tira n/d*, sin mandar nada; si el agente del PC
  no conoce la orden, *Ag. viejo*.
- **Brillo y volumen se repiten** mientras la tecla siga apretada.
- **APG pide mantener.** Mientras se aprieta, una barra se llena bajo la caja;
  a los 0,6 s se dispara. Un toque suelto solo muestra *Mantenla*. Apagar un PC
  no puede ser un roce.
- **Mientras el PC se apaga, APG se vuelve CAN** (en Media, la flecha ↓, que
  está en el mismo lugar) y la línea de abajo muestra la cuenta (*PC 0:19*). Da igual quién pidió el apagado —el teclado, el HomeDeck,
  HA o la voz—: el puente escucha la confirmación del PC, no la orden. Un toque
  a CAN lo cancela; es la tecla que uno tiene bajo el dedo cuando se arrepiente.
- **El mapa** (ESC mantenida): la pantalla entera como grilla de 4×4 con
  cada etiqueta en el lugar físico de su tecla, y las que tienen su luz (o la
  tele) encendida en video inverso. **Los datos del equipo** (ESC mantenida
  3 s): pulsaciones, encendido, enlace, crc, errores.
- La barra de arriba muestra el **modo**, la **hora** del servidor y el estado
  del enlace; sin servidor, vuelve a decir *MK-16*, la hora pasa a `--:--` y el
  icono a una cruz.
- **Las alertas del bus** (`labo/alerta/#`) despiertan la pantalla y quedan en
  video inverso hasta la próxima tecla.
- **El contraste baja en dos pasos:** cuando se pone el sol (60) y a la hora de
  dormir, 23:00–07:30 (8).
- **La mascota reacciona a la casa.** Las amebas de la pantalla se agitan
  cuando se prende una luz de `[luces]` (nace un planeador y las generaciones
  se aceleran unos segundos), se encogen con una alerta y **duermen** con la
  tele apagada o a la hora de dormir: generaciones lentas, casi sin
  nacimientos y sin palpitar. El capibara, si se compila con él, salta con la
  luz o la alerta y se duerme a los 3 s sin teclas cuando la casa duerme.

### El snake

En **Media, ESC + →** abre un snake a pantalla completa: 32 × 16 celdas de
4 × 4 px. Se maneja con las flechas de la última fila, la viborita atraviesa
los bordes (en la OLED no se ve dónde termina la cancha) y se pierde al
chocar con el propio cuerpo. Cada manzana suma un punto y la acelera un poco.
Al perder muestra los puntos y el **récord**, que queda en la EEPROM; una
flecha empieza otra partida y **ESC sale**.

Corre entero en el teclado: el puente solo lo abre (`juego snake` manda
`J,snake`) y mientras se juega **ninguna tecla sale del teclado**, así las
flechas no se van al PC. Si empieza la cuenta del apagado del PC, el juego se
cierra: la tecla para cancelarla es ↓.

## Infrarrojo

El teclado emite y recibe infrarrojo: está frente a la tele Samsung de la
pieza, así que hace de control remoto del home-lab.

```
receptor 38 kHz (VS1838B / TSOP38238)      LED IR 940 nm
  OUT ──> D11                                D12 ──[220 Ω]──>|── GND
  GND ──> GND                                     (pata larga al lado del pin)
  VCC ──> 5V
```

El LED va **directo del pin con su resistencia**, sin transistor: 220 Ω son
unos 17 mA, dentro de lo que aguanta un pin del Uno, y alcanza para la tele a
un par de metros. Sin la resistencia, el LED le pide al pin más de lo que da.
Si el alcance queda corto: 150 Ω (no menos de 100), o un 2N2222.

- **Emitir:** `ir <nombre>` es una acción más de `teclado.toml`. **ESC + PC**
  prende o apaga la tele (ver abajo: sabe cómo está). HA también puede emitir publicando un nombre de
  `[ir]` (o un código suelto, `samsung 0707 02`) en `labo/nodo/mk16/ir/enviar`.
- **Recibir y aprender:** apuntar cualquier control Samsung o NEC al teclado y
  apretar un botón. La línea de abajo muestra el código (`S 0707 02`) o su
  nombre si ya está en `[ir]`, el log del puente lo anota y sale por
  `labo/nodo/mk16/ir/recibido` (JSON). Para usarlo, se copia a `[ir]` con un
  nombre.
- **Solo Samsung y NEC.** Cada protocolo de IRremote cuesta flash, y esos dos
  cubren la tele y la mayoría de los controles baratos.
- **El puente se calla mientras el teclado emite.** La portadora de 38 kHz sale
  por software, y cada byte que llega por el HC-06 la corta ~1 ms. El puente
  manda `R` y no le escribe nada más al teclado durante la emisión (~0,15 s).
  Al recibir no hay cómo coordinar: si justo llega un latido mientras se
  apunta el control, ese código se pierde y hay que apretar de nuevo.

Los códigos de la tele en `[ir]` son los estándar de Samsung (dirección
`0707`). `tv_apagar` y `tv_prender` son **discretos** —no están en el control,
pero muchas Samsung los entienden— y hay que confirmarlos con esta tele. El de
apagar es el que necesita la automatización *PC apagado → apagar TV*, que
quedó en pausa cuando se retiró el nodo `pieza`: un "alternar" repetido tres
veces la prendería de nuevo.

### La pantalla se apaga con el PC

La tele es la pantalla del PC, y era lo único que quedaba prendido al apagarlo:
seguía con "sin señal" hasta que su propio ahorro la apagaba a los 15 minutos.
El teclado vive al pie de la pantalla y la apaga **2 segundos después de que
se apaga el PC**, venga el apagado de donde venga (APG, HA, el HomeDeck, la voz
o el menú de Windows): todos terminan en el Last Will del agente del PC, que el
puente escucha. Espera esos 2 s y mira de nuevo antes de emitir, así un agente
que se reinicia o un corte de red de un segundo no apagan la pantalla. Vive en
el puente y no en HA (`apagar_tras_pc` en `[tele]`), así anda con HA caído.

Funciona porque el USB del PC sigue dando corriente con el PC apagado: en los
apagados del 6 al 9 de octubre el teclado no perdió el enlace. Un reinicio del
PC también apaga la pantalla; se prende con la tecla TV o con PC.

La **tecla TV** (al lado de ESC, en Media) y **ESC + PC** son el botón POWER
del control: cada toque emite, sin preguntar el estado; el que la aprieta está
mirando la tele. El estado se da vuelta igual, para que el apagado automático
acierte.

### La tele con estado

La tele no avisa si está prendida, y su control solo trae un código de
encendido: el que **alterna**. Mandarlo a ciegas es jugar a la ruleta, y
repetirlo "por si no llegó" la vuelve a prender. Eso importa en lo automático
(el apagado con el PC, HA, la tecla PC), no en la tecla TV.

El puente recuerda **el último hecho** que sabe de la tele:

- **Lo que pidió él.** Después de apagarla, queda apagada para el puente.
- **Lo que oyó del control remoto.** El receptor del teclado está al pie de
  la tele: si se aprieta POWER en el control y el teclado lo capta, el
  puente da vuelta el estado.
- **Los cambios de la tira LED**, que se alimenta del USB de la tele: que
  aparezca prueba que la tele se prendió (segundos después); que se caiga,
  que se apagó. Pero **tras apagarla, la tira sigue con corriente de 7 a 16
  minutos** (medido el 09-10-2026), así que su nivel no sirve: la primera
  versión le creía a la tira a los 45 s, la daba por prendida, y el siguiente
  "apagar" la prendía. Por eso cuentan sus cambios, no su nivel.

Con eso, `tele encender` solo emite si la tele está apagada, `tele apagar`
solo si está prendida, y si ya está como se pidió avisa *Tele ya ON* /
*Ya apagada*. Al prender con la tira caída, el aviso confirma de verdad
(*Prendiendo* → *Tele ON* cuando vuelve, o *Tele ?* si en 30 s no volvió:
el infrarrojo no llegó). Apagar no se puede confirmar a tiempo.

En el mapa, la tecla de la tele se ve en video inverso con la tele prendida.
En HA es **`switch.mk_16_tele`**.

**Lo que queda abierto:** apagarla con el control sin que el teclado lo oiga
deja al puente creyéndola prendida hasta que la tira se cae, y un "apagar" en
ese rato la prendería. Lo cierran los códigos **discretos** `tv_apagar` y
`tv_prender` (no están en el control, pero muchas Samsung los entienden): con
ellos, apagar una tele apagada no hace nada. Se están probando con **ESC +
VL-** y **ESC + VL+**; si andan, van en `encender` y `apagar` de `[tele]`.

**Alcance:** con el LED directo del pin (17 mA) hay que apuntar desde cerca,
justo debajo del receptor de la tele. Con el 2N2222 el LED puede llevar
~100 mA en pulsos y alcanza desde cualquier lugar del escritorio.

## Por qué Bluetooth directo al Mac mini

El teclado no sale de la pieza y el servidor está en la misma pieza. El HC-06
ya estaba en la placa, y el Mac mini tiene Bluetooth 4.0 **dual**: el mismo
adaptador maneja la tira LED por BLE y el teclado por Bluetooth clásico, a la
vez. No hizo falta nada nuevo: ni un ESP32 con WiFi, ni dejar un PC prendido
haciendo de puente.

Del lado del servidor no hay `rfcomm bind` ni `/dev/rfcomm0`: el puente abre un
socket `AF_BLUETOOTH` / `BTPROTO_RFCOMM` con la biblioteca estándar de Python.
Si el teclado se apaga, el puente lo reintenta cada 5–30 s y vuelve a enlazarse
solo, en unos 3 segundos.

El HC-06 acepta **una sola conexión**. Mientras el servidor lo tiene tomado,
ningún celular se le puede conectar (ni falta que hace).

## Cambiar lo que hace una tecla

Editar [`teclado.toml`](teclado.toml) y subirlo:

```bash
scp teclado/teclado.toml homelab:/home/macmini/homelab/
```

En menos de 5 segundos el teclado tiene las etiquetas nuevas, **sin reiniciar
el servicio ni reflashear**. Si el archivo quedó con un error, el puente lo dice
en el log y sigue con el mapa anterior:

```bash
ssh homelab "journalctl -u homelab-teclado -n 20 -o cat"
```

Las acciones posibles están explicadas al principio del propio archivo. Dos
reglas:

- Si una tecla tiene `mantener`, su toque se dispara al **soltar** (hay que
  esperar a ver si era un toque); si no, al **presionar**, que se siente más
  rápido. Por eso las luces no tienen `mantener`.
- **Un modo cambia solo las teclas que nombra**; las demás heredan las de
  `[teclas]`, por eso Media declara las libres con `nada`. Un modo nuevo es
  una tabla `[modos.<Nombre>.teclas.N]` más; el toque a ESC lo suma al
  recorrido y HA a su selector.
- **Una acción puede ser una lista** y se hacen todas a la vez:
  `toque = ["escena encender_pc", "tele encender"]`.
- **Las combinaciones de `[combos]` valen en todos los modos.** Un modo suma
  las suyas en `[modos.<Nombre>.combos]`, y si repite un número, la suya gana
  mientras ese modo está activo (así el snake vive solo en Media).
- **Una pulsación es de la tecla que era al presionarla.** Si el mapa cambia
  con la tecla apretada (APG que pasa a CAN, o un cambio de modo desde HA), su
  "mantener" y su "soltar" no caen en la tecla nueva.

### Cómo cambia el mapa por dentro

El mapa que ve el teclado es **base + modo + apagado**: las teclas de
`[teclas]`, encima las del modo actual, y encima el `apagando` de las teclas que
lo tienen, mientras corre la cuenta del PC. Cada vez que algo de eso cambia, el
puente le manda al teclado **solo las teclas que cambiaron** (un cambio de modo
son 6 líneas, unos 200 ms) y un latido con el crc nuevo.

El modo vive en el puente y se guarda **retenido en MQTT** (`labo/nodo/mk16/modo`),
así que sobrevive a reiniciar el servicio o el servidor, sin archivos de estado.

## En Home Assistant

El puente publica por MQTT Discovery, sin configurar nada en HA:

| Entidad | Qué es |
|---|---|
| `binary_sensor.mk_16_enlace` | *conectado* mientras el teclado está enlazado al servidor |
| `select.mk_16_modo` | el modo actual; cambiarlo desde HA cambia el teclado |
| `switch.mk_16_tele` | la tele: estado por la tira LED, órdenes por infrarrojo (disponible con el teclado enlazado) |
| `sensor.mk_16_pulsaciones` | el contador histórico del teclado (el de su EEPROM), cada minuto |
| `sensor.mk_16_lineas_descartadas` | líneas que llegaron dañadas desde que arrancó (diagnóstico) |
| disparadores `tecla_NN` | pulsación corta por tecla, y larga en las que mantienen en algún modo |

Los disparadores llegan siempre, tenga la tecla acción propia o no, y en todos
los modos: una tecla se puede dejar con `toque = "nada"` y manejarla entera
desde HA, y si importa el modo, la automatización mira `select.mk_16_modo`.

Con el modo como selector, HA también lo puede cambiar solo, p. ej. pasar a
*Media* cuando se enciende el PC:

```yaml
- action: select.select_option
  target:
    entity_id: select.mk_16_modo
  data:
    option: Media
```

Y **HA puede escribir en la pantalla** del teclado:

```yaml
- action: mqtt.publish
  data:
    topic: labo/nodo/mk16/mostrar
    payload: "Cena lista"     # 10 letras; las tildes se caen solas
```

Dos automatizaciones de [`homeassistant/`](../homeassistant/README.md) son para
el teclado: `publicar_sol` (el sol al bus, para el contraste) y
`teclado_sin_enlace`, que avisa por `labo/alerta/teclado` si el PC lleva 15
minutos encendido y el teclado sigue sin enlazar. Con el PC apagado no avisa:
hoy el teclado se alimenta de su USB.

| Topic | Qué es |
|---|---|
| `labo/nodo/mk16/status` | `online` con el teclado enlazado, `offline` si no (y como Last Will del puente) |
| `labo/nodo/mk16/tecla` | `05_toque`, `14_mantener`: cada tecla, para los disparadores de HA |
| `labo/nodo/mk16/modo` · `/modo/set` | modo actual (retenido) y el pedido de cambio |
| `labo/nodo/mk16/mostrar` | texto a mostrar en la pantalla |
| `labo/nodo/mk16/version` | versión del puente, retenida |
| `labo/sensor/mk16/pulsaciones` · `/errores` | estadísticas del teclado, retenidas |
| `labo/estado/sol` | `arriba` / `abajo`, lo publica HA (retenido) |
| `labo/nodo/mk16/ir/enviar` | nombre de `[ir]` o código suelto a emitir |
| `labo/nodo/mk16/tele` · `/tele/set` | estado de la tele (`ON` / `OFF` / `desconocido`, retenido) y pedido (`ON` / `OFF` / `ALTERNAR`) |
| `labo/nodo/mk16/ir/recibido` | `{"protocolo", "direccion", "comando", "nombre"}` de lo que llegó al receptor |

Las acciones usan los topics de siempre: `labo/actuador/<luz>/set` directo a
los puentes (igual que el HomeDeck, así las luces andan con HA caído),
`labo/escena/set` para las escenas y `labo/nodo/pc/cmd` para el PC. Ese último
el puente también lo **escucha** (puede, porque tiene credenciales): de ahí saca
de cuánto es la cuenta del apagado, porque el ack del PC no trae el número.

## El protocolo

Texto, una línea por mensaje, a 9600 baudios (lo que da el HC-06 de fábrica).
El firmware habla el mismo protocolo por USB a 115200, así que se puede probar
desde cualquier PC con un monitor serie.

| Teclado → servidor | |
|---|---|
| `I,MK-16,2.6.0,<crc>` | al arrancar |
| `K,<id>,<1\|0>,<etiqueta>` | tecla presionada / soltada (`id` = fila × 4 + columna) |
| `M,<id>` | tecla mantenida 0,6 s (solo las que tienen `mantener` o `repetir`) |
| `F,<id>` | ESC + tecla mantenidas medio segundo: una combinación (la tecla no se mandó como `K`). `F,00` es ESC sola, tocada |
| `X,<S\|N>,<dirección>,<comando>` | código infrarrojo recibido, en hex (S = Samsung, N = NEC) |
| `S,<pulsaciones>,<errores>` | estadísticas, al arrancar y cada minuto |
| `?` | el mapa no coincide: pide que se lo reenvíen |

| Servidor → teclado (cada línea termina en `*<XOR en hex>`) | |
|---|---|
| `H,<HH:MM>,<crc>,<activas>,<duerme>` | latido cada 5 s: hora, crc del mapa, qué teclas tienen su luz encendida y si la casa duerme (tele apagada o de noche: `1`). Un firmware anterior a la v2.6.0 ignora el último campo |
| `L,<id>,<banderas>,<etiqueta>` | una tecla del mapa (bandera 1 = mantener, 2 = repetir) |
| `N,<nombre>` | el modo, para la barra (8 letras) |
| `C,<segundos>,<texto>` | cuenta regresiva; `C,0,` la corta |
| `P,` | "¿estás ahí?": el teclado contesta con `S` (desde la v2.3.0) |
| `R,<S\|N>,<dirección>,<comando>,<repeticiones>` | emitir un código infrarrojo (v2.4.0) |
| `J,<juego>` | abrir un juego: hoy solo `snake` (v2.6.0) |
| `V,L` | se prendió una luz: la mascota se agita (v2.6.0). Solo cambios en vivo, nunca los retenidos del broker |
| `T,<texto>` / `A,<texto>` | aviso breve / alerta |
| `B,<contraste>` | contraste de la pantalla (0–255) |

Cinco decisiones que conviene no deshacer:

- **El checksum no es adorno.** El HC-06 está en `SoftwareSerial`, que apaga
  las interrupciones mientras transmite cada byte: si llega algo justo cuando el
  teclado manda una tecla, ese byte se corrompe. El teclado descarta la línea
  dañada. No es teórico: medido con uso normal, se pierde una línea cada ~9
  pulsaciones (22 en 197, `sensor.mk_16_lineas_descartadas`). El momento
  típico es **soltar la tecla justo cuando llega la confirmación** de la
  acción: las dos cosas pasan unos 100–300 ms después de presionar.
- **El servidor manda estado, no órdenes.** Como todo se repite en el próximo
  latido, una línea perdida se arregla sola en 5 segundos. Nada de lo que viaja
  hacia el teclado es grave si se pierde.
- **El mapa se verifica por crc.** El teclado guarda el mapa en su EEPROM y
  calcula un CRC-8 que el servidor también calcula y manda en cada latido. Si
  no coinciden —un `L` corrompido, un `teclado.toml` nuevo— el teclado pide el
  mapa con `?`. La EEPROM se escribe recién cuando el crc cierra, así un mapa a
  medio llegar no gasta ciclos de escritura.
- **Enlazado quiere decir que el teclado contesta**, no que el RFCOMM conectó.
  El 06-10-2026 se soltó el cable que va del Uno al RXD del HC-06: el enlace
  conectaba perfecto, el servidor le hablaba al teclado y el teclado le
  contestaba al vacío. Nada lo decía, y el síntoma fue "no vuelve a Casa". Por
  eso ahora el puente marca *online* recién con la primera línea que llega (al
  conectar le manda `P,`, que se contesta al toque), le vuelve a preguntar a
  los 75 s de silencio y a los 150 s corta y reconecta, avisando en el log una
  vez por racha. En HA el teclado aparece desconectado, y
  `teclado_sin_enlace` avisa a los 15 minutos.
- **La cuenta regresiva la lleva el teclado.** El servidor manda una sola línea
  con los segundos y el teclado cuenta con su reloj; cada 30 s se la recuerda,
  por si esa línea se perdió. Una línea por segundo serían 1200 líneas para un
  apagado de 20 minutos, cada una con su chance de chocar con una tecla.

Probado el 06-10-2026 contra el teclado real: el crc de Python y el del
firmware coinciden, una línea con checksum roto se descarta y el teclado vuelve
a pedir el mapa, y tras reiniciarlo el mapa sigue en la EEPROM. El cambio de
modo por MQTT y las órdenes multimedia (`volumen+:ok`) se probaron punta a
punta.

## Reconstruir desde cero

1. **Emparejar** el HC-06 con el servidor (PIN `1234`). El emparejamiento lo
   guarda BlueZ en `/var/lib/bluetooth`, así que un Debian reinstalado lo pierde:

   ```bash
   MAC=98:D3:32:70:C8:BE
   { echo "agent KeyboardOnly"; echo "default-agent"; echo "scan bredr"; sleep 12
     echo "scan off"; echo "pair $MAC"; sleep 6; echo "1234"; sleep 5
     echo "trust $MAC"; sleep 1; echo "quit"; } | sudo bluetoothctl
   sudo bluetoothctl pairable off    # el agente lo deja en "yes"; estaba en "no"
   ```

   Comprobar con `bluetoothctl info $MAC` → `Paired: yes`, `Trusted: yes` y el
   UUID *Serial Port*.

2. **Credenciales** para las teclas del PC (el ACL del broker no deja a los
   anónimos mandar órdenes). Son las de `fleet`, que ya están en `push.env`:

   ```bash
   cd ~/homelab && (umask 077; grep -E "^MQTT_(USER|PASS)=" push.env > teclado.env)
   ```

3. **El puente y su servicio:**

   ```bash
   scp teclado/teclado_mk16.py teclado/teclado.toml homelab:/home/macmini/homelab/
   scp servidor/systemd/homelab-teclado.service homelab:/tmp/
   ssh homelab "sudo mv /tmp/homelab-teclado.service /etc/systemd/system/ && sudo systemctl daemon-reload && sudo systemctl enable --now homelab-teclado"
   ```

4. Para las teclas multimedia, el **agente del PC** tiene que ser el del
   06-10-2026 o posterior (`pc/pc_agente.py`; ver [`pc/`](../pc/README.md)).

## Si algo no anda

| Síntoma | Qué mirar |
|---|---|
| El icono de la barra es una cruz y la hora `--:--` | `systemctl status homelab-teclado`; el log dice por qué no enlaza (`sin teclado: Host is down` = apagado o fuera de alcance) |
| El log dice `Permission denied` o `Connection refused` al enlazar | Se perdió el emparejamiento: repetir el paso 1 |
| La pantalla tiene hora pero las teclas no hacen nada, y el log dice `el teclado no contesta` | El servidor le habla al teclado pero no al revés: el cable de **D7 → divisor 1 kΩ / 2 kΩ → RXD del HC-06**. Para confirmarlo, con `homelab-teclado` parado, la prueba `04_hc06_eco` tiene que recibir `OK` al `AT`; si no, es ese cable |
| Las teclas del PC dicen *Sin clave* | Falta `teclado.env` (paso 2) |
| Las teclas del PC dicen *PC no resp* | El agente del PC no contestó en 3 s (ver [`pc/`](../pc/README.md)) |
| Las teclas multimedia dicen *Ag. viejo* | El agente del PC es anterior al 06-10-2026: actualizarlo |
| Una luz dice *?* | Su puente no confirmó el cambio en 3 s: mirar su servicio (`homelab-tuya`, `homelab-led`) |
| APG no pasa a CAN cuando el apagado sale de otro lado | El puente no ve `labo/nodo/pc/ack` o corre sin credenciales (`teclado.env`) |
| *Errores* sube rápido en la pantalla de datos | Unas pocas por hora son normales (ver el protocolo); muchas, mala señal o el HC-06 a otros baudios |

## Pendientes e ideas

Ordenadas por lo que rinden contra lo que cuestan.

- **Alimentarlo de un cargador o del USB del Mac mini.** Hoy cuelga del USB del
  PC: si ese puerto se queda sin corriente con el PC apagado, se apaga el
  teclado entero, incluida la tecla que prende el PC. Con un cargador todo
  sigue igual por Bluetooth. Con el **USB del Mac mini**, además, el servidor
  podría flashearlo a distancia con `arduino-cli`, y como el firmware ya habla
  el protocolo por USB, el cable serviría de respaldo del Bluetooth (al puente
  le faltaría saber abrir un puerto serie).
- **Mover el HC-06 a los pines 8 y 9** (dos cables) y usar `AltSoftSerial`, que
  recibe por timer y no pierde bytes mientras transmite: se acaban las líneas
  descartadas en vez de taparlas. Hoy se pierde ~1 aviso cada 9 pulsaciones.
- Mientras tanto, por software: que el teclado **escuche antes de hablar**
  (no empezar a mandar una tecla si está entrando una línea; espera a lo sumo
  ~20 ms). Tapa el caso típico —soltar la tecla justo cuando llega la
  confirmación— sin tocar el cableado.
- **Cambiar el PIN 1234 del HC-06** (`AT+PIN`, con el módulo sin conexión). El
  riesgo es chico —las acciones se deciden en el servidor y un intruso solo
  podría escribir en la pantalla—, pero cuesta un minuto.
- **Una perilla (encoder EC11)** para brillo y volumen: mucho mejor que dos
  teclas, y libera cuatro. Usa 2 o 3 pines, que el Uno tiene libres.
- **Un LED RGB por tecla (WS2812):** la tecla se ilumina cuando su luz está
  prendida, lo mismo que hoy hace el mapa pero sin mirar la pantalla. Es la
  mejora de uso más grande, a cambio de cablear 16 LEDs.
- **Un ESP32 clásico en lugar del Uno** (no el S3 ni el C3, que no traen
  Bluetooth clásico). Al Uno le quedan ~2,7 KB de flash y ~560 B de RAM libre
  (el snake se comió el resto): no aguanta la perilla y los LEDs juntos. El ESP32 trae el Bluetooth integrado —adiós
  HC-06— y el puente **no cambiaría una línea**, porque el protocolo es el
  mismo. Suma RAM para gráficos de verdad en la OLED y actualización sin cable,
  como el HomeDeck.
- Que el **HomeDeck** también use `labo/estado/sol` para su modo noche: el dato
  ya está en el bus desde el 06-10-2026, falta que el firmware lo lea.
- Cambiar de modo **solo**: p. ej. *Media* al encender el PC y *Casa* al
  apagarlo, con una automatización sobre `select.mk_16_modo` (ver arriba).
