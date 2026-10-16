# homeassistant/ — el Home Assistant del home-lab

HA corre en Docker en el [servidor](../servidor/README.md) y su configuración vive
en `/home/macmini/homelab/ha-config` (**no** en el repo: tiene `.storage`, tokens
y contraseñas). Acá están las piezas que sí conviene versionar y la explicación de
cómo quedó armado.

| | |
|---|---|
| Interfaz | http://192.168.1.104:8123 → panel **Home-lab** |
| Config | `/home/macmini/homelab/ha-config` en el servidor |
| Respaldo | semanal, dentro de `~/backups/homelab-*.tar.gz` ([`backup-servidor.sh`](../servidor/backup-servidor.sh)) |

## Archivos

Todos son **copias de lo que corre en el servidor**, en
`/home/macmini/homelab/ha-config/`.

| Archivo | Qué es |
|---|---|
| `configuration.yaml` | La base: `binary_sensor.alguien_en_casa`, `sensor.rampa_tira_led`, `switch.pc_escritorio`, el interruptor `input_boolean.pieza_luz_automatica`, las frases del asistente, Wake-on-LAN y el baneo por intentos fallidos. |
| `automations.yaml` | Copia de las automatizaciones (abajo se explican una por una). |
| `scripts.yaml` | Las tres escenas (buenas noches, modo peli, modo escritorio), la sirena y el saludo de la tira, y `encender_pc` (Wake-on-LAN, ver [`pc/README.md`](../pc/README.md#encenderlo-wake-on-lan-desde-home-assistant)). |
| `custom_sentences/es/` | Las frases propias que entiende el asistente de voz. |
| `dashboard-home-lab.json` | El panel **Home-lab**: dos vistas, *Casa* y *Sistema*. |
| `ha_discovery.py` | Publica el discovery de los sensores de los nodos ESP (de la etapa anterior). |

**Lo que no está acá, y por qué**: `.storage` (registro de entidades, el panel
en vivo, los usuarios y sus hashes), `secrets.yaml` y la base de datos del
historial viven **solo en el servidor**. Son secretos o son estado, no
configuración. El respaldo semanal del Mac sí los incluye.

`scenes.yaml` existe en el servidor pero está vacío: el `!include` lo necesita
igual o HA no arranca. Las escenas de esta casa son scripts.

## El panel

Dos vistas, con el formato de **secciones** de HA:

- **Casa** — *Living* (ampolleta), *Pieza* (luz de techo, su *Encendido
  automático* y tira LED), *Estado de la casa* (presencia, clima), *Escenas* y
  *PC escritorio* (un interruptor para prenderlo y apagarlo, y *Cancelar
  apagado*). Cada tarjeta trae el control directo: brillo, temperatura de color,
  encendido.
- **Sistema** — salud del servidor (temperatura, CPU, disco, encendido + gráfico
  de 24 h), batería del celular y el listado de automatizaciones para poder
  apagar cualquiera con un clic.

## Las automatizaciones

| Automatización | Cuándo | Qué hace |
|---|---|---|
| `living_ampolleta_noche_on` | atardecer + 20 min (nunca antes de las 19:00) · o cuando llega alguien · o cuando la ampolleta recupera WiFi, hasta las 23:00 | Enciende la ampolleta del living **al mínimo y bien cálida** (brillo 1, 2000 K), **solo si hay alguien en casa**. Insiste hasta 6 veces. |
| `living_ampolleta_noche_off` | 23:00 | La apaga. Insiste 20 minutos, por si en ese momento está sin WiFi. |
| `pieza_luz_atardecer` | atardecer + 1 h · o cuando llega alguien | Enciende la luz de techo de la pieza, **solo si hay alguien en casa** y si está activo *Encendido automático* (`input_boolean.pieza_luz_automatica`, en la tarjeta de la pieza). |
| `pieza_luz_apagar_2am` | 02:00 | La apaga (por si me quedé dormido con la luz prendida). |
| `pieza_luz_timer_2h` | lleva 2 h encendida, entre las 02:00 y el mediodía | La apaga. Es el caso "la volví a encender porque sigo despierto". |
| `pieza_tira_led_monitor` | la tira LED deja de estar *no disponible*, **fuera** de la rampa del atardecer | **De día** hace un barrido de brillo y se apaga sola. **De noche** (ya pasada la rampa) se queda en blanco al máximo. |
| `pieza_tira_led_rampa` | cada minuto entre el atardecer y 2 h después · o cuando aparece la tira dentro de esa franja | Sube la tira **de casi apagada a máximo**, en blanco, a lo largo de dos horas. |
| `pc_apagado_sirena` | el PC confirma que arrancó la cuenta regresiva | Pone la tira LED en **rojo parpadeando**, como una baliza, los 20 s que dura la cuenta. Sin importar la hora. |
| `pc_apagado_sirena_cancelar` | el PC confirma que se canceló el apagado | Corta el parpadeo en el acto y devuelve la tira como estaba. |
| `publicar_sol` | el sol sale o se pone · o arranca HA | Publica `arriba` / `abajo` retenido en `labo/estado/sol`, para quien no le puede preguntar a HA: el teclado MK-16 baja su contraste con eso. Dispara solo con el cambio de **estado** (`to: ~`): `sun.sun` cambia atributos cada pocos minutos. |
| ~~`pc_apagado_apagar_tv_verificado`~~ | | Ya no es de HA: el puente del teclado MK-16 apaga la pantalla 2 s después de que se apaga el PC, aunque HA esté caído. Ver [`teclado/`](../teclado/README.md#la-tele-con-estado). |
| `teclado_sin_enlace` | el MK-16 lleva 15 min sin enlace con el PC encendido (en cualquier orden) | Avisa por `labo/alerta/teclado`. Con el PC apagado calla: el teclado se alimenta de su USB y estar apagado es lo normal. Ver [`teclado/`](../teclado/README.md). |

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
  confirmación, da igual de dónde vino la orden: HomeDeck, panel o voz.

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

  Existe porque la presencia no estaba frenando nada (ver *Lo que todavía
  conviene arreglar*): sin sensor de movimiento, es la forma de que la pieza no
  se ilumine con el depa vacío. No lleva `initial:`, así HA recuerda el último
  valor tras un reinicio.

- **`switch.pc_escritorio` no agrega lógica**: es una plantilla que junta lo que
  ya había. Su estado es `binary_sensor.pc_escritorio`, prender corre
  `script.encender_pc` y apagar aprieta `button.pieza_pc_escritorio_apagar` (el
  del agente, con sus 20 s y la sirena). Al prenderlo vuelve a *apagado* hasta
  que el agente aparece, ~1 min: muestra lo que pasa, no lo que se pidió.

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

Es una plantilla en [`configuration.yaml`](configuration.yaml). Manda **la
ubicación del celular**; el WiFi es sólo una red de seguridad.

```yaml
state: >
  {% set donde = states('person.patricio') %}
  {% set wifi = states('sensor.celu_alonso_wi_fi_connection') | replace('"', '') %}
  {{ donde in ['home', 'depa']
     or (donde != 'not_home' and wifi.startswith('MOVISTAR-31A')) }}
```

`depa` y `home` son la misma casa: la zona `depa` quedó creada a mano cuando la
zona Home de HA todavía apuntaba a otra ciudad. El router publica **dos redes**
(2,4 GHz y 5 GHz) con el mismo nombre base y el celular salta de una a otra,
así que el WiFi se compara **por prefijo**.

### Por qué el WiFi no puede votar solo (23-09-2026)

Antes el WiFi era una tercera señal independiente, y resultó ser un **pestillo**:

```
sensor.celu_alonso_wi_fi_connection
   MOVISTAR-31A-5GHz   x20
   MOVISTAR-31A        x10
   <not connected>     x2     <- en toda su historia, los dos el mismo día
```

El sensor del Companion App **casi nunca avisa que se desconectó**: se queda
con el último SSID indefinidamente. Como la plantilla decía "si el WiFi empieza
con MOVISTAR-31A hay alguien", la presencia podía encenderse pero **no volver a
apagarse**. Estuvo tres días clavada en `on`.

El arreglo es un matiz, no una señal menos: el WiFi vale mientras el GPS **no
esté diciendo activamente que no estás**. Sigue cubriendo el caso "estoy en
casa y el GPS se confundió", que es para lo que se agregó, pero ya no puede
sostener la presencia por su cuenta.

### Por qué el PC ya no cuenta

Un PC encendido no es una persona. Se sale del depa, el PC queda prendido, y la
casa cree que hay alguien — justo el error que esta señal existe para evitar.
Estaba ahí como parche de cuando el GPS era poco confiable; hoy
`device_tracker.celular` se actualiza cientos de veces por día y el parche
costaba más de lo que cubría.

Para volver atrás, agregar `or is_state('binary_sensor.pc_escritorio', 'on')`.
El precio de no tenerlo: si estás en casa con el celular apagado o sin batería,
la casa te da por ausente.

### Lo que todavía conviene arreglar (en la interfaz de HA)

**Dos zonas superpuestas.** `depa` y `Home` están a **5 metros** una de otra,
las dos con **100 m de radio**. El celular queda dentro de ambas y HA elige una
u otra: 320 cambios de estado en tres días que no significan nada.

Y 100 m es generoso: con la precisión típica del GPS, salir a la esquina o
estar en la calle de abajo sigue contando como estar en casa. Por eso
`person.patricio` casi no reporta `not_home` en salidas cortas.

Lo razonable es **borrar la zona `depa`** (Home ya apunta al lugar correcto) y
bajarle el radio a Home a unos 60-70 m. Va en *Ajustes → Áreas y zonas*. Si se
borra `depa`, la plantilla sigue funcionando: `home` ya está en la lista.

**Al 16-10-2026 esto ya no es teórico**: en 14 días `person.patricio` no
reportó `not_home` ni una vez (≈700 cambios, todos `home` o `depa`), y
`binary_sensor.alguien_en_casa` estuvo en `on` todo el tiempo. O sea, la
condición "solo si hay alguien en casa" de las luces **no frenó nada**: la luz
de la pieza se prendía con el depa vacío. De ahí el interruptor de *Encendido
automático*.

**Entidades fantasma del celular.** Quedaron `sensor.celular_*` (batería, WiFi,
cargador) sin actualizarse desde el 20-09: son del nombre anterior del
dispositivo. No molestan, pero confunden al buscar.

## Desplegar cambios

```bash
scp homelab/homeassistant/{configuration,automations,scripts}.yaml homelab:/home/macmini/homelab/ha-config/
```

Qué hace falta después de copiar, según lo que se tocó:

| Cambio | Cómo se aplica |
|---|---|
| `automations.yaml` | *Herramientas para desarrolladores → YAML → Recargar automatizaciones* |
| `scripts.yaml` | ídem, *Recargar scripts* |
| `template:` en `configuration.yaml` | ídem, *Recargar plantillas* |
| `http:`, `intent_script:`, `default_config:` | **reiniciar HA** (`sudo docker restart homeassistant`) |

Antes de reiniciar conviene validar, que avisa de un YAML roto sin dejar HA
caído:

```bash
ssh homelab "docker exec homeassistant python -m homeassistant --script check_config -c /config"
```

> **`automations.yaml` es el único de doble vía.** Si se edita una
> automatización desde la interfaz, HA **reescribe el archivo del servidor** y
> la copia del repo queda vieja. En ese caso hay que traerla de vuelta:
> `scp homelab:/home/macmini/homelab/ha-config/automations.yaml homelab/homeassistant/`.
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
  el celular de "Celular" a "Celu Alonso", `sensor.celular_battery_level` paso a
  ser `sensor.celu_alonso_battery_level`, y el panel quedo mostrando "entidad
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
