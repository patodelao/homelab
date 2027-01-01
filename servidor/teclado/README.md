# teclado/ — el MK-16, teclas físicas que le hablan al servidor

El MK-16 es un teclado casero de 16 teclas con pantalla, armado sobre un Arduino
Uno. Vive en la pieza, a metros del Mac mini, así que le habla **directo al
servidor**: por un **cable USB** al Mac mini, y por **Bluetooth** si el cable
no está. Sin PC de por medio, sin WiFi, sin nube.

Es lo que le faltaba al escritorio. El HomeDeck es para mirar y ajustar con
calma; el MK-16 es para lo que se hace **sin mirar**: una tecla, una acción, y
la confirmación en la pantalla.

| | |
|---|---|
| Hardware | Arduino Uno, matriz 4×4 con diodos, OLED SSD1306 128×64, Bluetooth **HC-06**, receptor y LED **infrarrojos** |
| Firmware | en `~/repos/teclado-mk16/firmware/mk16_v2` (repo [teclado-mk16](https://github.com/patodelao/teclado-mk16), v2.8.0, en git). La mascota se elige al compilar: amebas o capibara. Se flashea desde el servidor ([`flashear_mk16.sh`](flashear_mk16.sh)) |
| Se conecta a | el Mac mini: por **USB** (`/dev/serial/by-id/usb-1a86_USB2.0-Serial-if00-port0`, el CH340 del Uno) y, sin el cable, por **RFCOMM** (el "puerto serie" del HC-06) |
| Puente | [`teclado_mk16.py`](teclado_mk16.py) → servicio `homelab-teclado` |
| Mapa de teclas | [`teclado.toml`](teclado.toml), se recarga solo |
| Aparece en HA | como el dispositivo **MK-16**: enlace, modo, pulsaciones, un disparador por tecla, y los **dos monitores** (Samsung y Sony), que HA maneja por el infrarrojo del teclado |

**Comandos**, desde cualquier terminal (los síntomas, en [*Si algo no anda*](#si-algo-no-anda)):

| Para | Comando |
|---|---|
| Qué dice el puente | `ssh homelab journalctl -u homelab-teclado -n 20 -o cat` |
| Reiniciar el puente | `ssh homelab sudo systemctl restart homelab-teclado` |
| Cambiar el mapa de teclas | `scp servidor/teclado/teclado.toml homelab:/home/macmini/homelab/` (se recarga solo) |
| ¿Por cable o por Bluetooth? | `ssh homelab ls /dev/serial/by-id/` (con cable aparece el `usb-1a86_...`) |
| Flashear el Arduino | ver *Por qué directo al Mac mini* (`flashear_mk16.sh`) |

## Cómo se usa

Cuatro **modos**: **Casa**, solo con la casa; **Media**, solo con multimedia;
**Pieza**, las luces de la pieza una por una; y **Control**, los dos monitores.
Un **toque a ESC** va de Casa a Media y de vuelta; **ESC + PZA** entra a Pieza
y **ESC + TV** a Control, y desde esos dos un toque a ESC vuelve al modo de
donde se vino. El nombre del modo va en la barra de arriba de la pantalla.

```
      Casa                        Media                       Control
[ESC] [LIV] [PZA] [LED]     [ESC] [ - ] [VL-] [VL+]     [ESC] [ - ] [ - ] [ - ]
[NOC] [PEL] [TRB] [OFF]     [MUT] [ANT] [PLY] [SIG]     [FTE] [ TV] [ V-] [ V+]   Sony
[ L-] [ L+] [ T-] [ T+]     [ - ] [ FS] [SUB] [ - ]     [FTE] [ TV] [ V-] [ V+]   Samsung
[ PC] [BLQ] [APG] [LAM]     [ ^ ] [ < ] [ v ] [ > ]     [ - ] [ - ] [ - ] [ - ]
                                                                     - = libre
      Pieza
[ESC] [ - ] [ - ] [TOD]     TOD: si hay alguna prendida apaga todas; si no, prende todas
[TCH] [LAM] [LED] [ - ]     techo, lámpara y tira: prende / apaga
[MIN] [50%] [MAX] [ - ]     la lámpara a 5, 50 o 100 %
            [ ↑ ]           la cruceta: ↑ ↓ brillo de la lámpara,
      [ ← ] [ ↓ ] [ → ]     ← → brillo de la tira (se repiten al mantener)
```

- **ESC:** un toque cambia de modo. Mantenida muestra el **mapa** mientras se
  sostiene, y a los 3 s los **datos del equipo**.
- **Combinaciones:** ESC + otra tecla mantenidas **medio segundo**, en
  cualquier orden (una barra muestra el avance). Con ESC apretada, la otra
  tecla no hace lo suyo. Hoy están **ESC + TV**: el modo Control, en
  cualquier modo, y en Media **ESC + →**: el snake. Las demás se asignan en
  `[combos]` del `teclado.toml` (o en `[modos.<modo>.combos]`, solo para un
  modo) y, mientras tanto, dicen *Sin combo*.
- **Escenas** (en Casa): **NOC** (Buenas noches), **PEL** (Modo peli) y
  **TRB** (Modo trabajo) piden el script de HA del mismo nombre; qué hace
  cada una con cada luz está en la tabla de arriba de
  [`scripts.yaml`](../homeassistant/scripts.yaml). Necesitan HA.
- **OFF** (en Casa) apaga **todas** las luces de `[luces]`, directo a sus
  puentes, así que anda con HA caído: techo, tira y lámpara.
- **LAM** (en Casa, la esquina) prende y apaga la lámpara de escritorio: la
  ampolleta Bluetooth, siempre en blanco y al 100 % al prenderla (ver
  [`tuya_beacon/`](../tuya_beacon/README.md#la-lámpara-de-escritorio)).
- **PC** (en Casa) prende el PC (la Samsung se prende cuando aparece; ver
  abajo), y el PC entra directo al
  escritorio: igual que el HomeDeck, el puente deja el permiso firmado que el
  guardia de inicio del PC pide para no bloquear la sesión (ver
  [`pc/`](../../pc/README.md#entrar-a-la-sesión-al-encenderlo-desde-el-homedeck)).
  Cuando el PC se apaga, la
  Samsung se apaga sola 2 s después (ver
  [Las pantallas se prenden y se apagan con el PC](#las-pantallas-se-prenden-y-se-apagan-con-el-pc)). La
  Sony no entra en lo automático: no hay cómo saber si está prendida.
- **BLQ** (en Casa) bloquea y desbloquea el PC con el mismo gesto (mantener):
  si la sesión está abierta, la bloquea; si está bloqueada, la abre sin el
  PIN. El desbloqueo va firmado con la clave del permiso de arranque (ver
  [`pc/`](../../pc/README.md#desbloquear-la-sesión)); solo el teclado y el
  HomeDeck pueden pedirlo. El puente sabe el estado por `labo/nodo/pc/bloqueado`.

**Media sigue los dibujos de las teclas físicas**: volumen del PC arriba a la
derecha; silencio, anterior, pausa y siguiente en la segunda fila; la última
fila tiene flechas (↑ ← ↓ →) y manda **flechas de verdad** al PC, que se
repiten al mantenerlas (en YouTube o VLC: adelantar, retroceder, volumen del
reproductor; van a la ventana que tenga el foco). De la fila de Bloq Num, Z, C
y V, que son decoración, quedan pantalla completa (FS, la tecla F) y
subtítulos (SUB, la C de YouTube). En la pantalla las flechas se ven como
`^ < v >`, que es lo que traen sus fuentes.

Media no tiene teclas de la casa: con `heredar = false` en `teclado.toml`, las
que no nombra quedan libres en vez de heredar las de Casa. La tele, que antes
estaba en Media (TV y FTE), pasó entera al modo Control.

Si el orden de las flechas no es ese, se cambia en `teclado.toml` (teclas 12 a
15 de `[modos.Media]`).

### Pieza: una tecla por luz

Las tres luces de la pieza en la segunda fila, cada una prende y apaga la
suya, y **TOD** arriba a la derecha hace de interruptor general. En la tercera
fila, la **lámpara** a un brillo fijo de un toque: **MIN** (5 %), **50%** y
**MAX** (100 %), prendida o no. La última fila es la **cruceta**: ↑ y ↓
suben y bajan la lámpara, ← y → la tira; van por una escala fija, igual
de ida que de vuelta: 100, 90 ... 20, 10, 1 y apagada (en la pantalla, desde el firmware
2.8.1, se dibuja como cruceta: LM+ arriba, LD- LM- LD+ debajo). Todo va
directo a los puentes, así que anda con HA caído.

La **lámpara** prende siempre en **blanco** (con **LAM**, al 100 %; con **↑**, desde 1 %): un
color de escena se mantiene mientras se le sube o baja el brillo, y se pierde
al apagarla. Su enchufe queda siempre prendido. Durante la cuenta del apagado del PC, **↓** pasa a
**CAN**, como en Media.

### Control: los monitores

Dos monitores, uno sobre otro: la **Samsung** abajo y una **Sony** antigua
arriba. Cada uno tiene **cuatro teclas**, en la fila que le corresponde por
altura (la Sony en la segunda, la Samsung en la tercera), y la columna dice
la orden. La primera fila, con sus dibujos TV, VL- y VL+, hace de
encabezado: debajo de cada dibujo está esa orden para los dos monitores.

| | |
|---|---|
| **TV** | el botón power: prende o apaga, como el del control |
| **V-** / **V+** | volumen; se repiten mientras se mantienen |
| **FTE** | la fuente (HDMI, TV, video...) |

La línea de abajo confirma a cuál le habló: *Sony V+*, *Sam FTE*, *Sony ON*.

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

El teclado emite y recibe infrarrojo: está al pie de los dos monitores, así
que hace de control remoto del home-lab, y de **puente infrarrojo de HA**.

```
receptor 38 kHz (VS1838B / TSOP38238)      LED IR 940 nm, por un S9018
  OUT ──> D11                                Vin ──[180 Ω ½ W]──>|── colector
  GND ──> GND                                D12 ──[1 kΩ]── base   emisor ── GND
  VCC ──> 5V
```

El LED va **por un transistor S9018** alimentado desde Vin (~8,7 V con la
fuente del jack): unos 40 mA. Directo del pin, con 220 Ω (17 mA), había que
pegarlo al receptor de la tele.

- **Emitir:** `ir <nombre>` es una acción más de `teclado.toml`, y las teles
  de `[teles]` tienen las suyas (`tele sony subir`). HA también puede emitir
  publicando un nombre de `[ir]` (o un código suelto, `samsung 0707 02`) en
  `labo/nodo/mk16/ir/enviar`.
- **Recibir y aprender:** apuntar un control Samsung, Sony o NEC al teclado y
  apretar un botón. La línea de abajo muestra el código (`S 0007 02`,
  `Y 0001 15`) o su nombre si ya está en `[ir]`, el log del puente lo anota
  (`sony 0001 15`, listo para copiar) y sale por `labo/nodo/mk16/ir/recibido`
  (JSON). Para usarlo, se copia a `[ir]` con un nombre.
- **Samsung, Sony y NEC.** Cada protocolo de IRremote cuesta flash, y esos
  tres cubren los dos monitores y la mayoría de los controles baratos. Sony
  (SIRC) viene en tramas de 12, 15 o 20 bits: en `[ir]` son `sony`, `sony15`
  y `sony20`, y una tele usa la de 12.
- **Por Bluetooth, el puente se calla mientras el teclado emite.** La
  portadora de 38 kHz sale por software, y cada byte que llega por el HC-06
  la corta ~1 ms. El puente manda `R` y no le escribe nada más al teclado
  durante la emisión (~0,15 s por trama). **Por USB no pasa**: el puerto
  serie del Uno es de hardware.

Los códigos de `[ir]` son los estándar de cada marca: Samsung con dirección
`0707` (el teclado la muestra corta, `0007`), y Sony con dirección 1, cada
trama tres veces, como manda el control. Los "solo prender" y "solo apagar"
son **discretos**: no están en el control y muchas teles de cada marca los
entienden. Probados el 13-10-2026: **la Samsung sí, la Sony no** (con el
power sí respondía, así que la señal le llegaba).

**Alcance:** con el S9018 el LED alcanza la Samsung desde el escritorio. La
Sony está más arriba; si no le llega, un segundo LED IR **en serie** con el
primero (misma resistencia, apuntado a la Sony) se reparte los ~35 mA sin
tocar nada más.

### Las pantallas se prenden y se apagan con el PC

**Se prende con el PC**, lo prenda quien lo prenda: el HomeDeck, la tecla PC,
HA o el botón del propio PC. Cuando el agente del PC aparece en el
broker (`labo/nodo/pc/estado` pasa a `online`), el puente le manda a la
Samsung su código de solo prender (`prender_con_pc` en `[teles.samsung]`). Llega
con el escritorio ya cargando. Si el PC vuelve tras un corte de red (y la
Samsung se había apagado por eso), también la vuelve a prender.

**Solo si el switch HDMI está en ella.** Una salida del PC va a un switch de
botón que elige entre la Samsung y la Sony (la del modo cine). El agente del
PC publica qué monitores ve, por el código de su EDID
(`labo/nodo/pc/pantallas`: `SAM0AD2` es la Samsung, `SNY5803` la Sony; el
otro, `GSM5C1A`, es el LG), y ahí aparece la posición del switch aunque la
tele esté apagada. Si al arrancar el PC la Samsung no está entre las
pantallas (`edid` en `[teles.samsung]`), no se prende: el 14-10-2026 el switch
estaba en la Sony, que se prende sola al recibir señal, y se prendía también
la Samsung, sin imagen. Un agente anterior al 2026-10-14 no publica las
pantallas, y entonces se prende como antes.

**Y se mantiene prendida mientras el PC esté en uso.** Si el PC se bloquea y
pasa un rato, Windows corta la imagen y la Samsung se apaga sola, sin que el PC
deje de estar en línea. El agente publica si hay imagen (`labo/nodo/pc/imagen`),
y el puente, con el switch HDMI en la Samsung:

- **al volver la imagen**, la prende siempre, sin mirar la tira (que tras un
  apagado puede seguir con corriente hasta 16 min);
- **con imagen y la tira caída**, la prende (hasta 3 veces) y, si no vuelve,
  insiste cada 5 min. Da por hecho que nadie la apaga a mano con el PC en uso;
- **si el teclado estaba sin enlace**, lo deja pendiente hasta que vuelva.

Necesita el agente del 2027-01-01 o posterior: uno anterior no publica la imagen.

**Se apaga con el PC:**

La Samsung es la pantalla del PC, y era lo único que quedaba prendido al
apagarlo: seguía con "sin señal" hasta que su propio ahorro la apagaba a los
15 minutos. El teclado vive al pie de ella y la apaga **2 segundos después de
que se apaga el PC**, venga el apagado de donde venga (APG, HA, el HomeDeck
o el menú de Windows): todos terminan en el Last Will del agente del
PC, que el puente escucha. Espera esos 2 s y mira de nuevo antes de emitir,
así un agente que se reinicia o un corte de red de un segundo no la apagan.
Vive en el puente y no en HA (`apagar_tras_pc` en `[teles.samsung]`), así anda
con HA caído. Usa su código discreto de apagar, así que acierta aunque el
puente no sepa cómo estaba, y **lo confirma con la tira**: con ese código se
cae unos 30 s después (30, 30 y 32 s en los apagados del 13 y el 14-10-2026).
Si al minuto sigue ahí (el LED apuntaba a la Sony, por ejemplo), vuelve a
emitir, hasta 3 veces.

La Sony no se apaga sola: solo entiende el power, que alterna, y sin saber
cómo está podría prenderla (ver abajo). Necesita el LED apuntado a ella: con
uno solo, hoy hay que elegir a cuál apunta.

El teclado cuelga del USB del Mac mini, que no se apaga nunca. Un reinicio del
PC también apaga la Samsung; se prende con PC o con su tecla TV de Control.

Las **teclas TV** de Control son el botón POWER del control: cada toque emite,
sin preguntar el estado; el que la aprieta está mirando la tele. El estado se
da vuelta igual, para que el apagado automático acierte.

### Las teles con estado

Una tele no avisa si está prendida, y su control solo trae un código de
encendido: el que **alterna**. Mandarlo a ciegas es jugar a la ruleta, y
repetirlo "por si no llegó" la vuelve a prender. Eso importa en lo automático
(el apagado con el PC, HA, la tecla PC), no en las teclas TV.

El puente recuerda **el último hecho** que sabe de cada tele:

- **Lo que pidió él.** Después de apagarla, queda apagada para el puente.
- **Lo que oyó del control remoto.** El receptor del teclado está al pie de
  los monitores: si se aprieta POWER en un control y el teclado lo capta, el
  puente da vuelta el estado de esa tele.
- **Los cambios de la tira LED** (solo la Samsung), que se alimenta de su USB: que
  aparezca prueba que la tele se prendió (segundos después); que se caiga,
  que se apagó. Pero **tras apagarla con el botón del control, la tira sigue
  con corriente de 7 a 16 minutos** (medido el 09-10-2026), así que su nivel
  no sirve: la primera versión le creía a la tira a los 45 s, la daba por
  prendida, y el siguiente "apagar" la prendía. Por eso cuentan sus cambios,
  no su nivel. Con el código **discreto** de apagar, en cambio, se cae en
  ~30 s, y eso sí sirve para confirmar.

Con eso, si el código de prender es el que alterna, `tele samsung encender`
solo emite si está apagada, `apagar` solo si está prendida, y si ya está como
se pidió avisa *Sam ya ON* / *Sam ya OFF*. **Prender y apagar se confirman
con la tira** cuando tiene que cambiar: *Prendiendo* → *Sam ON* cuando
aparece (espera 30 s), *Apagando* → *Sam OFF* cuando se cae (espera 60 s).
Si no cambió, con un código discreto vuelve a emitir, hasta 3 veces, y al
final avisa *Sam ?* (el infrarrojo no llegó: ¿el LED apunta a la tele?). Con
el código que alterna no reintenta: repetirlo desharía el primero. Si en
medio la tele cambia por otro lado (el control remoto, otra orden, el PC que
vuelve a prender), deja de insistir. **Sin saber cómo está**, el apagado tras
el PC no toca una tele cuyo apagar alterna: la prendería.

Con códigos **discretos** el estado deja de importar: apagar una tele apagada
no hace nada, así que se emiten siempre. La Samsung los tiene
(`samsung_prender` y `samsung_apagar`, en `encender` y `apagar`): su prender
y su apagar aciertan siempre, y el estado que sigue el puente es solo para
mostrarlo.

**La Sony queda sin estado.** No tiene tira que diga cómo está y no entiende
los discretos: "prender" con el power, a una Sony ya prendida, la apaga. Así
que el puente no lo intenta: la Sony tiene power, volumen y fuente (las
teclas de Control y sus botones en HA), y nada automático la toca. Es la
regla para cualquier tele sin testigo ni discretos, y `teclado.toml` no deja
escribirle un `encender`, un `apagar` o un `apagar_tras_pc`. Para darle
estado haría falta algo que diga si está prendida, como un enchufe con
medición de consumo.

En el mapa, la tecla TV de la Samsung se ve en video inverso con la tele
prendida. En HA, cada tele tiene sus botones, y la Samsung además un switch
(ver [En Home Assistant](#en-home-assistant)).

## Por qué directo al Mac mini: el cable y el Bluetooth

**Por cable USB, si está.** Desde el 13-10-2026 el teclado está enchufado al
Mac mini, y eso trae tres cosas: el teclado no se apaga con el PC (antes
colgaba de su USB), **se flashea desde el servidor**, y el enlace es mejor
que el Bluetooth. A 115200 por el puerto serie de hardware no se pierden
líneas ni se corta el infrarrojo. Mientras el servidor le habla por USB, el
teclado **calla su Bluetooth**: cada byte que el HC-06 transmite apaga las
interrupciones ~1 ms, y en ese rato el puerto USB perdería lo que llega.

El puente busca el cable al conectar (el CH340 en `/dev/serial/by-id`, o la
ruta de `MK16_USB` en `teclado.env`) y si no está usa el Bluetooth. Si el
cable aparece con el Bluetooth en uso, se pasa a él en menos de 5 s. Abrir el
puerto **reinicia el teclado** (es el DTR del Uno, el mismo truco que usa el
IDE para cargar): por eso el puente espera 2,5 s antes de hablarle, y por eso
reiniciar el servicio muestra la presentación en la pantalla.

**Flashear desde el servidor**, sin tocar el teclado. Se compila en el PC y
se carga con avrdude en el Mac mini; [`flashear_mk16.sh`](flashear_mk16.sh)
para el puente mientras dura:

```bash
arduino-cli compile -b arduino:avr:uno --output-dir build mk16_v2   # en firmware/
scp build/mk16_v2.ino.hex homelab:/tmp/
ssh homelab homelab/flashear_mk16.sh /tmp/mk16_v2.ino.hex
```

**Bluetooth, de respaldo.** El teclado no sale de la pieza y el servidor está en la misma pieza. El HC-06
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
scp servidor/teclado/teclado.toml homelab:/home/macmini/homelab/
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
  `[teclas]`, salvo con `heredar = false` en `[modos.<Nombre>]`, que las deja
  libres (así están Media y Control). Un modo nuevo es una tabla
  `[modos.<Nombre>.teclas.N]` más, y HA lo suma a su selector.
- **Un modo con `0 = "modo volver"` en sus combos es de pasada** (Control):
  ESC vuelve al modo de antes, y no cuenta como el último usado, así el toque
  a ESC sigue yendo de Casa a Media.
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
| `switch.mk_16_samsung` | la Samsung: prender y apagar, con el estado que sabe el puente (la Sony no tiene: ver [Las teles con estado](#las-teles-con-estado)) |
| `button.mk_16_samsung_power` · `_subir_volumen` · `_bajar_volumen` · `_fuente` (y los mismos `button.mk_16_sony_...`) | las cuatro teclas de Control de cada tele |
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

Las teles son entidades como cualquier otra, así que **HA maneja los
monitores por el infrarrojo del teclado** en sus automatizaciones. Las
entidades de las teles solo están disponibles con el teclado enlazado: sin él,
no hay quien emita. Por ejemplo, bajar el volumen de la Sony:

```yaml
- action: button.press
  target:
    entity_id: button.mk_16_sony_bajar_volumen
```

Y **HA puede escribir en la pantalla** del teclado:

```yaml
- action: mqtt.publish
  data:
    topic: labo/nodo/mk16/mostrar
    payload: "Cena lista"     # 10 letras; las tildes se caen solas
```

Dos automatizaciones de [`servidor/homeassistant/`](../homeassistant/README.md) son para
el teclado: `publicar_sol` (el sol al bus, para el contraste) y
`teclado_sin_enlace`, que avisa por `labo/alerta/teclado` si el PC lleva 15
minutos encendido y el teclado sigue sin enlazar. Con el PC apagado no avisa:
viene de cuando el teclado colgaba del USB del PC. Ahora cuelga del Mac mini,
así que esa condición se podría sacar.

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
| `labo/nodo/mk16/tele/<tele>` · `/tele/<tele>/set` | estado de cada tele de `[teles]` (`ON` / `OFF` / `desconocido`, retenido) y la orden: `ON`, `OFF`, `ALTERNAR`, `SUBIR`, `BAJAR` o `FUENTE` |
| `labo/nodo/mk16/ir/recibido` | `{"protocolo", "direccion", "comando", "nombre"}` de lo que llegó al receptor (`protocolo`: `samsung`, `nec`, `sony`, `sony15`, `sony20`) |

Las acciones usan los topics de siempre: `labo/actuador/<luz>/set` directo a
los puentes (igual que el HomeDeck, así las luces andan con HA caído),
`labo/escena/set` para las escenas y `labo/nodo/pc/cmd` para el PC. Ese último
el puente también lo **escucha** (puede, porque tiene credenciales): de ahí saca
de cuánto es la cuenta del apagado, porque el ack del PC no trae el número.

## El protocolo

Texto, una línea por mensaje: por USB a 115200, y por Bluetooth a 9600
baudios (lo que da el HC-06 de fábrica). Es el mismo protocolo por los dos,
así que también se puede probar desde cualquier PC con un monitor serie.

| Teclado → servidor | |
|---|---|
| `I,MK-16,2.7.0,<crc>` | al arrancar |
| `K,<id>,<1\|0>,<etiqueta>` | tecla presionada / soltada (`id` = fila × 4 + columna) |
| `M,<id>` | tecla mantenida 0,6 s (solo las que tienen `mantener` o `repetir`) |
| `F,<id>` | ESC + tecla mantenidas medio segundo: una combinación (la tecla no se mandó como `K`). `F,00` es ESC sola, tocada |
| `X,<S\|N\|Y>,<dirección>,<comando>[,<bits>]` | código infrarrojo recibido, en hex (S = Samsung, N = NEC, Y = Sony, que suma sus bits: 12, 15 o 20) |
| `S,<pulsaciones>,<errores>` | estadísticas, al arrancar y cada minuto |
| `?` | el mapa no coincide: pide que se lo reenvíen |

| Servidor → teclado (cada línea termina en `*<XOR en hex>`) | |
|---|---|
| `H,<HH:MM>,<crc>,<activas>,<duerme>` | latido cada 5 s: hora, crc del mapa, qué teclas tienen su luz encendida y si la casa duerme (tele apagada o de noche: `1`). Un firmware anterior a la v2.6.0 ignora el último campo |
| `L,<id>,<banderas>,<etiqueta>` | una tecla del mapa (bandera 1 = mantener, 2 = repetir) |
| `N,<nombre>` | el modo, para la barra (8 letras) |
| `C,<segundos>,<texto>` | cuenta regresiva; `C,0,` la corta |
| `P,` | "¿estás ahí?": el teclado contesta con `S` (desde la v2.3.0) |
| `R,<S\|N\|Y>,<dirección>,<comando>,<repeticiones>[,<bits>]` | emitir un código infrarrojo (v2.4.0; Sony y sus bits, v2.7.0) |
| `J,<juego>` | abrir un juego: hoy solo `snake` (v2.6.0) |
| `V,L` | se prendió una luz: la mascota se agita (v2.6.0). Solo cambios en vivo, nunca los retenidos del broker |
| `T,<texto>` / `A,<texto>` | aviso breve / alerta |
| `B,<contraste>` | contraste de la pantalla (0–255) |

Cinco decisiones que conviene no deshacer:

- **El checksum no es adorno** (por Bluetooth; por USB casi no hace falta,
  pero está igual). El HC-06 está en `SoftwareSerial`, que apaga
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
   MAC=<MAC del HC-06>      # bluetoothctl la muestra al escanear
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

3. **El cable USB:** avrdude para flashear, el grupo `dialout` para abrir el
   puerto (el servicio corre como `macmini`) y `pyserial-asyncio` en el venv.
   Sin la librería el puente anda igual, solo por Bluetooth:

   ```bash
   sudo apt install avrdude && sudo usermod -aG dialout macmini
   /home/macmini/venv/bin/pip install pyserial-asyncio
   ```

4. **El puente y su servicio:**

   ```bash
   scp servidor/teclado/teclado_mk16.py servidor/teclado/teclado.toml servidor/teclado/flashear_mk16.sh homelab:/home/macmini/homelab/
   scp servidor/systemd/homelab-teclado.service homelab:/tmp/
   ssh homelab "sudo mv /tmp/homelab-teclado.service /etc/systemd/system/ && sudo systemctl daemon-reload && sudo systemctl enable --now homelab-teclado"
   ```

5. Para las teclas multimedia, el **agente del PC** tiene que ser el del
   06-10-2026 o posterior (`pc/pc_agente.py`; ver [`pc/`](../../pc/README.md)).

## Si algo no anda

| Síntoma | Qué mirar |
|---|---|
| El icono de la barra es una cruz y la hora `--:--` | `systemctl status homelab-teclado`; el log dice por qué no enlaza (`sin teclado: Host is down` = apagado o fuera de alcance) |
| El log dice `Permission denied` o `Connection refused` al enlazar | Se perdió el emparejamiento: repetir el paso 1 |
| La pantalla tiene hora pero las teclas no hacen nada, y el log dice `el teclado no contesta` | El servidor le habla al teclado pero no al revés: el cable de **D7 → divisor 1 kΩ / 2 kΩ → RXD del HC-06**. Para confirmarlo, con `homelab-teclado` parado, la prueba `04_hc06_eco` tiene que recibir `OK` al `AT`; si no, es ese cable |
| Las teclas del PC dicen *Sin clave* | Falta `teclado.env` (paso 2) |
| Las teclas del PC dicen *PC no resp* | El agente del PC no contestó en 3 s (ver [`pc/`](../../pc/README.md)) |
| Las teclas multimedia dicen *Ag. viejo* | El agente del PC es anterior al 06-10-2026: actualizarlo |
| Una luz dice *?* | Su puente no confirmó el cambio en 3 s: mirar su servicio (`homelab-tuya`, `homelab-led`) |
| APG no pasa a CAN cuando el apagado sale de otro lado | El puente no ve `labo/nodo/pc/ack` o corre sin credenciales (`teclado.env`) |
| *Errores* sube rápido en la pantalla de datos | Por Bluetooth, unas pocas por hora son normales (ver el protocolo); muchas, mala señal o el HC-06 a otros baudios. Por USB no debería subir |
| Con el cable puesto, el log dice `enlazado por Bluetooth` | `ls /dev/serial/by-id/`: si no está el `usb-1a86_...`, el cable o el puerto; si está, el log dice por qué no abrió (`Permission denied`: falta el grupo `dialout` y reiniciar el servicio). La pantalla de datos dice `Enlace usb` o `bt` |
| Una tecla de Control no hace nada en su tele | Apuntar su control al teclado y comparar el código con el de `[ir]`; si es el mismo, es alcance (la Sony está más arriba: ver Infrarrojo) |

## Pendientes e ideas

Ordenadas por lo que rinden contra lo que cuestan.

- **Más LEDs IR**, para alcanzar las dos teles a la vez: en serie con el que
  está, por el mismo S9018 (que aguanta 50 mA). Con dos, la resistencia de
  180 Ω pasa a 150 Ω; con tres, a 120 Ω. Mejor de ángulo ancho (30° o más).
- **Estado para la Sony**: un enchufe con medición de consumo diría si está
  prendida, y entonces podría entrar en lo automático como la Samsung.
- Las líneas perdidas del Bluetooth (~1 aviso cada 9 pulsaciones) ya no pasan
  con el cable. Si el Bluetooth vuelve a ser el enlace de todos los días:
  **mover el HC-06 a los pines 8 y 9** con `AltSoftSerial`, que recibe por
  timer, o que el teclado **escuche antes de hablar**.
- **Cambiar el PIN 1234 del HC-06** (`AT+PIN`, con el módulo sin conexión). El
  riesgo es chico —las acciones se deciden en el servidor y un intruso solo
  podría escribir en la pantalla—, pero cuesta un minuto.
- **Una perilla (encoder EC11)** para brillo y volumen: mucho mejor que dos
  teclas, y libera cuatro. Usa 2 o 3 pines, que el Uno tiene libres.
- **Un LED RGB por tecla (WS2812):** la tecla se ilumina cuando su luz está
  prendida, lo mismo que hoy hace el mapa pero sin mirar la pantalla. Es la
  mejora de uso más grande, a cambio de cablear 16 LEDs.
- **Un ESP32 clásico en lugar del Uno** (no el S3 ni el C3, que no traen
  Bluetooth clásico). Al Uno le quedan ~2,1 KB de flash y ~535 B de RAM libre
  (el snake y Sony se comieron el resto): no aguanta la perilla y los LEDs juntos. El ESP32 trae el Bluetooth integrado —adiós
  HC-06— y el puente **no cambiaría una línea**, porque el protocolo es el
  mismo. Suma RAM para gráficos de verdad en la OLED y actualización sin cable,
  como el HomeDeck.
- Cambiar de modo **solo**: p. ej. *Media* al encender el PC y *Casa* al
  apagarlo, con una automatización sobre `select.mk_16_modo` (ver arriba).
