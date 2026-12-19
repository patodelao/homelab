# HomeDeck — el control de la casa, de escritorio

Segunda vida del *minitool*: el mismo reloj redondo Waveshare, pero con el
firmware reescrito para lo único que hace falta hoy — **ver y manejar la casa**.
Los sensores de la etapa anterior (refri, velador, cámara) ya no existen, así
que no quedó nada de eso: las herramientas de la casa.

<p align="center">
  <img src="../../docs/img/homedeck-herramientas.png" alt="Pantallas del HomeDeck: Casa, Luces, PC, Rendimiento (un juego a 60 fps y los recursos del PC) y Escenas" width="640">
</p>
<p align="center"><sub>Capturas reales, sacadas del reloj por HTTP (ver <i>Ver y tocar la pantalla desde la computadora</i>).</sub></p>

| | |
|---|---|
| Hardware | Waveshare **ESP32-S3-Touch-LCD-1.28** (redonda 240×240, GC9A01 + touch CST816S + IMU QMI8658) |
| Framework | ESP-IDF **v5.3.2**, LVGL 8 |
| Se conecta a | el **broker MQTT** del [servidor](../../servidor/README.md), `192.168.1.104:1883` |
| Aparece en HA | como el nodo `homedeck` (se publica solo, igual que el servidor) |

## Comandos

Compilar y subir, en el notebook (bash), desde esta carpeta:

```bash
./armar-claves.sh                     # trae main/secrets.h del servidor, sin mostrar claves
. ~/esp/v5.3.2/esp-idf/export.sh      # o el alias get_idf
idf.py build
curl -X POST --data-binary @build/homedeck.bin "http://192.168.1.60/update?key=homedeck-ota"
```

Mirarlo, desde cualquier máquina. En PowerShell, `curl.exe` (no `curl`) y la
URL entre comillas simples, porque `?` y `&` son especiales:

| Para | Comando |
|---|---|
| Versión, red y memoria | `curl.exe -s http://192.168.1.60/` (o abrirlo en el navegador) |
| Una captura de la pantalla | `curl.exe -o pantalla.bmp 'http://192.168.1.60/captura?key=homedeck-ota'` |
| Tocar la pantalla | `curl.exe -X POST 'http://192.168.1.60/toque?key=homedeck-ota&x=120&y=120'` |
| El camino directo con la lámpara | `curl.exe -s http://192.168.1.60/directo` |
| Lo que publica | `ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 2 -t labo/nodo/homedeck/#` |

Si no compila: `idf.py fullclean` cuando `build/` viene de otro equipo, y
`./armar-claves.sh` cuando falta `secrets.h` (ver *Compilar*).

## Las herramientas

| | Qué hace |
|---|---|
| **Casa** | De un vistazo: si hay alguien; las luces, con un punto del color de cada una y cuántas quedaron prendidas (un toque abre Luces); el servidor, en línea y hace cuánto, con tres aros (temperatura, CPU y disco) teñidos con los umbrales del monitor que manda las alertas (tocar uno abre su **Historial** de 24 h, ver abajo); y el broker. Hasta el 28-10-2026 el servidor tenía su propia herramienta, **Servidor**: era una tabla de texto que el círculo recortaba, y repetía la temperatura de Casa. |
| **Luces** | Las cuatro luces (ampolleta, techo, tira LED y lámpara del escritorio) en una grilla de 2×2 que repite el lugar de su arco en el reposo (izquierda = escritorio), teñidas de su color cuando están encendidas y con su estado **real**. Un toque prende o apaga; **mantener apretado** abre el detalle con brillo, temperatura de color (ampolleta) o colores rápidos (tira LED). Mientras la orden no vuelve confirmada la baldosa dice "enviando", y "no llegó" si pasan 3 s sin eco. La lámpara se maneja **aunque no haya router ni broker** (ver *La lámpara sin router*). |
| **PC** | El PC de escritorio con la misma grilla que Luces: arriba la ficha, teñida del color del estado; abajo las acciones. Encendido: **Bloquear/Desbloquear** (la baldosa ancha) y **Apagar** (pide confirmación y elegir cuándo). Apagado: **Encender PC**. Durante la cuenta regresiva: **Cancelar**. Con el PC encendido, tocar la ficha abre **Rendimiento**: el monitor de recursos, con los FPS. Con un juego al frente se abre solo (ver *El modo juego*). |
| **Escenas** | *Buenas noches*, *Modo peli*, *Modo trabajo*: los mismos scripts del panel de HA. |
| **Foco** | Un rato de trabajo y después una pausa, como un pomodoro: se elige cuánto con una rueda y el borde se vacía mientras corre. La mascota se concentra, los avisos esperan y la tira LED acompaña. Ver *El modo foco*. |
| **Ajustes** | Pantalla (brillo, apagado, orientación, modo noche), Movimiento (despertar al mover, con la sensibilidad a prueba en vivo), Conexiones (mapa de enlaces, Wi-Fi) y Sistema (memoria, información, reiniciar). Ver abajo. |
| **WiFi** | Elegir red y cargar la clave. También se llega desde *Ajustes → Conexiones*. |

En reposo aparece la pantalla de inicio: **la mascota** al centro (ver *La
mascota*, abajo), la hora arriba, el anillo de luces en el borde y una línea
con el estado de la casa. **Un toque** vuelve al menú; **mantener apretado
apaga todas las luces**; **pasar el dedo** es una caricia. Los tres gestos se
distinguen por si el dedo se movió: antes, un arrastre abría el menú, y uno lento
apagaba todo, porque LVGL manda el long press aunque el dedo se mueva.

Ese gesto es el de la noche: antes eran cuatro toques —despertar, menú, Luces,
y una por una— para lo que más se hace al final del día. No pide confirmación a
propósito: apagar una luz de más se deshace con un toque, y un diálogo para eso
sería más caro que el error. Va **directo a cada luz por MQTT** y no por la
escena de HA, así que sigue funcionando con Home Assistant caído, que es justo
cuando uno no quiere pelear con el reloj.

La pista *"mantén para apagar"* aparece sólo cuando hay algo encendido: un
gesto escondido no lo usa nadie, pero un cartel permanente es ruido.

## Por qué habla MQTT y no la API de HA

El HomeDeck le habla **directo a los puentes del servidor**, en los mismos
topics que usa Home Assistant:

```
labo/actuador/<luz>/set      <- comandos que manda el HomeDeck
labo/actuador/<luz>/state    -> estado real (retenido)
labo/actuador/<luz>/avail    -> online / offline
labo/nodo/rele/{set,state,status}  <- la lámpara del escritorio (ver abajo)
labo/sensor/macmini/<dato>   -> salud del servidor
labo/estado/presencia        -> la publica HA (hay alguien en casa)
labo/escena/set              <- nombre de escena a ejecutar
```

La lámpara del escritorio es la excepción: no pasa por un puente del servidor
sino por el relé ESP-01S, que es un nodo propio y usa la convención de los
nodos (`labo/nodo/rele/...`, con la disponibilidad en `/status`). Por eso cada
luz declara su topic base completo en `LUCES[]` de `ha_service.c`.

Tres razones concretas:

1. **No hay token de HA en el firmware.** Un token de acceso compilado en un
   equipo que vive sobre el escritorio es una credencial difícil de rotar.
2. **Si HA se cae, las luces siguen respondiendo**: los puentes Tuya y BLE son
   procesos aparte, y el HomeDeck les habla a ellos.
3. **El estado llega solo.** Los topics son retenidos: apenas conecta, el
   broker le manda cómo está todo, sin pedir nada.

Las **escenas** sí son de HA (son `script.*`), así que se piden publicando su
nombre en `labo/escena/set`; la automatización `homedeck_escenas` lo traduce a
`script.turn_on`. Así una escena se cambia en HA sin reflashear el reloj.

## La lámpara sin router: el camino directo (experimental)

> **Experimental, no confiable.** Este camino dio demasiados problemas para
> contar con él: la lámpara se maneja por MQTT. Lo de abajo queda como
> referencia de lo que se intentó.

MQTT depende del router y del Mac mini. Para la lámpara del escritorio hay un
**segundo camino**: el reloj le habla al relé ESP-01S directo por **ESP-NOW**, la
radio del WiFi usada de aparato a aparato ([`rele_directo.c`](main/rele_directo.c)).
Bluetooth no servía: el ESP8266 del relé no tiene, y las luces Tuya solo se
manejan por WiFi, así que esto alcanza solo a la lámpara.

- **Cada orden sale por los dos caminos a la vez.** Dice "encender" o
  "apagar", nunca "cambiar", así que llegar dos veces no hace nada. El
  "enviando" de Luces se cierra con la primera confirmación que llegue.
- **Cada 15 s el reloj le pregunta al relé cómo está.** Si contestó en los
  últimos 40 s, la lámpara cuenta como *alcanzable* (`ha_luz_alcanzable()`) y se
  ve y se toca aunque el broker esté caído. Las demás luces, sin broker, dicen
  "sin señal" como siempre.
- **Firmado:** HMAC con `RELE_DIRECTO_CLAVE` de `secrets.h`, la misma
  `directo_clave` del `secrets.ini` del relé. Sin la clave el camino queda
  cerrado y la lámpara va solo por MQTT. El formato, y por qué una orden grabada
  no se puede repetir, está en
  [`../comun/rele_directo_trama.h`](../comun/rele_directo_trama.h).
- **Sin router:** ESP-NOW necesita que los dos estén en el mismo canal. El reloj
  guarda el canal del router en NVS (`cfg/canal`) y, mientras no está asociado,
  manda en ese canal. El relé, sin red, se queda esperando en el mismo (ver su
  README).
- **La batería:** con el WiFi en modem-sleep el reloj casi nunca escucha. Se
  despierta solo mientras espera una respuesta (unos cientos de ms cada 15 s).

Lo que no salía solo, medido el 28-10-2026, está explicado en el README del relé:
el reloj manda a **6 Mbps** porque el relé, en 11g, no oye 11b; y el relé
contesta **por difusión** porque, de a uno, el ESP-IDF 5 descarta sus tramas.

`GET http://192.168.1.60/directo` cuenta cómo anda: si el relé está vivo, la
**señal** de la última respuesta (`rssi`; −90 dBm ya es el borde), el canal, lo
enviado y lo respondido, la memoria libre y por qué fue el último reinicio.
Con `?reafirmar=1` recorre el camino entero **sin cambiar la luz**: pregunta
cómo está y le manda eso mismo como orden.

Lo que dice si el camino anda es **`sin_respuesta`** (órdenes que no tuvieron
respuesta a tiempo: tiene que estar en 0) y **`rtt_ms`**. **`tx_falla` alto es
normal**: cuenta el acuse de radio (el ACK de 802.11) que el reloj no oyó, no
las tramas perdidas. Al relé le llegan igual (lo dice su `recibidas` en
`labo/sensor/rele/directo`), pero su ACK vuelve tan débil como sus respuestas,
y el reloj no lo alcanza a oír. El 23-11-2026: 1099 `tx_falla`, 0 `sin_respuesta`,
6 ms de `rtt_ms`, la respuesta a −94 dBm. Lo que sí vale la pena mirar es ese
`rssi`: más abajo de −90 dBm, el camino depende de los reenvíos.

## Compilar

Con ESP-IDF 5.3.2 en `~/esp/v5.3.2/esp-idf` (las herramientas quedan en
`~/.espressif`):

```bash
. ~/esp/v5.3.2/esp-idf/export.sh    # o el alias: get_idf
idf.py build
```

Si `build/` viene de otro equipo o de otro Python, `idf.py` se niega y pide
`idf.py fullclean`: es lo esperado, no un error del proyecto.

- **El target va fijo en `sdkconfig.defaults`** (`CONFIG_IDF_TARGET="esp32s3"`).
  Sin eso, un checkout nuevo genera un `sdkconfig` para `esp32` normal y el link
  revienta por IRAM. Es la trampa que mordió en el minitool, ya corregida acá.
- **`main/secrets.h` no va al repo** (está en `.gitignore`). Se saca con
  `./armar-claves.sh`, que trae la copia guardada en el servidor
  (`~/homelab/firmware/homedeck-secrets.h`, 600, dentro del respaldo semanal).
  No muestra ninguna clave. Si edito el archivo a mano, `./armar-claves.sh
  --subir` actualiza la copia. El WiFi que manda es el guardado en NVS; el de
  `secrets.h` es solo para el primer arranque.

  Antes vivía solo en el equipo de desarrollo, y al reinstalar el PC con
  Windows (20-11-2026) se perdió: sin él no hay compilación ni OTA. El script lo
  rearmó con lo que el servidor ya sabía: `fleet` de `teclado.env`, la clave
  del permiso de `permiso-pc.key` y el WiFi de este notebook. `RELE_DIRECTO_CLAVE`
  no tenía copia: se generó una nueva, se puso aquí y en `esp01_relay/secrets.ini`
  (que también se perdió y tiene su copia en `~/homelab/firmware/` del servidor)
  y se flashearon los dos el 23-11-2026. Si se cambia, se cambia en ambos.

## IP fija: `192.168.1.60`

En la red de la casa (el SSID que empieza con el prefijo de `wifi_manager.c`) el reloj **no usa
DHCP**: toma la `.60`, que queda fuera del rango que reparte el router
(.81–.100), así que nadie más la recibe. En cualquier otra red elegida desde la
tool Red sigue por DHCP. Está en `wifi_manager.c` (`STATIC_IP` y compañía, que se
pueden redefinir en `secrets.h`).

El motivo: el 01-10-2026, después de un corte de luz, el DHCP del router dejó de
contestar. El reloj se conectaba al WiFi pero nunca recibía IP, y quedó sin MQTT
ni OTA hasta que se reinició el router.

## Actualizar por WiFi (OTA)

Sin cable: el equipo levanta un servidor HTTP mínimo en el puerto 80.

```bash
curl -X POST --data-binary @build/homedeck.bin "http://192.168.1.60/update?key=homedeck-ota"
```

Probado de punta a punta el 20-09-2026: **1,4 MB en 24 segundos** y el equipo
de vuelta en el broker medio minuto después. (El minitool tenía el vicio de
degradar su WiFi a ~5 KB/s tras horas de uptime y estancar la subida a medio
camino; este, por ahora, no.)

Y `http://<ip>/` muestra una página con la versión, la ranura que está
corriendo, la red, el tiempo encendido, el chip y la memoria (interna y PSRAM
por separado) — útil para confirmar que el firmware nuevo quedó activo sin
abrir el monitor serie.

Tres cosas deliberadas:

- **Arranca con la red, ANTES que MQTT y sin depender de él.** Si el OTA
  estuviera detrás del broker, un firmware que rompa el cliente MQTT dejaría al
  equipo sin forma de actualizarse: habría que ir con el cable justo cuando el
  equipo está peor. El OTA es la salida de emergencia, y una salida de
  emergencia no se cierra con llave.
- **Dos ranuras** (`ota_0`/`ota_1`): el binario nuevo se escribe en la que no
  corre, se valida entero, y recién ahí se cambia el arranque. Una subida
  cortada no rompe nada.
- **Rescate de arranque** (`main.c`): el bootloader no tiene vuelta atrás
  (`APP_ROLLBACK` está apagado, y prenderlo es cambiar el bootloader, que va
  por cable). Así que lo hace la aplicación: cuenta las caídas seguidas
  (pánico o watchdog) en la RAM del RTC, y a la tercera vuelve sola a la otra
  ranura, la de la imagen anterior. Un minuto andando borra la cuenta. No
  cubre una caída antes de `app_main`.

La clave (`homedeck-ota`) está fija en `ota_server.c` y no pretende ser un
secreto criptográfico: solo evita reflashear el equipo equivocado con un curl
distraído. El servidor escucha únicamente en la LAN, la misma frontera que ya
tiene el broker MQTT.

### Ver y tocar la pantalla desde la computadora

Para revisar un diseño sin tener el reloj enfrente, con la misma clave:

```bash
curl -o pantalla.bmp "http://192.168.1.60/captura?key=homedeck-ota"
```

```bash
curl -X POST "http://192.168.1.60/toque?key=homedeck-ota&x=120&y=120"
```

- **`GET /captura`** devuelve un BMP de 240×240 de lo que está en pantalla.
  Sale de una copia de cada envío al panel, guardada en la PSRAM (115 kB). La
  copia no existe hasta la primera captura, y cada captura obliga a redibujar
  todo. La imagen sale **como en el vidrio**: con la interfaz girada 180°, sale
  dada vuelta.
- **`POST /toque`** simula un dedo: `x,y` es un toque de 90 ms; con
  `&x2=..&y2=..&ms=..` es un arrastre en línea recta, que sirve para el scroll
  o, rápido hacia la derecha, para el gesto de volver. Las coordenadas también
  son del vidrio.
- **`POST /abrir?tool=Nombre`** abre una tool por su nombre, como si se la
  hubiera elegido en el menú, y despierta la pantalla si estaba en reposo. Es la
  forma segura de llegar a una pantalla: el anillo del menú cambia de orden, y
  un toque a ciegas puede caer donde no debe. `tool=reposo` muestra la pantalla
  de reposo, la de la mascota.
- **`POST /imu?ax=..&ay=..&az=..&ms=..`** finge la aceleración (en g) durante
  hasta 10 s. Después vuelve sola al sensor. Con esto se prueba lo que reacciona
  al movimiento: la mascota y el despertar al mover. Ojo: la pantalla se apaga a
  los segundos, y una aceleración fingida la despierta como un movimiento de
  verdad. Para probar la mascota, antes `/abrir?tool=reposo`.
- **`POST /mascota?gesto=nombre`** le pone una cara 4 s: `neutra`, `contenta`,
  `feliz`, `sorpresa`, `curiosa`, `mareada`, `sueno`, `dormida`, `preocupada`,
  `perdida` o `alerta`. Así se ve cada una sin esperar a que el servidor
  caliente o se corte la red. Con `&piel=sushi|rana_sushi|completo|apagada` cambia
  de mascota, como en Ajustes, y queda guardado.

> **Un toque simulado es un toque de verdad.** Así se estrenaron Ajustes el
> 28-10-2026, y en el camino un arrastre cayó en *Escenas*, activó *Modo
> trabajo* y prendió tres luces. Otro cayó en la pantalla de reposo justo
> cuando el menú se durmió (20 s sin tocar), y como era largo, fue el "apagar
> todo". Antes de cada toque hay que capturar, y hay que actuar antes de que la
> pantalla cambie sola. Lejos de *Luces*, *Escenas*, *PC* y del reposo.

## Los reinicios: lo que midió la consola serie (25-11-2026)

El reloj se reiniciaba solo, a veces cada pocos minutos: la pantalla se
congelaba, volvía el "Buenos días" y la interfaz arrancaba sin girar (la red de
seguridad de *Girar la interfaz*). El motivo que guarda el chip (`reinicio` en
`GET /directo`) era casi siempre `6` (watchdog de tareas) y alguna vez `5`
(watchdog de interrupciones). Con la consola serie conectada salieron **dos
cosas distintas**.

**1. La tarea de LVGL no dormía (arreglado).** Cada 5 s, `task_wdt` con `CPU 0:
LVGL` y `CPU 1: IDLE1`, y la traza en `lvgl_task → vTaskDelay`. La tarea duerme
lo que falta para su próximo timer, pero `vTaskDelay()` cuenta en ticks, y con
`CONFIG_FREERTOS_HZ=100` un tick son 10 ms: una espera de 1 a 9 ms era
`vTaskDelay(0)`, que no duerme. Con el giro del menú (20 ms), la mascota
(33 ms), el refresco y el touch (30 ms), casi siempre falta menos de 10 ms, así
que LVGL no soltaba la CPU 0. El mínimo de "1 ms" venía del ejemplo
`spi_lcd_touch` de ESP-IDF, que tiene el tick de 1 ms. Ahora la espera se
cuenta en ticks y nunca es 0 ([`lvgl_espera.h`](main/lvgl_espera.h), con su
prueba en `test/`): de 29 avisos en 15 minutos de uso a ninguno.

Esto **no** era lo que reiniciaba el reloj: el aviso del watchdog lo rearma, y
con 2 minutos seguidos de avisos el reloj siguió andando.

**2. El tick de la CPU 0 se descompone (abierto).** Los reinicios son de otro
tipo:

| Motivo | Lo que dice la consola |
|---|---|
| `6` | `rst:0x7 (TG0WDT_SYS_RST)`, sin ningún aviso antes: 15 s de silencio total y la CPU 0, al reiniciarse, dentro de la interrupción del tick (`xTaskIncrementTick`) |
| `5` | `Interrupt wdt timeout on CPU0` con las dos CPUs dormidas en la IDLE (`waiti`): a la CPU 0 no le llegó el tick en 300 ms |

En los cinco `6` con consola, la CPU 0 estaba en el camino del tick al
reiniciarse: tres veces en `xTaskIncrementTick` y dos en `wdt_hal_feed` /
`wdt_hal_write_protect_enable` de la ROM (las nombra el ELF de la ROM, en
`~/.espressif/tools/esp-rom-elfs/`), que es como el gancho del tick alimenta al
watchdog de interrupciones. El manejador (`port_systick.c`) atiende `contador /
período − ya atendidos` ticks de una vez: si una lectura del contador sale
corrida, ese número se vuelve enorme (una resta negativa da 4 mil millones) y la
CPU 0 se queda atendiendo ticks. Como cada tick alimenta al watchdog de
interrupciones, ese no salta; el de tareas no alcanza a avisar, y a los 15 s
resetea por hardware. Si el contador se corre para atrás, el tick deja de llegar
y salta el de interrupciones (el `5`). Nadie escribe ese contador después del
arranque.

Lo que se descartó, con la consola conectada:

- **El firmware**: pasa igual con el anterior (`f07f813`), con el nuevo, sin el
  ping de 15 s del camino directo, y con el centinela de abajo.
- **La radio**: sin el ping, se cayó a los 105 s y a los 47 s.
- **Memoria pisada**: alrededor de `s_handled_systicks` solo hay variables de
  FreeRTOS y newlib.
- **Otra fuente de tick**: en el S3, FreeRTOS solo puede usar el systimer.

Un centinela de prueba en la CPU 1 (una interrupción de gptimer que anotaba en
la RAM del RTC las interrupciones encendidas cuando la CPU 0 dejaba de latir; no
quedó en el repo) no vio nada en esas caídas: durante el bucle de ticks la CPU 0
tiene casi siempre el lock del kernel, y la CPU 1 también queda esperándolo. Lo
único que alcanzó a anotar fue un tropiezo de 250 ms al desenchufar el cable,
con `WIFI_BB` y `SPI2` encendidas.

**Lo que apunta al hardware:** las dos caídas con un error de I2C del touch
(`unexpected nack detected`) lo tuvieron **exactamente 16 s antes del reset**,
o sea, en el instante en que se trabó. Dos periféricos que no tienen nada que
ver (el touch y el systimer) fallando en el mismo momento es una perturbación
eléctrica, no un bug: lo más probable, la alimentación con la batería en mal
estado (o el USB del notebook al límite, cargándola). El 25-11-2026 se cayó 8
veces por hora; otros días, una por día.

**Lo que lo decidió:** se cae **cuando se lo manipula enchufado al USB del
notebook**. Con un cargador de pared de 5 V / 2 A, haciendo lo mismo (tocarlo,
moverlo, recorrer las herramientas), pasó más de 20 minutos sin un reinicio;
en el notebook se caía cada ~4,5 minutos. Lo más probable es ruido de modo
común del cargador del notebook, que llega por la masa del USB: al tocar el
reloj, la mano cierra el camino, y es la misma perturbación que desordena un
touch capacitivo (el NACK del CST816S) y, acá, el systimer. Mientras se lo use
o se lo toque, va en un cargador de pared, no en el USB del notebook ni del PC.

## Memoria: 2 MB de PSRAM

El chip es un **ESP32-S3R2**: trae 2 MB de PSRAM adentro (eFuse `PSRAM_CAP`,
proveedor AP 3,3 V). Nadie la había prendido hasta el 28-10-2026; está en
`sdkconfig.defaults`, con el porqué de cada opción.

| | Sin PSRAM | Con PSRAM |
|---|---|---|
| RAM interna libre | 128 kB (mínimo 106–115) | 122 kB (mínimo 116) |
| PSRAM libre | — | 1980 de 2048 kB |

- **`malloc()` manda lo grande a la PSRAM** (más de 16 KB), y los buffers del
  WiFi y de lwIP también. Por eso el mínimo de la interna mejoró: una subida
  OTA ya no la muerde.
- **La interna es la que se acaba primero**: los objetos y el pool de LVGL
  (64 KB), los buffers de DMA de la pantalla y las pilas viven ahí. Lo grande
  nuevo —el lienzo de un juego, Bluetooth— se pide a la PSRAM.
- **La trampa:** con `SPIRAM_USE_MALLOC`, ESP-IDF obliga a que los buffers de
  TX del WiFi sean estáticos, en RAM interna y para siempre. Con los 16 de
  fábrica la interna libre bajó de 128 a 108 kB; quedaron en 8.
- **Si la PSRAM no arranca**, el reloj sigue con la interna como antes
  (`SPIRAM_IGNORE_NOTFOUND`).
- **No le hace nada al camino directo.** Se probó una imagen igual sin PSRAM, y
  ESP-NOW se comportó igual (28-10-2026).

`esp_chip_info()` no sirve para saber si hay PSRAM: en el S3 nunca marca
`CHIP_FEATURE_EMB_PSRAM`. La página de estado lee el eFuse.

## Encender el PC

Con el PC apagado, la herramienta **PC** muestra *Encender PC* (verde) donde
normalmente van el candado y *Apagar*. No pide confirmación: prender por error
no le cuesta nada a nadie.

El reloj no manda el paquete mágico: le pide a HA `encender_pc` por
`labo/escena/set`, y HA cuenta lo que pasa en `labo/nodo/pc/wol`. La tarjeta
muestra *pidiendo a HA...*, *encendiendo... 42 s* y, al final, el aviso **PC
encendido**, **HA no contestó** (no llegó el `enviado` en 3 s) o **El PC no
avisó** (pasaron 3 min sin que apareciera el agente; lo más común es que esté en
la pantalla de login, ver [`pc/README.md`](../../pc/README.md#encenderlo-wake-on-lan-desde-home-assistant)).
Si el encendido lo pidió el panel de HA, el reloj lo muestra igual.

Antes de pedir el encendido, el reloj deja en `labo/nodo/pc/permiso` un
**permiso firmado** (HMAC-SHA256 con `PC_PERMISO_KEY` de `secrets.h`) para que
el PC entre a la sesión sin pedir el PIN. Sin esa clave, o sin hora por SNTP,
avisa *"Sin permiso: pedirá PIN"* y prende igual. Ver
[`pc/README.md`](../../pc/README.md#entrar-a-la-sesión-al-encenderlo-desde-el-homedeck).

## Bloquear y desbloquear el PC

Con el PC encendido, la baldosa ancha de **PC** es el candado: un toque bloquea
la sesión o, si ya está bloqueada (la baldosa se tiñe de ámbar y dice
*Desbloquear*), la abre sin el PIN. Es lo mismo que la tecla BLQ del teclado.

- **Bloquear** es una orden más por `labo/nodo/pc/cmd` (`bloquear`).
- **Desbloquear** va firmado a `labo/nodo/pc/desbloquear`: el mismo HMAC con
  `PC_PERMISO_KEY` que el permiso de entrada, sobre `pc:desbloquear:<epoch>`.
  El agente lo valida y dispara la tarea SYSTEM que reconecta la sesión a la
  consola ([`pc/desbloquear.cmd`](../../pc/desbloquear.cmd)).

El desbloqueo no tiene ack, así que el reloj no espera ninguno: los dos casos
esperan a que `labo/nodo/pc/bloqueado` cambie. Mientras, la baldosa dice
*enviando*; si no cambia en 8 s (bloquear) o 20 s (desbloquear, porque la tarea
espera 8 s entre desconectar y reconectar), dice *no llegó* y avisa **No se
bloqueó** / **No se desbloqueó**. Si desbloquear no llega, mirar
`desbloqueo.log` en `C:\ProgramData\HomeLab` y el log del agente: rechaza los
pedidos de más de 30 s, así que un reloj sin hora no puede abrir.

## Rendimiento: el monitor del PC

Con el PC encendido, la ficha de **PC** lleva una flecha: un toque abre
**Rendimiento**, el monitor de recursos del PC de escritorio. Muestra lo del
Administrador de tareas más los FPS, y deslizar a la derecha vuelve a PC. No
sale en la ruleta.

Son dos páginas, una debajo de la otra (se pasa deslizando hacia arriba):

| | Qué muestra |
|---|---|
| **1** | Los **FPS** en grande, con la app que los da. Debajo, **CPU** (uso y GHz) y **GPU** (uso y temperatura), cada una con su arco en el borde: la CPU a la izquierda y la GPU a la derecha. Al pie, lo jugado hoy y en la semana (ver *Las horas de juego*). |
| **2** | El nombre de la GPU, **Memoria**, **Video** (la memoria de la GPU) y **Disco** (tiempo activo, el del disco más ocupado) con barras, **Red** (bajada y subida, en bits como el Administrador de tareas), los procesos y cuánto lleva encendido. |

Cada recurso lleva el color que tiene en el Administrador de tareas: CPU azul,
memoria morada, disco verde y red naranja. Los FPS se tiñen de ámbar bajo 50 y
de rojo bajo 30, y la temperatura de la GPU desde 75 y 85 °C.

**Lo mide el agente del PC**, [`pc/pc_agente.py`](../../pc/README.md#el-monitor-de-recursos),
y solo mientras alguien mira: con la pantalla abierta, el reloj publica
`labo/nodo/pc/monitor/ver` cada 5 s, y el agente manda `labo/nodo/pc/monitor`
(un JSON) una vez por segundo hasta 12 s después del último aviso. Sin nadie
mirando, el PC no mide nada. Mientras está abierta, la pantalla del reloj no se
apaga: es para mirarla jugando.

**Los FPS los cuenta RTSS** (RivaTuner Statistics Server, el que viene con MSI
Afterburner): Windows no los expone, y RTSS los deja en memoria compartida. Con
RTSS cerrado la página dice *abre RTSS*; con RTSS abierto pero sin un juego al
frente, *sin juego al frente*. Se cuentan los de la ventana que está al frente.

Lo que no se pudo medir sale como `--`, nunca como un cero. Si no llega nada, la
línea de arriba dice por qué: *PC apagado*, *midiendo...* (los primeros 6 s) o
*el agente no mide*. Lo último quiere decir que el agente del PC es anterior al
28-10-2026 y hay que actualizarlo (ver [`pc/README.md`](../../pc/README.md#después-de-un-git-pull)).

Para probar la pantalla sin el PC se puede publicar un JSON a mano, una vez por
segundo, por ejemplo desde el servidor:

```bash
ssh homelab 'for i in $(seq 30); do mosquitto_pub -h 127.0.0.1 -t labo/nodo/pc/monitor -m "{\"cpu\":37,\"gpu\":97,\"gpu_temp\":68,\"fps\":144,\"app\":\"Juego\",\"rtss\":true}"; sleep 1; done'
```

## Historial: las 24 h del servidor

Tocar un aro de Casa abre **Historial** en ese dato, y deslizar arriba o abajo
pasa a los otros dos (temperatura, CPU, disco); a la derecha vuelve a Casa. Cada
página tiene el valor de ahora (el mismo del aro), la curva del último día con
una cruz en las 12 h, y el mínimo y el máximo. Tres puntos en el borde derecho
dicen en qué página se está ([`tool_historial.c`](main/tools/tool_historial.c)).

- **Los datos los arma el servidor**, no el reloj: `pi_monitor.py` lee los CSV
  del logger (cada lectura, cada 30 s) y publica retenido cada 10 min en
  `labo/historial/macmini/<temp|cpu|disco>` un JSON con 144 tramos de 10 min.
  Así el historial sobrevive a los reinicios de los dos, y aparece completo
  apenas se abre. Pesa ~500 bytes, por debajo del KB que el cliente MQTT del
  reloj arma de una vez.
- **Cada tramo es el promedio** de sus lecturas; el **mínimo y el máximo** de
  abajo son de las lecturas, para que un pico no se pierda en el promedio.
- **La curva va del color del peor momento del día**, con los mismos umbrales
  que los aros y que las alertas: verde si todo el día anduvo bien.
- **El eje se encuadra solo** en lo que hubo, con al menos 10 unidades: un disco
  que no se movió del 1 % se ve plano, y no como un serrucho de ruido. Los %
  no bajan de 0.
- Los aros siguen sin ser tocables: un `lv_arc` tocable cambia de valor al
  arrastrarlo. Lo que se toca es una zona debajo de cada uno, que se ilumina al
  apretarla.

## El modo juego

Cuando el PC tiene un juego al frente, el HomeDeck se vuelve su monitor
([`modo_juego.c`](main/modo_juego.c)):

- **Abre Rendimiento solo**, si estaba en reposo, en el menú o con la pantalla
  apagada. Si estabas usando otra herramienta, no te la quita.
- **Guarda para después los avisos que no son críticos**: van al historial, como
  en el modo noche. Es una marca aparte del silencio manual
  (`ui_notify_set_juego`), para no tocar el botón que maneja el usuario.
- **Al terminar el juego vuelve al reposo**, pero solo si Rendimiento lo abrió
  el modo juego y sigue abierto. Cerrarlo de verdad importa: abierto mantiene la
  pantalla encendida y le sigue pidiendo datos al PC.

El juego lo publica el agente del PC en `labo/nodo/pc/juego`, ya con el margen
puesto (empieza tras 6 s al frente, termina tras 20 s sin juego: un Alt-Tab no
abre ni cierra nada). La tira LED la maneja HA con el mismo dato. Ver
[`pc/README.md`](../../pc/README.md#el-modo-juego).

## Un apagado que no salió del reloj

Si el apagado del PC lo pide HA (el botón del panel, una automatización), el
HomeDeck igual muestra la cuenta, con el anillo y **Cancelar**
([`aviso_apagado.c`](main/aviso_apagado.c), desde el 22-11-2026). Antes la
cuenta solo se veía si la orden había salido del propio reloj.

- **Abre la pantalla PC sola** si el reloj estaba en reposo, en el menú, con la
  pantalla apagada o en **Rendimiento**. Rendimiento es lo que deja abierto el
  modo juego, y un apagado en medio de un juego es justo cuando más importa
  poder cancelarlo. El gesto de volver lleva de nuevo a Rendimiento.
- **En cualquier otra herramienta no te quita la pantalla**: manda un aviso
  crítico ("Se apaga en 20 s"), que pasa aunque haya juego o foco.
- **Al terminar** (cancelado, o PC apagado) la deja 6 s para ver cómo terminó y
  vuelve a donde estaba, solo si la abrió este aviso y sigue abierta.

La cuenta sale de `labo/nodo/pc/apagado`, que el agente publica retenido como
`<epoch en que se apaga>:<gracia>`. Sirve para tres cosas que el ack
`apagar:ok` no podía dar: la gracia **real** (un `apagar:600` de HA se dibujaba
como 20 s), la cuenta para quien no estaba escuchando cuando se pidió, y la
cuenta después de que el reloj se reinicia a la mitad. Como el reloj arranca
con la hora guardada en NVS hasta que llega SNTP, lo que falta se recorta a la
gracia: en el peor caso la cuenta empieza llena, nunca más larga de lo que pidió
el PC. Con un agente anterior al 2026-11-22 el topic no llega, y queda lo de
antes: el ack, con 20 s.

## Buenos días: el clima al despertar

La primera vez cada día que la pantalla despierta entre las **5 y las 12**, el
HomeDeck avisa el clima: *"Nublado, 12°. Máx 19°. Lluvia 15:00"*
([`buenos_dias.c`](main/buenos_dias.c), el texto en
[`ha_texto.c`](main/ha_texto.c)). Es lo que se mira al llegar al escritorio
antes de salir: si hace falta chaqueta o paraguas.

- **La franja**: antes de las 5 es una visita nocturna, no el comienzo del día;
  después de las 12 el "buenos días" llega tarde y el clima de la mañana ya se
  vio.
- **Un aviso por día**, guardado solo en RAM: si el reloj se reinicia en la
  mañana, vuelve a avisar, y no importa. Arrancar con la pantalla encendida
  cuenta como despertar.
- **El despertar queda pendiente mientras la pantalla siga encendida**: si el
  clima o la hora (SNTP) llegan un momento después de encenderla, el aviso sale
  igual. Al dormirse se descarta.
- **Solo con un dato fresco**: de menos de 3 h. HA lo republica cada hora, así
  que tres sin llegar quieren decir que HA no está publicando, y un clima de
  ayer es peor que ninguno. Sin hora de verdad (antes de SNTP y sin la guardada
  en NVS) no hay franja ni día, y no avisa.
- Es un aviso informativo: con el modo noche, un juego o un rato de foco va solo
  al historial, como cualquier otro.

Lo publica HA, retenido, en `labo/estado/clima`:

```json
{"t": 12.3, "max": 19, "min": 8, "cond": "cloudy", "lluvia": "15:00", "ts": 1795412345}
```

`cond` es la condición de HA en inglés y el reloj la traduce a una palabra
(*Soleado*, *Despejado*, *Nuboso*, *Nublado*, *Lluvia*, *Aguacero*...); una que
no conoce se omite. `lluvia` es la primera hora con lluvia de las próximas 12 h,
o `""`. `t`, `cond` y `ts` son obligatorios; sin `max` el aviso no lo nombra. Un
payload roto se ignora y queda el anterior; el retenido vacío lo borra.

## Las horas de juego

Al pie de la primera página de **Rendimiento**, en gris: *"Hoy 2 h 15 • sem.
9 h"*. Lo de hoy va en horas y minutos (*45 min*, *2 h*, *2 h 05*); la semana,
desde el lunes, en horas redondeadas (*40 min* si no llega a una). Sin dato, la
línea no está.

- **Lo cuenta HA**, no el reloj ni el PC: con el mismo `labo/nodo/pc/juego` del
  modo juego, y lo publica retenido en `labo/estado/juego` cuando cambia:
  `{"hoy_min": 135, "semana_min": 540}`. Así sobrevive a los reinicios de los
  tres, y se ve aunque el PC esté apagado.
- **Va en `montserrat_14` y con "sem."**: es la única franja libre de la página,
  entre los pies de CPU y GPU y la flecha, y ahí el círculo mide ~180 px. El
  caso más largo (*Hoy 45 min • sem. 50 min*) entra justo; con "semana" o en
  `UI_FONT_TEXT` no. El `•` está en las montserrat de LVGL y no en
  `UI_FONT_TEXT`.
- Un payload sin los dos números, con negativos o roto se ignora; el mismo
  valor repetido no repinta.

## El modo foco

La tool **Foco** es un temporizador de trabajo con pausa, como un pomodoro
([`tool_foco.c`](main/tools/tool_foco.c)). La cuenta la lleva
[`foco.c`](main/foco.c), no la pantalla: corre aunque se cierre la tool, se
vaya a otra o se apague la pantalla.

- **Se elige cuánto con una rueda**, como la del apagado del PC: 10, 15, 20,
  25, 30, 45, 50, 60 o 90 min, 25 por defecto. Debajo dice la pausa que toca:
  5 min hasta 30 de trabajo, 10 si fue más.
- **Mientras corre**, el borde se vacía como un reloj de arena (azul trabajando,
  verde en la pausa) y al centro va lo que falta. *Terminar* lo corta.
- **La mascota se concentra** (ojos entornados mirando hacia abajo, como a un
  cuaderno) y en la pausa está contenta. El reposo dice cuánto falta en la
  línea de abajo: *foco 18 min*, *pausa 3 min*.
- **Los avisos que no son críticos esperan**: van al historial, como en el modo
  noche, y el aviso del fin dice cuántos hubo ("Pausa de 5 min. 2 avisos
  esperaron"). Los críticos pasan igual.
- **Al terminar el trabajo, la mascota festeja** y empieza sola la pausa. Al
  terminar la pausa, un aviso, y listo.
- **La tira LED acompaña**: el reloj publica retenido `labo/estado/foco`
  (`trabajo`, `pausa` o `nada`) y HA la pone azul, verde, y al final como
  estaba (automatización `foco_tira`, con `scene.create`).

Si el reloj se reinicia a mitad de un rato, el foco se pierde y publica `nada`:
la tira no queda de un color para siempre. La rueda va en la pantalla de la
tool y no en una capa aparte, como la del apagado, así que no pasa sus gestos a
la pantalla: arrastrarla hacia la derecha era el gesto de volver.

## El temporizador de apagado

Tocar *Apagar PC* ya no abre un cartel de sí/no: abre un **dial**. Se arrastra
el arco para elegir cuánto falta —desde los 20 segundos de siempre hasta una
hora— y recién ahí aparece *Apagar*.

Son **escalones y no un continuo** a propósito: nadie quiere elegir 37
segundos. Arrastrando entre paradas útiles (20 s, 30 s, 45 s, 1, 2, 5, 10, 15,
30, 45 min, 1 h) el control se siente igual de suave pero siempre aterriza en
un número que se puede decir en voz alta.

De paso, la confirmación mejoró sin proponérselo: para llegar al botón rojo hay
que haber pasado por elegir *cuándo*, que frena mejor que un sí/no.

Mientras corre la cuenta, el **borde de la pantalla se vacía** como un reloj de
arena. En una pantalla redonda es la forma natural de mostrar un tiempo que se
acaba: se entiende de reojo, sin leer el número, que es justo lo que uno hace
cuando se arrepintió y busca *Cancelar*.

### Quién lleva la cuenta

**Windows, no el reloj.** El tiempo viaja dentro de la orden (`apagar:600`) y
lo recibe `shutdown /s /t 600`. Eso significa que la cuenta sobrevive a que el
HomeDeck se reinicie, se quede sin WiFi o se apague — y que `cancelar` la
aborta en cualquier momento, sea dentro de 20 segundos o dentro de una hora.

### Compatibilidad

Con la gracia de siempre el reloj manda **`apagar` a secas**, sin el número. No
es cosmética: un agente viejo, que no entienda el formato con dos puntos,
contestaría `desconocido` y el botón no haría nada. Así el caso de todos los
días funciona contra cualquier versión del agente, y sólo los tiempos a medida
piden uno actualizado (`pc/pc_agente.py` desde el 30-09-2026).

## Ajustes: lo que ya sabía hacer y no se podía tocar

Hasta el 21-09-2026 esta tool era un slider de brillo y cuatro líneas de
diagnóstico. Mientras tanto `ui_power` **ya sabía** apagar la pantalla por
inactividad, despertar al mover con tres sensibilidades y respetar una franja
de modo noche. Todo eso existía, funcionaba y no tenía ninguna forma de
tocarse.

La interfaz está portada de la tool *Config* del minitool, que ya estaba
pensada para una pantalla redonda:

- **Lista curvada**: cada fila se corre siguiendo el borde y se atenúa al
  alejarse del centro. Una lista recta en una pantalla redonda desperdicia las
  esquinas y se corta fea.
- **Snap al centro**: el scroll siempre deja una fila centrada, la que está en
  foco.
- Los booleanos son **switches**, no texto que dice sí o no.
- Lo que tiene varias opciones abre una **subpágina con check** en la elegida,
  en vez de ciclar a ciegas con cada toque. El brillo abre un **arco a pantalla
  completa**, que es el control natural de un display redondo.

Desde el 28-10-2026 son cuatro secciones, una por cada cosa que tiene el
reloj. Lo que se mira en vivo se dibuja con anillos, como el resto del reloj:

| Sección | Filas |
|---|---|
| *Pantalla* | Brillo (arco), Apagar, Orientación (giroscopio, abajo), **Modo noche**: el switch y la franja en una sola página, con dos rodillos de horas que dan la vuelta, como la franja, que puede cruzar la medianoche. Antes eran dos listas de 24 filas. |
| *Movimiento* | Al mover (switch) y **Sensibilidad, probándola**: el detector de `ui_power` corre en vivo, con la misma cuenta que despierta la pantalla apagada (`ui_power_mov_nivel`), y un anillo marca el movimiento contra el umbral de la sensibilidad elegida. El umbral es la raya de arriba. Se golpea el escritorio, se ve si alcanza, y se cambia ahí mismo. |
| *Conexiones* | **Estado**, un mapa: el reloj y la lámpara a los lados del router, el servidor (broker) arriba, y abajo el camino directo por ESP-NOW, que rodea al router. Cada enlace sale verde, rojo, ámbar (conectando) o gris (no se sabe, porque está detrás de un corte). Al tocar un nodo se ve su detalle (IP, dBm en palabras, broker, dBm del directo). Después vienen Wi-Fi (con el SSID) y Redes. |
| *Sistema* | **Memoria**, en tres anillos: RAM interna, PSRAM y firmware contra su ranura. Cada uno se llena con lo usado, el centro dice lo que queda, y al tocarlo pasa al siguiente. Después **Información** (versión, ranura, encendido, por qué arrancó, IP, chip, ESP-IDF) y *Reiniciar*, con confirmación: en una lista que se recorre con el dedo, un toque de más no puede costar un reinicio. |

**El modo noche y el sol** (desde el 22-11-2026). El reloj lee
`labo/estado/sol`, que HA publica retenido (automatización `publicar_sol`), y
separa dos noches que antes eran una sola franja:

| | Lo manda | Por qué |
|---|---|---|
| Silenciar avisos | la franja de Ajustes | es la hora de **dormir**: en junio oscurece a las 17:45 y la casa sigue despierta |
| Despertar la pantalla atenuada | la franja **o** el sol abajo | lo que encandila es la pieza a oscuras, no la hora |
| La mascota con sueño | 23 a 7, **o** sol abajo con todo apagado | oscureció y no hay luz: le da sueño; con una luz prendida sigue contenta |

Las dos primeras solo con el modo noche activado. Sin el dato del sol (HA caído
o recién arrancado) todo vuelve a la hora, como antes.

Los valores de la lista se refrescan cada segundo, pero solo se redibuja lo que
cambió (`label_poner`, `color_poner`). Las subpáginas que se mueven solas
(orientación, sensibilidad, mapa, memoria) llevan su timer en `page_vivir`.
`page_close` lo suelta junto con la página. Las que se miran sin tocar, como
mover o girar el reloj, además impiden que la pantalla se apague.

> **Un bug que venía de antes:** el slider de brillo llamaba a
> `bsp_backlight_set()` directo, saltándose a `ui_power`, que es quien guarda el
> valor y quien lo repone al despertar la pantalla. El brillo elegido se perdía
> en el siguiente apagado. Ahora pasa por `ui_power_set_brightness()`.

La tool **Wi-Fi sigue saliendo en el menú principal** además de estar en
*Ajustes → Conexiones*. Que esté en los dos lados es a propósito: es la única vía de
cambiar de red sin reflashear, y una vía de recuperación no se esconde un nivel
más adentro para que el menú quede prolijo.

## Girar la interfaz: *Ajustes → Orientación*

El reloj se puede apoyar de cualquier lado (según dónde quede el enchufe,
conviene que el cable salga por otro costado), así que la interfaz entera se
gira de a 90°: 0, 90, 180 o 270, en sentido horario. Queda guardado en NVS.

Se elige con un **giroscopio**: un anillo con las marcas 0°, 90°, 180° y 270° y
una burbuja que apunta siempre hacia arriba. Se gira el reloj, la burbuja se
queda arriba como la aguja de una brújula, y la marca que le queda debajo es el
giro que necesita la interfaz; **Fijar** aplica la más cercana. Las marcas
también se pueden tocar.

- **Giroscopio y no gravedad**, porque el reloj vive acostado: acostado, la
  gravedad cae derecho a través de la pantalla y no dice hacia qué lado mira.
  Se integra la velocidad de giro alrededor del eje de la pantalla, que sirve
  parado o acostado, partiendo del giro que ya tiene la interfaz. Al abrir se
  mide el sesgo del sensor (~0,3 s quieto).
- **El signo del eje Z** salió de medir: acostado boca arriba el acelerómetro
  marca `az = -1 g`, o sea que Z apunta hacia adentro de la pantalla y `gz > 0`
  es un giro horario visto de frente. `GET http://192.168.1.60/imu` devuelve la
  aceleración cruda en g, para revisarlo sin monitor serie.
- **Por software** (`sw_rotate` de LVGL) y no con el MADCTL del GC9A01: LVGL
  gira con la misma cuenta lo que dibuja y lo que lee del touch, así que un
  toque siempre cae donde se ve el botón. Sin giro no cuesta nada; a 90/270 cada
  franja se rota y se manda en serie.
- **Red de seguridad:** el giro guardado se aplica en cada arranque, así que si
  el arranque anterior terminó en pánico o watchdog, este sale derecho (sin
  borrar lo guardado). Si dibujar girado colgara el reloj, no quedaría en un
  bucle de reinicios sin forma de llegar a Ajustes.

## La mascota

La pantalla de reposo tiene una mascota (`mascota.c`), y hay tres para elegir
en *Ajustes → Pantalla → Mascota*, todas kawaii y con contorno grueso:

<p align="center">
  <img src="../../docs/img/homedeck-mascotas.png" alt="Las tres mascotas en la pantalla de reposo: sushi, rana sushi y completo" width="560">
</p>

| Mascota | |
|---|---|
| **Sushi** | un nigiri de salmón, con vetas de grasa y una tira de nori que lo cruza como un cinturón; la cara va en el arroz |
| **Rana sushi** | una rana echada sobre el nigiri, abrazándolo con los bracitos; la tira de nori pasa por debajo de ella |
| **Completo** | un completo italiano visto de lado, como uno de verdad: el pan dorado con la cara, la palta molida y grumosa que se desborda sobre el pan, un cordón grueso de mayo a lo largo, el ketchup en zigzag encima, el tomate en trocitos asomando entre el pan y la palta, y la vienesa en las puntas. Contorno café rojizo |

También se puede elegir *Apagada*, y el reposo vuelve a la hora grande de
antes. El selector muestra la mascota de verdad, viva (parpadea y reacciona),
con flechas a los costados: lo que se ve es lo que queda, sin botón de "elegir".

**Cuerpo en imagen, cara dibujada.** Cada mascota es un *cuerpo*, una imagen
dentro del firmware, más dónde va la cara y de qué tamaño (`PIELES` en
`mascota.c`). La cara no está en la imagen: la dibuja `mascota.c` encima con
objetos de LVGL. Por eso las tres tienen todos los gestos sin dibujar cada uno.
Lo que cambia por mascota: la posición de ojos, boca y mejillas, la escala (la
rana sushi tiene la cara a 55 %), si los ojos llevan brillo (el sushi y el
completo sí; la rana son puntos lisos, como en el dibujo que sirvió de
referencia), el color de las mejillas y cuánto se corren los ojos al mirar.

**De dónde salen los cuerpos:**

1. Se dibujan en `arte/<nombre>.svg`, de 200 × 136, que es la caja de la
   mascota. El contorno se hace con cada forma dos veces: primero agrandada en
   el color del borde y después su relleno. Así, donde se juntan las
   protuberancias de la rana con la cabeza, el borde queda continuo. Una forma
   suelta, como la palta del completo, puede llevar `stroke` directamente.
2. `python arte/a_lvgl.py` (con el Python de Inkscape, que trae Pillow) los
   pasa a PNG con Inkscape (en `arte/png/`) y de ahí a
   `main/mascotas/cuerpo_<nombre>.c`. Cada uno es un `lv_img_dsc_t` RGB565 con
   opacidad y los bytes cambiados, como espera LVGL con `LV_COLOR_16_SWAP`; el
   `.c` lo verifica al compilar.
3. Una mascota nueva es un SVG, una fila en `PIELES` y su `.c` en
   `CMakeLists.txt`.

Cada cuerpo pesa 80 kB en flash: los tres sumaron 245 kB, y el firmware quedó
en 1,72 MB de una ranura de 3 MB. Se pensó en guardarlos en el servidor y
bajarlos al elegir, y se descartó: con tres mascotas, dentro del firmware es más
simple y no depende de nada.

Historia: el 28-10-2026 la mascota fue primero una cara de ojos grandes,
después un nigiri dibujado con formas de LVGL, y al final tres con imágenes,
que permiten el contorno del estilo kawaii. La tercera fue una rana sola, después
un capibara y al final el completo. El primer completo, un hot dog genérico con
el tomate en cubitos, no se parecía a uno italiano. El segundo copió un dibujo
(palta lisa en domo, mayo ondulada). El tercero, el que quedó, salió de la foto
de un completo real: palta molida desbordada, mayo en cordón y ketchup. Al
principio el tomate salía por las puntas, sobre la vienesa, y se veía feo; ahora
va dentro del pan, como una capa bajo la palta.

Tiene un **ánimo**, que sale de la casa y de la hora y se recalcula cada
segundo:

| Ánimo | Cuándo |
|---|---|
| perdida (`?`, cejas, boca triste) | sin Wi-Fi o sin broker |
| preocupada (cejas, sudor) | el servidor a 70 °C o más, el mismo umbral del monitor |
| concentrada (ojos entornados mirando abajo, boca recta) | un rato de trabajo del modo foco; en su pausa, contenta. Manda sobre la hora: trabajando de noche no tiene sueño |
| dormida (ojos `u u`, `z z Z`) | modo noche/silencio, o de 23 a 7 con todo apagado |
| con sueño (ojos entrecerrados) | de 23 a 7 con algo prendido, **con el sol abajo y todo apagado**, o si no hay nadie en casa |
| contenta (sonrisa grande) | hay luces prendidas |
| neutra | lo demás |

Encima del ánimo van las **reacciones**, que duran unos segundos:

| Pasa | Reacciona |
|---|---|
| se enciende la pantalla, o la levantan tras 20 s quieta | saluda: se sorprende y se alegra, o sonríe con los ojos. Si dormía, abre los ojos un momento y sigue durmiendo |
| la sacuden o la giran | se marea: ojos en espiral (`@ @`) y se tambalea de lado a lado |
| la inclinan | mira hacia donde se la inclina, y vuelve al centro en ~3 s. La referencia la sigue, así que sirve acostada o en la mano |
| una caricia (pasar el dedo) | ojos `^ ^`, rubor |
| llega un aviso | lo mira, porque aparece arriba. Si es crítico, alarma con `!` |
| se prende una luz | mira el arco de esa luz en el borde, contenta |
| "apagar todo" | bosteza y se duerme |
| termina un rato de foco | festeja: ojos `^ ^`, sonrisa grande y rubor. Si no está a la vista, festeja cuando se la mira, hasta 5 min después |

Y siempre parpadea (cada 2 a 6 s, a veces doble), mira a los costados y
respira (1 px arriba y abajo cada 4 s; dormida, más hondo).

Cómo está hecha:

- **La cara son objetos de LVGL chicos** encima del cuerpo: cada gesto redibuja
  solo la mascota, nunca la pantalla entera. Las partes cambian de golpe al
  cambiar de gesto. Lo continuo (el tamaño del ojo, su apertura, la mirada) se
  acerca a su objetivo un tramo por cuadro, a 30 cuadros por segundo, y de ahí
  sale que nada salte. Los ojos kawaii no tienen pupila, así que mirar es correr
  el ojo entero: 5 px en el sushi, 4 en el completo y 2 en la rana sushi, que
  tiene los ojos en las protuberancias.
- **La composición está medida**: la hora y la fecha suben y la mascota también
  (`mascota_crear(s_scr, -6)`), para que *"manten para apagar"* quede donde el
  círculo todavía es ancho; más abajo, se monta sobre el anillo de luces. Los
  tres dibujos caben entre la hora y esa línea. La rana sushi tuvo que achicarse
  en vertical: la primera versión tapaba el texto.
- **Con la pantalla apagada no hace nada**, ni lee el IMU: nadie la ve. Y la
  pantalla se apaga sola a los pocos segundos, así que casi siempre se la ve
  justo al encenderse. Por eso lo primero que hace es saludar.
- **Los ejes del IMU respecto del vidrio**: X e Y están girados 90°
  (`a_interfaz` en `mascota.c`). Se midió con la interfaz a 180°, y para los
  otros giros sale de la cuenta, no de una medición.
- Los avisos se cuentan con `ui_notify_mostradas()`: los que el modo noche
  manda solo al historial no la despiertan.

Se probó entera sin tocar el reloj: inclinación y sacudida con `POST /imu`, la
caricia con `POST /toque`, y cada cara con `POST /mascota`.

## El anillo de la pantalla de reposo

La pantalla es redonda y el canto no hacía nada: toda la composición estaba
armada como si fuera un rectángulo chico. Desde el 21-09-2026 cada luz tiene su
arco en el borde —apagada es una línea tenue, encendida se pinta de su color—,
así el reloj contesta *"¿qué quedó prendido?"* desde el otro lado del
escritorio, sin tocarlo y sin leer una palabra.

Los tres arcos van separados por huecos, con uno centrado arriba: pegados
parecen el borde de la pantalla y no tres cosas distintas.

Detalles que muerden si se toca:

- En LVGL el **cero está a las 3** y los ángulos crecen en el sentido del
  reloj. Un tramo que cruza el 0 se escribe con el principio mayor que el final
  (`276 -> 24`).
- Un `lv_arc` es **arrastrable y trae perilla**. Acá es puro adorno: se le quita
  la perilla y el flag de clickable, o se come el toque que cierra el reposo.
- Se dibuja sobre `LV_PART_MAIN` (el fondo del arco) con el indicador en ancho
  0. El indicador es el que sigue al valor, y acá no hay valor que seguir.
- **Sin bus MQTT los arcos se apagan** en vez de quedarse con el último color
  conocido. Un anillo que miente es peor que uno vacío.

## Las tildes: `UI_FONT_TEXT`, no `montserrat_16`

Los `lv_font_montserrat_*` que trae LVGL son **ASCII puro**: "sin conexión"
salía *sin conexi n*, con un hueco donde iba la tilde, y media interfaz está en
castellano. En `main/tools/font_text_16.c` vive el mismo Montserrat de 16 px
con los glifos que faltaban (`áéíóúÁÉÍÓÚñÑüÜ°¿¡`), heredado del minitool pero
sin usar hasta el 20-09-2026.

Las etiquetas de texto usan `UI_FONT_TEXT` (definido en `ui_theme.h`). Como es
el mismo tipo y el mismo cuerpo, el cambio no movió nada de lugar.

> ⚠️ **Esa fuente no trae los `LV_SYMBOL_*`**, que viven en los montserrat. Las
> etiquetas que muestran un icono —el WiFi del reloj, los chips del menú, el
> del PC— siguen con `lv_font_montserrat_*`. Si a una de ellas se le pone
> `UI_FONT_TEXT`, el icono desaparece y no hay ningún error que lo diga.

Para agregar un glifo nuevo hay que regenerar la fuente con `lv_font_conv`
(Node), que no está instalado acá: por eso las etiquetas de 14 px que llevan
tilde se subieron a 16 en vez de generar un `font_text_14`.

## Las credenciales del broker

El HomeDeck conecta como usuario `fleet` (`MQTT_USER`/`MQTT_PASS` en
`secrets.h`). No es decorativo: desde el 20-09-2026 el broker tiene un ACL que
le niega a los clientes anónimos el topic de órdenes a los PC, así que **sin
esas credenciales el botón "Apagar PC" no haría nada** —el resto sí, porque las
luces siguen abiertas dentro de la LAN. Ver
[`servidor/mosquitto/README.md`](../../servidor/mosquitto/README.md).

Una clave equivocada no degrada a "anónimo": el broker rechaza la conexión
entera. Síntoma: conecta al WiFi y ninguna tool muestra datos.

El caso feo es el del **PC** sin credenciales, porque ahí no hay síntoma: el
broker le acepta la suscripción y después no le entrega nada. La orden se
publica, nadie la recibe y nadie se queja. Por eso la herramienta **PC** espera
el `ack` que publica `pc_agente.py` en `labo/nodo/pc/ack` en vez de dar por
buena la orden: si en 3 segundos no contesta nadie, el reloj dice *"no
contestó"* en lugar de anunciar un apagado que no va a ocurrir.

## El WiFi: manda la NVS, no `secrets.h`

`wifi_manager` guarda la red en la **NVS** (namespace `cfg`, claves `ssid`/`pass`)
y solo se cae a `secrets.h` **si la NVS está vacía**. Como este equipo venía de
correr el minitool, traía guardada la red vieja (`DonPatoysusecuaces`) y seguía
intentando con esa, ignorando el `secrets.h` recién puesto. Desde afuera parece
que el firmware no lee sus credenciales; en realidad las lee y pierden.

Dos formas de resolverlo:

- **Desde el propio equipo** (la buena): herramienta **WiFi** en el menú →
  elegir la red → escribir la clave en la pantalla. Queda en NVS y sobrevive a
  los reflasheos. Esta herramienta estuvo a punto de no existir en el HomeDeck:
  en el minitool vivía escondida dentro de *Config*, y al reducir el proyecto
  quedó fuera. Sin ella, cambiar de red obliga a reflashear.
- **Borrando la NVS**: `idf.py erase-flash` y volver a flashear. Ojo: ahí manda
  `secrets.h`, así que **la clave de ese archivo tiene que ser la correcta** —
  no alcanza con que el SSID esté bien.

## Qué se reusó del minitool y qué no

Se trajo la infraestructura, que estaba bien resuelta y no tenía sentido
reescribir: `bsp` (pantalla, touch, LVGL), `wifi_manager`, `mqtt_hub`,
`ui_menu`, `ui_theme`, `ui_notify`, `ui_power` (apagado de pantalla y despertar
por gesto, con el IMU) y `self_node`.

Se dejó afuera todo lo que colgaba de cosas retiradas o que no pinta en un
control de casa: sensores del velador y del refri, cámara, flota de nodos ESP,
Bluetooth y notificaciones del celular, podómetro, despertador, nivel, dados,
linterna, y el panel web propio. La **cara de reloj vieja** también quedó fuera
—arrastraba podómetro, sensores y estado BLE— y en su lugar está `ui_home.c`,
que muestra solo lo que este equipo sí sabe.

## Alertas del servidor

Ya funcionan, y el pendiente que decía "falta decidir si molesta" estaba
resuelto sin que nadie lo notara: `servidor/monitor/pi_monitor.py` publica la salud del
Mac en `labo/alerta/<nodo>` y `alert_service` las muestra como aviso flotante,
con el nivel que traiga el mensaje (`alarma` rojo, `aviso` ámbar, `ok` verde).
El modo noche las silencia salvo las críticas.

Hasta el 21-09-2026 ese mismo servicio arrastraba la puerta del refrigerador de
la época del minitool: dos suscripciones —una al topic viejo
`proyectos/casa/...`—, un watchdog y dos funciones públicas **que no llamaba
nadie**, para un nodo retirado hace meses. Si alguna vez vuelve, que publique al
bus de alertas como todos: de eso se trata que el bus sea agnóstico.

## Pendientes

- **Los reinicios por el tick de la CPU 0** (ver *Los reinicios*). Con el
  cargador de pared no pasan. Falta confirmar que es el cargador del notebook:
  manipularlo en el USB del notebook con el notebook desenchufado (a batería).
  Si ahí tampoco pasa, era el ruido del cargador. La batería del reloj sigue en
  mal estado: su tensión se puede medir en el GPIO1 (divisor 200k/100k, ×3).

- Probar el camino directo **con la casa caída**. Está probado de punta a punta
  con todo andando (28-10-2026: consultas, orden firmada, confirmación), y no
  usa el broker. Falta verlo con el broker apagado (que Luces muestre la
  lámpara y las demás "sin señal") y con el router apagado (que los dos se
  queden esperando en el mismo canal).
