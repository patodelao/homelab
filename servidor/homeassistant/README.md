# homeassistant/ — el Home Assistant del home-lab

HA corre en Docker en el [servidor](../README.md) y su configuración vive
en `/home/macmini/homelab/ha-config` (**no** en el repo: tiene `.storage`, tokens
y contraseñas). Acá están las piezas que sí conviene versionar y la explicación de
cómo quedó armado.

| | |
|---|---|
| Interfaz | http://192.168.1.104:8123 → panel **Home-lab** |
| Config | `/home/macmini/homelab/ha-config` en el servidor |
| Respaldo | semanal, en el disco externo: `/mnt/respaldo/homelab/homelab-*.tar.gz` ([`backup-servidor.sh`](../backup-servidor.sh)) |
| Cambiar algo | editar aquí, copiar con `scp`, validar y recargar: ver *Desplegar cambios* |

**Los comandos de siempre**, desde cualquier terminal:

| Para | Comando |
|---|---|
| ¿Está corriendo? | `ssh homelab homelab/estado.sh` (sección *Contenedores*) |
| Qué dice | `ssh homelab docker logs --since 10m homeassistant` |
| Validar la config | `ssh homelab docker exec homeassistant python -m homeassistant --script check_config -c /config` |
| Recargar automatizaciones | `ssh homelab homelab/recargar.sh` |
| Reiniciarlo | `ssh homelab docker restart homeassistant` |
| ¿El repo y el servidor son iguales? | `servidor/desplegar.sh -q` (Git Bash o notebook) |

## Archivos

Todos son **copias de lo que corre en el servidor**, en
`/home/macmini/homelab/ha-config/`.

| Archivo | Qué es |
|---|---|
| `configuration.yaml` | La base: `binary_sensor.alguien_en_casa`, `sensor.rampa_tira_led`, `switch.pc_escritorio`, el candado `lock.pc_escritorio_sesion`, los interruptores `input_boolean.pieza_luz_automatica` y `input_boolean.modo_noche`, las frases del asistente, Wake-on-LAN y el baneo por intentos fallidos. |
| `firmar_pc.py` | Firma el pedido para desbloquear el PC (`shell_command.firmar_desbloqueo_pc`). Va en `ha-config/` junto a una copia de `permiso-pc.key` (root, 600, **nunca** en `www/`): ver *Bloquear y desbloquear el PC*, abajo. |
| `automations.yaml` | Copia de las automatizaciones (abajo se explican una por una). |
| `scripts.yaml` | Las tres escenas (buenas noches, modo peli, modo escritorio; arriba del archivo, una tabla con qué hace cada una con cada una de las cinco luces), la sirena y el saludo de la tira, y `encender_pc` (Wake-on-LAN, ver [`pc/README.md`](../../pc/README.md#encenderlo-wake-on-lan-desde-home-assistant)). |
| `dashboard-home-lab.json` | El panel **Home-lab**: tres vistas, *Luces* (la que abre), *Casa* y *Sistema*. Copia de `.storage/lovelace.home_lab`. |
| `themes/` | El tema **homelab** (`themes/homelab.yaml`): oscuro azul noche con ámbar, el de los widgets de Android. Ver *El tema*, abajo. |
| [`widgets-android.md`](widgets-android.md) | Los widgets de luces y la página de la cortina en el celular: qué vive en HA (`sensor.widget_luces`, los nombres por `customize:`) y cómo rearmarlos. |
| `ha_discovery.py` | Publica el discovery de los sensores de los nodos ESP (de la etapa anterior). |

**Lo que no está acá, y por qué**: `.storage` (registro de entidades, el panel
en vivo, los usuarios y sus hashes), `secrets.yaml` y la base de datos del
historial viven **solo en el servidor**. Son secretos o son estado, no
configuración. El respaldo semanal del Mac sí los incluye.

`scenes.yaml` existe en el servidor pero está vacío: el `!include` lo necesita
igual o HA no arranca. Las escenas de esta casa son scripts.

## El panel

Tres vistas, con el formato de **secciones** de HA:

- **Luces** — la primera, la que abre la app: hecha para el pulgar en el
  celular. Una línea de resumen (cuántas encendidas, cuáles, y cuáles sin red),
  *Living*, *Tira* y *Ampolleta BT* a lo ancho con brillo y colores
  favoritos (las ampolletas además temperatura de color), *Pieza* y *Lámpara* como dos cuadrados grandes
  que se tocan enteros para prender y apagar, y abajo las tres escenas. En
  todas las luces, tocar prende o apaga y **mantener** abre el detalle. Solo
  tarjetas nativas (`tile`, `heading`, `markdown`): nada de HACS.
- **Casa** — *Living* (ampolleta), *Pieza* (luz de techo, su *Encendido
  automático*, tira LED y ampolleta Bluetooth), *Estado de la casa* (presencia, clima), *Escenas* y
  *PC escritorio* (un interruptor para prenderlo y apagarlo, *Sesión* para
  bloquearlo y desbloquearlo, y *Cancelar apagado*). Cada tarjeta trae el
  control directo: brillo, temperatura de color, encendido.
- **Sistema** — *De un vistazo*: servidor conectado, último respaldo (en tiempo
  relativo), temperatura, CPU y disco, PC prendido y jugando. *Juego*: horas
  jugadas hoy y en la semana, y un gráfico de barras con las horas por día de
  las últimas dos semanas. *Servidor, 7 días*: temperatura y CPU por hora
  (promedio y máximo), de las estadísticas de largo plazo. Al final, batería y
  ubicación del celular y el listado de automatizaciones para poder apagar
  cualquiera con un clic. Mismo estilo que *Luces*: `heading`, `tile` y
  `statistics-graph`, todo nativo.

## El tema

`themes/homelab.yaml`, en el servidor en `ha-config/themes/`. Lo carga el
`frontend: themes: !include_dir_merge_named themes` de `configuration.yaml`.
Fondo azul noche casi negro con un brillo de nebulosa arriba, tarjetas
redondeadas sin sombra, **ámbar `#FFC857`** para lo encendido y gris claro
`#D0D4DA` para el texto secundario: los mismos colores del widget de luces
([`widgets-android.md`](widgets-android.md)). Trae modo **oscuro** (el que
importa) y **claro** (el mismo ámbar oscurecido, para que se lea sobre blanco).
Solo variables estándar de HA.

- **Cambiarlo**: editar acá, copiar y recargar, sin reiniciar HA:

  ```bash
  scp servidor/homeassistant/themes/homelab.yaml homelab:/home/macmini/homelab/ha-config/themes/
  ssh homelab homelab/recargar.sh temas
  ```

- **Es el tema por defecto.** `recargar.sh temas` (y `todo`) corre
  `frontend.reload_themes` y después `frontend.set_theme` con `homelab` para
  el modo claro y el oscuro. HA guarda esa elección, así que sobrevive a los
  reinicios: no hace falta una automatización al arrancar.
- **Elegirlo en el celular** (o en cualquier navegador): *Perfil → Tema*. Con
  *Por defecto* (backend) usa el de arriba; ahí mismo se elige *homelab* a
  mano, y en *Modo* claro, oscuro o el del sistema. Es por dispositivo.

## Las automatizaciones

| Automatización | Cuándo | Qué hace |
|---|---|---|
| `living_ampolleta_noche_on` | atardecer + 20 min (nunca antes de las 19:00) · o cuando llega alguien · o cuando la ampolleta recupera WiFi, hasta las 23:00 | Enciende la ampolleta del living **al mínimo y bien cálida** (brillo 1, 2000 K), **solo si hay alguien en casa** y sin *Modo noche*. Insiste hasta 6 veces. |
| `living_ampolleta_noche_off` | 23:00 | La apaga. Insiste 20 minutos, por si en ese momento está sin WiFi. |
| `living_ampolleta_no_responde` | las mismas horas que la de encenderla, con alguien en casa y la ampolleta *no disponible* | Avisa al celular y al HomeDeck (`labo/alerta/ampolleta`) si a los 5 minutos sigue sin responder: el interruptor de la pared apagado, o le falta WiFi. Una vez por noche, y otra solo si volvió y se volvió a caer. Desde el 01-11-2026 la ampolleta no está en los avisos genéricos de "lleva rato caído": salía de la red cada vez que se apagaba el interruptor, y el aviso era ruido. |
| `pieza_luz_atardecer` | atardecer + 1 h · o cuando llega alguien | Enciende la luz de techo de la pieza, **solo si hay alguien en casa** y si está activo *Encendido automático* (`input_boolean.pieza_luz_automatica`, en la tarjeta de la pieza), y nunca con *Modo noche*. |
| `pieza_luz_apagar_2am` | 02:00 | La apaga (por si me quedé dormido con la luz prendida). |
| `pieza_luz_timer_2h` | lleva 2 h encendida, entre las 02:00 y el mediodía | La apaga. Es el caso "la volví a encender porque sigo despierto". |
| `pieza_tira_led_monitor` | la tira LED deja de estar *no disponible*, **fuera** de la rampa del atardecer | **De día** hace un barrido de brillo y se apaga sola. **De noche** (ya pasada la rampa) se queda en blanco al máximo. |
| `pieza_tira_led_rampa` | cada minuto entre el atardecer y 2 h después · o cuando aparece la tira dentro de esa franja | Sube la tira **de casi apagada a máximo**, en blanco, a lo largo de dos horas. Con *Modo noche* no la toca. |
| `pc_apagado_sirena` | el PC confirma que arrancó la cuenta regresiva | Pone la tira LED en **rojo parpadeando**, como una baliza, los 20 s que dura la cuenta. Sin importar la hora. |
| `pc_modo_juego` | `binary_sensor.pc_escritorio_jugando` se enciende, o deja de estar encendido (incluye el PC que se apaga) | Con un juego al frente pone la tira LED **morada** al 70 %; al terminar la devuelve a como estaba (`scene.create`, como la sirena). La rampa del atardecer no la pisa: cede ante cualquier color que no sea blanco. El sensor lo publica el agente del PC ([`pc/README.md`](../../pc/README.md#el-modo-juego)). |
| `foco_tira` | el HomeDeck cambia `labo/estado/foco` (`trabajo`, `pausa`, `nada`) | La tira LED acompaña el modo foco del HomeDeck: **azul** trabajando, **verde** en la pausa, y al terminar vuelve a como estaba. La foto de antes se saca solo al empezar (la pausa no guarda el azul como "como estaba") y se borra al terminar (`scene.delete`). |
| `pc_apagado_sirena_cancelar` | el PC confirma que se canceló el apagado | Corta el parpadeo en el acto y devuelve la tira como estaba. |
| `modo_noche_fin` | sale el sol · o a las 12:00, si HA estaba caído al amanecer | Apaga `input_boolean.modo_noche`. Lo prende la escena *Buenas noches* y, mientras está prendido, nada prende luces solo (el living, el techo, la rampa de la tira): antes, un parpadeo de la presencia o el interruptor del techo volviendo al WiFi a medianoche prendían la pieza con uno durmiendo. *Peli* y *Trabajo* también lo apagan. |
| `publicar_sol` | el sol sale o se pone · o arranca HA | Publica `arriba` / `abajo` retenido en `labo/estado/sol`, para quien no le puede preguntar a HA: el teclado MK-16 baja su contraste con eso, y el HomeDeck atenúa la pantalla y le da sueño a la mascota. Dispara solo con el cambio de **estado** (`to: ~`): `sun.sun` cambia atributos cada pocos minutos. |
| `publicar_clima` | cada hora (minuto 5) · o arranca HA | Publica en `labo/estado/clima`, retenido, la temperatura actual, la máxima y la mínima, la condición y la hora de la primera lluvia en 12 h, de met.no (`weather.forecast_casa`). El HomeDeck lo usa para el *buenos días* al despertarlo en la mañana. Lluvia es más de 0,2 mm o una condición de lluvia: met.no no da probabilidad. |
| `casa_vacia_apagar` | `alguien_en_casa` pasa de `on` a `off` | Apaga las luces que quedaron prendidas (ampolleta, pieza, lámpara, tira, ampolleta BT) y avisa en `labo/alerta/casa` qué apagó. El PC no: si quedó prendido, lo dice el aviso. |
| `publicar_horas_juego` | cambia el minuto de `sensor.jugado_hoy` o `sensor.jugado_esta_semana` · a las 00:00:30 · o arranca HA | Publica `{"hoy_min", "semana_min"}` retenido en `labo/estado/juego`, para la pantalla Rendimiento del HomeDeck. Los dos sensores son `history_stats` de `binary_sensor.pc_escritorio_jugando` (en `configuration.yaml`): salen del historial, así que un reinicio no pierde la cuenta. |
| ~~`pc_apagado_apagar_tv_verificado`~~ | | Ya no es de HA: el puente del teclado MK-16 apaga la pantalla 2 s después de que se apaga el PC, aunque HA esté caído. Ver [`servidor/teclado/`](../teclado/README.md#las-teles-con-estado). |
| `teclado_sin_enlace` | el MK-16 lleva 15 min sin enlace con el PC encendido (en cualquier orden) | Avisa por `labo/alerta/teclado`. Con el PC apagado calla: el teclado se alimenta de su USB y estar apagado es lo normal. Ver [`servidor/teclado/`](../teclado/README.md). |
| `respaldo_viejo` | todos los días a las 09:00, si `sensor.servidor_ultimo_respaldo` tiene más de 8 días o no tiene dato | Avisa por `labo/alerta/respaldo`. Es la mitad que el script de respaldo no puede cubrir: si ni siquiera corre (Mac apagado el domingo, cron roto), no tiene cómo avisar. Ver [`servidor/README.md`](../README.md#el-respaldo-avisa-cómo-terminó). |

Detalles que no se ven en el YAML:

- **La sirena vive en un `script`, no en una automatización.** No es capricho:
  un script se puede matar a mitad de camino con `script.turn_off`, aunque esté
  dormido en un `delay`. Una automatización ya en marcha no se corta así, y
  "parar cuando se cancela" era medio requisito.

  Por eso el script **no** es el que restaura cuando se cancela: muere antes de
  llegar a su último paso. Restaura la automatización que cancela. El script
  solo restaura cuando llega hasta el final por sus propios medios.

- **La foto de "cómo estaba" la saca `scene.create` en el momento**, no una
  variable escrita a mano. Así devuelve el color, el brillo y el encendido tal
  cual estaban, sin tener que anticipar qué guardar.

- **El disparador es el `ack` del PC, no el comando.** `pc_agente.py` publica
  `apagar:ok` recién *después* de que Windows aceptó el `shutdown`, así que la
  sirena no puede avisar de una cuenta que nunca arrancó. Y como escucha la
  confirmación, da igual de dónde vino la orden: el HomeDeck o el panel.

- **Probarla sin apagar nada.** El `ack` es un aviso, no una orden: publicarlo
  a mano dispara la sirena y no hay PC que se entere. Con el monitor encendido
  (si no, la tira no tiene corriente):

  ```bash
  ssh homelab "mosquitto_pub -h 127.0.0.1 -t labo/nodo/pc/ack -m 'apagar:ok'"
  ssh homelab "mosquitto_pub -h 127.0.0.1 -t labo/nodo/pc/ack -m 'cancelar:ok'"
  ```

  El segundo, a mitad del parpadeo, prueba el corte y la restauración.

- **De día la tira no se queda encendida.** Con luz natural no ilumina nada
  útil, pero que no hiciera *nada* al encender el monitor se sentía como que
  estaba rota. El saludo —sube, baja, se apaga en 4 segundos— dice "estoy
  viva" y después se calla.

  La condición es **después del amanecer Y antes del atardecer**. Sólo "antes
  del atardecer" también incluiría las 3 de la mañana, que de día no tiene
  nada.

- **Un color pedido a mano le gana a la rampa.** La rampa escribe cada minuto,
  así que sin esto te pisaba el color a los 60 segundos. La condición compara
  *los tres canales iguales* y no contra el blanco puro, y esa diferencia
  importa: el puente declara sólo el modo `rgb`, sin brillo aparte, así que HA
  atenúa **escalando el color** — un blanco al 30 % viaja como `(76,76,76)`.
  Contra `[255,255,255]` la rampa se habría apagado a sí misma en cuanto
  bajara del máximo.

  Cualquier gris es blanco atenuado; un color de verdad tiene los canales
  distintos. Para devolverle el mando a la rampa: ponerla en blanco, apagarla,
  o apagar y encender el monitor.

  > **Lo que esto no cubre:** si apagás la tira a mano *durante* la franja de
  > la rampa, la rampa la vuelve a encender al minuto siguiente. La regla es
  > sobre el color, no sobre el encendido. Y `modo escritorio`, que deja blanco
  > al 100 %, sí queda bajo el mando de la rampa: es blanco, no un color.

- **El brillo de la rampa sale del reloj, no de un contador.** Lo publica
  `sensor.rampa_tira_led` (plantilla en `configuration.yaml`), que responde
  *"¿cuánto brillo le toca a la tira ahora?"* mirando cuánto pasó desde la
  puesta del sol. Por eso no hay ningún bucle: HA reevalúa la plantilla cada
  minuto porque usa `now()`, y cada cambio dispara la automatización.

  La diferencia se nota en los casos raros: si HA se reinicia a las 20:30, la
  rampa sigue donde iba; si el monitor se enciende 40 minutos tarde, la tira se
  suma **a la altura que corresponde** y no desde cero. Un bucle con contador
  fallaría en los dos.

  La curva es cuadrática y no lineal porque el ojo percibe el brillo de forma
  logarítmica: en línea recta todo el cambio se siente en los primeros minutos
  y después parece que se quedó quieta.

- **Dos automatizaciones sobre la misma luz tienen que ponerse de acuerdo.**
  `pieza_tira_led_monitor` pone la tira al máximo cuando aparece, y eso pisaría
  la rampa. El acuerdo es el propio sensor: mientras vale más que 0 manda la
  rampa, y fuera de esa ventana vale 0 y el monitor manda como siempre.

- **El encendido automático de la pieza es un interruptor, no la
  automatización apagada.** `pieza_luz_atardecer` mira
  `input_boolean.pieza_luz_automatica` como una condición más. Apagado, la luz
  se prende solo a mano; el apagado de las 02:00 y el timer de 2 h no lo
  consultan, porque apagar nunca molesta. Prenderlo no enciende la luz en el
  acto: cuenta desde el próximo atardecer o la próxima llegada.

  Existe porque la presencia no estaba frenando nada (ver *Por qué nunca daba
  `not_home`*): sin sensor de movimiento, es la forma de que la pieza no
  se ilumine con el depa vacío. No lleva `initial:`, así HA recuerda el último
  valor tras un reinicio.

- **`switch.pc_escritorio` no agrega lógica**: es una plantilla que junta lo que
  ya había. Su estado es `binary_sensor.pc_escritorio`, prender corre
  `script.encender_pc` y apagar aprieta `button.pieza_pc_escritorio_apagar` (el
  del agente, con sus 20 s y la sirena). Al prenderlo vuelve a *apagado* hasta
  que el agente aparece, ~1 min: muestra lo que pasa, no lo que se pidió.

- **`lock.pc_escritorio_sesion` es la sesión del PC como un candado** (desde el
  20-11-2026), el mismo gesto que la tecla BLQ y el HomeDeck. Su estado es
  `binary_sensor.pieza_pc_escritorio_pc_escritorio_bloqueado`, y con el PC
  apagado queda *no disponible*. Bloquear aprieta
  `button.pieza_pc_escritorio_bloquear`. Desbloquear no es una orden, va
  **firmado**: `shell_command.firmar_desbloqueo_pc` corre `firmar_pc.py`, que
  lee `/config/permiso-pc.key` y devuelve `<epoch>:<hmac>`, y HA lo publica en
  `labo/nodo/pc/desbloquear`. Para instalarlo en un servidor nuevo:

  ```bash
  scp servidor/homeassistant/firmar_pc.py homelab:/home/macmini/homelab/ha-config/
  ssh homelab 'sudo install -o root -g root -m 600 ~/homelab/permiso-pc.key ~/homelab/ha-config/permiso-pc.key'
  ```

  **Lo que cuesta:** quien entra a HA, también desde afuera por Tailscale o
  con la app del celular, abre la sesión **sin el PIN**. Lo frena el login de
  HA y su baneo a los 5 intentos. Si se cambia `permiso-pc.key`, también hay
  que copiarla a `ha-config/`. Si no, el agente rechaza el pedido y en su log
  aparece `desbloqueo rechazado: firma invalida`.

- **La tira LED no tiene sensor de "monitor encendido"**: se alimenta del USB del
  monitor, así que cuando el monitor se apaga la tira queda sin corriente y el
  puente Bluetooth la marca *no disponible*. Volver de *no disponible* **es** la
  señal de que se encendió el monitor.
- **El timer de 2 h no usa `delay`** sino un disparador `for: 02:00:00`: mide
  cuánto lleva encendida de verdad, así que si la apago antes nunca se dispara, y
  sobrevive a un reinicio de HA.
- **La ampolleta del living tiene WiFi flojo** y a veces está *no disponible* a
  las 20:30. Por eso la automatización también se dispara cuando la ampolleta
  vuelve a la red, siempre dentro de la franja.

## Presencia: `binary_sensor.alguien_en_casa`

> **Desde el 23-11-2026 manda el WiFi del celular**, visto desde el servidor
> ([`../presencia/`](../presencia/README.md)): `binary_sensor.servidor_celular_en_el_wifi`
> baja a `off` tras 20 min sin ver el celular en la red. Es la primera señal
> que de verdad baja: el GPS no puede, porque la app no tiene la ubicación en
> segundo plano. Lo de abajo es la regla vieja, que sigue como respaldo
> cuando ese servicio está caído. Al irse, `casa_vacia_apagar` apaga las
> luces que quedaron prendidas y avisa.

Es una plantilla en [`configuration.yaml`](configuration.yaml). La regla
vieja: manda **la ubicación del celular**; el WiFi es sólo una red de
seguridad.

```yaml
state: >
  {% set donde = states('person.yo') %}
  {% set wifi = states('sensor.celular_wi_fi_connection') | replace('"', '') %}
  {{ donde == 'home'
     or (donde != 'not_home' and wifi.startswith('MiRed')) }}
```

Sólo cuenta `home`. Hasta el 16-10-2026 también contaba la zona `depa`, que era
la misma casa (quedó creada a mano cuando la zona Home de HA todavía apuntaba a
otra ciudad); ese día se borró y Home quedó con **70 m** de radio.

El router publica **dos redes** (2,4 GHz y 5 GHz) con el mismo nombre base y el
celular salta de una a otra, así que el WiFi se compara **por prefijo**.

### Por qué el WiFi no puede votar solo (23-09-2026)

Antes el WiFi era una tercera señal independiente, y resultó ser un **pestillo**:

```
sensor.celular_wi_fi_connection
   MiRed-5GHz   x20
   MiRed        x10
   <not connected>     x2     <- en toda su historia, los dos el mismo día
```

El sensor del Companion App **casi nunca avisa que se desconectó**: se queda
con el último SSID indefinidamente. Como la plantilla decía "si el WiFi empieza
con MiRed hay alguien", la presencia podía encenderse pero **no volver a
apagarse**. Estuvo tres días clavada en `on`.

El arreglo es un matiz, no una señal menos: el WiFi vale mientras el GPS **no
esté diciendo activamente que no estás**. Sigue cubriendo el caso "estoy en
casa y el GPS se confundió", que es para lo que se agregó, pero ya no puede
sostener la presencia por su cuenta.

### Por qué el PC ya no cuenta

Un PC encendido no es una persona. Se sale del depa, el PC queda prendido, y la
casa cree que hay alguien — justo el error que esta señal existe para evitar.
Estaba ahí como parche de cuando el GPS era poco confiable; hoy
`device_tracker.celular` se actualiza cientos de veces por día (en la casa;
afuera no llega, ver más abajo) y el parche costaba más de lo que cubría.

Para volver atrás, agregar `or is_state('binary_sensor.pc_escritorio', 'on')`.
El precio de no tenerlo: si estás en casa con el celular apagado o sin batería,
la casa te da por ausente.

### Por qué nunca daba `not_home` (16-10-2026)

En 14 días `person.yo` no reportó `not_home` ni una vez y
`binary_sensor.alguien_en_casa` estuvo en `on` todo el tiempo. La condición
"solo si hay alguien en casa" de las luces **no frenó nada**: la luz de la
pieza se prendía con el depa vacío. De ahí el interruptor de *Encendido
automático*.

Se sospechaba de las zonas, pero el historial (06 al 16-10) dice otra cosa:
**el celular no llega a HA cuando sale de la casa.**

- De 1.286 posiciones de `device_tracker.celular`, la más lejana está a
  **70 m** del centro de Home. Ni una de afuera.
- En las salidas se corta **todo** lo del celular, no sólo la ubicación. El
  07-10, de 13:48 a 23:38, no llegó nada (ni batería ni WiFi), y la batería
  volvió en 27 % desde 52 %: el celular estaba en uso, sus datos no llegaban.
- El sensor de WiFi nunca alcanza a avisar la desconexión: lo primero que manda
  al volver ya es `MiRed`. Probablemente ese es también el origen del
  "pestillo" de más arriba.
- La URL externa de HA es la de Tailscale, y en `tailscale status` el celular
  figura **offline desde el 20-09**.

Sin datos nuevos, HA se queda con la última ubicación conocida, que siempre es
la casa.

**Las zonas eran otro problema, más chico.** `depa` estaba a 5 m de Home, las
dos con 100 m de radio: el celular quedaba dentro de ambas y el estado saltaba
entre `home` y `depa` (≈1.100 y ≈200 veces en 10 días) sin significar nada. El
16-10 se borró `depa` y Home bajó a **70 m**.

HA cuenta al celular dentro de la zona si *distancia − precisión < radio*. Con
el historial a mano, ninguna de las 1.286 posiciones tomadas en la casa habría
quedado fuera ni con 50 m. Al revés también juega: más de la mitad de las
veces el celular reporta 100 m de precisión, y con eso hasta ~170 m del centro
sigue siendo "en casa".

Se editó con HA detenido: `.storage/zone`, `.storage/core.config` y la entrada
`zone.portales` de `.storage/core.entity_registry`. Los originales quedaron en
el servidor como `*.antes-zonas-20261016`.

### Lo que todavía conviene arreglar

**Tailscale en el celular.** Es lo que de verdad destraba la presencia, y se
hace en el teléfono:

1. Tailscale conectado y como *VPN siempre activa* (Ajustes de Android → VPN).
2. MIUI: Tailscale y Home Assistant sin restricciones de batería y con inicio
   automático. MIUI cierra apps en segundo plano; un hueco de 7 h de la noche
   del 07-10, con el celular en la casa, apunta a eso.
3. En la app de HA: URL externa `http://homelab.<tailnet>.ts.net:8123`, las dos
   redes `MiRed` como WiFi de la casa y la ubicación en *Permitir todo
   el tiempo*.

Para comprobarlo: salir de la casa y ver que `sensor.celular_wi_fi_connection`
pase a `<not connected>` y `person.yo` a `not_home`. Recién ahí la
presencia vuelve a servir de freno para las luces.

**Entidades fantasma del celular.** Quedaron `sensor.celular_*` (batería, WiFi,
cargador) sin actualizarse desde el 20-09: son del nombre anterior del
dispositivo. No molestan, pero confunden al buscar.

## Desplegar cambios

Desde la raíz del repo, en bash (notebook o Git Bash):

```bash
scp servidor/homeassistant/{configuration,automations,scripts}.yaml homelab:/home/macmini/homelab/ha-config/
```

En PowerShell no hay llaves: los archivos van uno detrás de otro.

```powershell
scp servidor/homeassistant/configuration.yaml servidor/homeassistant/automations.yaml servidor/homeassistant/scripts.yaml homelab:/home/macmini/homelab/ha-config/
```

Qué hace falta después de copiar, según lo que se tocó:

| Cambio | Cómo se aplica |
|---|---|
| `automations.yaml` | `ssh homelab homelab/recargar.sh` |
| `scripts.yaml` | `ssh homelab homelab/recargar.sh scripts` (o `todo`) |
| `template:` de `configuration.yaml` | `ssh homelab homelab/recargar.sh plantillas` |
| `themes/homelab.yaml` | `ssh homelab homelab/recargar.sh temas` |
| `template:` en `configuration.yaml` | *Herramientas para desarrolladores → YAML → Recargar plantillas* |
| `http:`, `default_config:`, `firmar_pc.py` | **reiniciar HA** (`ssh homelab docker restart homeassistant`) |

[`recargar.sh`](recargar.sh) publica la orden en `labo/admin/ha/recargar` con
el usuario `fleet`, y la automatización `recargar_por_mqtt` llama a
`automation.reload` y `script.reload`. Así no hace falta un token de la API ni
abrir la interfaz. `labo/admin/#` está cerrado a los anónimos en el ACL. El
script espera el acuse de HA: si no llega en 10 s, lo dice. El acuse se
publica **antes** de recargar, porque `automation.reload` reinicia también la
automatización que lo pidió, y lo que viniera después no llegaría a correr.

Antes de reiniciar conviene validar, que avisa de un YAML roto sin dejar HA
caído:

```bash
ssh homelab "docker exec homeassistant python -m homeassistant --script check_config -c /config"
```

> **`automations.yaml` es el único de doble vía.** Si se edita una
> automatización desde la interfaz, HA **reescribe el archivo del servidor** y
> la copia del repo queda vieja. En ese caso hay que traerla de vuelta:
> `scp homelab:/home/macmini/homelab/ha-config/automations.yaml servidor/homeassistant/`.
> `configuration.yaml` no tiene ese problema: HA nunca lo escribe.
- **El panel y el registro de entidades** viven en `.storage`, que HA lee al
  arrancar y reescribe al apagarse: para editarlos a mano hay que **detener HA
  primero**, o los cambios se pierden.

  ```bash
  sudo docker stop homeassistant   # HA guarda .storage al apagarse
  # ... editar .storage/lovelace.home_lab, core.entity_registry, ...
  sudo docker start homeassistant
  ```

## Entrar a HA

La sesión del navegador se guarda **por dirección**: entrar por una IP distinta
(o por `https://`, que HA no habla en la LAN) es "otro sitio" y pide login de
nuevo, aunque el usuario esté intacto. La dirección buena es
**`http://192.168.1.104:8123`**, escrita con el `http://` adelante para que el
navegador no la fuerce a HTTPS.

**Resetear la contraseña** (desde el servidor, si no hay forma de entrar):

```bash
sudo docker exec -it homeassistant hass --script auth --config /config      change_password <usuario> '<nueva>'
sudo docker restart homeassistant     # <-- IMPRESCINDIBLE
```

El script escribe `.storage/auth_provider.homeassistant`, pero **HA tiene el hash
viejo cargado en memoria**: sin reiniciar sigue rechazando la contraseña nueva
con "Nombre de usuario o contraseña no válidos", que despista muchísimo. Y si HA
guarda su store antes del reinicio, puede pisar el archivo y perderse el cambio:
por eso conviene **detener el contenedor, cambiarla, y volver a arrancarlo**.

### Baneo por intentos fallidos

Desde el 20-09-2026 `configuration.yaml` lleva:

```yaml
http:
  ip_ban_enabled: true
  login_attempts_threshold: 5
```

Sin ese bloque el panel acepta contraseñas sin límite: cualquiera en la LAN (o
en la tailnet) puede probar toda la noche. Con él, a los 5 intentos fallidos la
IP queda anotada en `ip_bans.yaml` (al lado de `configuration.yaml`) y no
vuelve a entrar.

> Si te baneás a vos mismo, se arregla borrando la línea de tu IP de ese archivo
> y reiniciando HA. Vale la pena saberlo **antes** de necesitarlo.

Para saber si el intento siquiera llegó al servidor:
`sudo docker logs --since 10m homeassistant | grep -i login`. Si no aparece
nada, el navegador no está llegando a HA (dirección vieja, HTTPS, o la red).

## Gotchas

- **Renombrar un dispositivo en la interfaz renombra sus `entity_id`.** Al pasar
  el celular, `sensor.celular_battery_level` paso a llamarse con el nombre
  nuevo, y el panel quedo mostrando "entidad
  desconocida". Peor: la entidad del **WiFi Connection volvio a quedar
  deshabilitada**, que es de donde sacaba la presencia. Si se renombra un
  dispositivo, revisar el panel y `configuration.yaml`.
- **La zona "Home" de HA hay que mirarla el primer dia.** Quedo puesta a 84 km de
  la casa (de la instalacion), y con eso: `person.<nombre>` nunca decia `home`,
  el clima del panel era de otra ciudad y el **atardecer se calculaba mal** — o
  sea, la luz de la pieza se habria encendido a la hora equivocada. Se arregla en
  *Ajustes → Sistema → General*, o en `.storage/core.config` con HA detenido. La
  integracion del clima (`met`) sigue a la casa sola (`track_home: true`).
- **`battery_state` no es el nivel**: es el estado de carga (`charging`,
  `discharging`, `full`). El porcentaje es `battery_level`.

- **Ver el estado de las entidades desde la consola**, sin abrir la interfaz ni
  pedir un token: la base del historial es SQLite.

  ```bash
  sqlite3 ~/homelab/ha-config/home-assistant_v2.db "
  SELECT sm.entity_id, s.state, datetime(s.last_updated_ts,'unixepoch','localtime')
  FROM states s JOIN states_meta sm ON sm.metadata_id=s.metadata_id
  WHERE s.state_id IN (SELECT MAX(state_id) FROM states GROUP BY metadata_id)
  AND sm.entity_id LIKE 'light.%';"
  ```

- **Para saber qué manda HA de verdad** a una luz MQTT, mirar el topic `.../set`
  mientras se dispara la automatización. Así se comprobó que la ampolleta recibe
  `{"state":"ON","brightness":1,"color_temp":500}` (500 mireds = 2000 K, lo más
  cálido).
- **Las entidades duplicadas no se borran, se desactivan**: si una integración
  sigue instalada (como la de Tuya en la nube), HA vuelve a crear las entidades
  que se borren en el próximo arranque. Desactivar el *dispositivo* desactiva
  todas sus entidades de una.
- **HA nunca renombra un `entity_id` existente** por su cuenta: si el discovery
  MQTT manda `name` igual al del dispositivo, queda el apellido doble
  (`binary_sensor.pc_escritorio_pc_escritorio`) para siempre. Se arregla con
  `"name": None` en el discovery **y** renombrando la entidad a mano.
- El registro de dispositivos de HA 2026.9 usa `config_entry_id` (singular), no
  la lista `config_entries` de versiones anteriores.
