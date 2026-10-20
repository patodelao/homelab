# voz/ — el asistente de voz local

Un asistente propio, **sin nube y sin mensualidades**: se le habla, entiende la
orden, la ejecuta sobre las luces del home-lab y contesta hablando. Todo pasa
dentro del [servidor](../servidor/README.md); la voz nunca sale de la casa.

| Pieza | Qué hace | Dónde |
|---|---|---|
| **Whisper** (`wyoming-whisper`) | pasa la voz a texto | contenedor, puerto `10300` → `stt.faster_whisper` |
| **Assist** | entiende la orden y la ejecuta | viene con HA, sin LLM |
| **Piper** (`wyoming-piper`) | responde hablando | contenedor, puerto `10200` → `tts.piper` |

El asistente se llama **Casa** (español) y es el predeterminado. Se usa desde la
**app de HA en el celular** (el botón de Assist, arriba a la derecha) o desde la
interfaz web. Instalación completa: [`instalar.sh`](instalar.sh).

## Qué se le puede decir

Assist entiende órdenes sobre lo que HA ya conoce, por **nombre** y por **zona**:

- *"enciende la luz de la pieza"* · *"apaga la ampolleta"*
- *"enciende las luces del living"* (zonas: Living, Pieza, Cocina)
- *"pon la ampolleta al 20 por ciento"*
- *"¿qué temperatura tiene el servidor?"*

Si una orden no le sale, casi siempre es el **nombre**: se le pueden agregar
alias a cualquier entidad en *Ajustes → Dispositivos → (entidad) → Alias*, y ahí
acepta "la lámpara", "la luz grande", lo que se use en la casa.

## Que hablarle sea natural

Tres capas, de menos a mas trabajo:

1. **Alias en las entidades** (*Ajustes -> Dispositivos -> entidad -> Alias*).
   Las luces tienen: "luz del living", "luz de techo", "luz de arriba", "tira
   led", "luces del escritorio", "lámpara", "lámpara del escritorio" (también
   sin tilde, por si el reconocimiento la omite). Es lo primero que hay que tocar cuando una
   orden no sale: casi siempre es el nombre, no el asistente.
2. **Frases propias** en [`../homeassistant/custom_sentences/es/casa.yaml`](../homeassistant/custom_sentences/es/casa.yaml).
   HA en espanol solo entiende "enciende" y "apaga"; ahi se agregan las formas
   de aca: *prende*, *prendi*, *apaga*, *cortá*, *dale luz al living*.
3. **Escenas**: una orden que hace varias cosas, en
   [`../homeassistant/scripts.yaml`](../homeassistant/scripts.yaml), enganchadas
   a frases por el bloque `intent_script` de `configuration.yaml`.

| Frase | Que hace |
|---|---|
| "buenas noches" · "me voy a dormir" · "apaga todo" | apaga las cuatro luces |
| "modo peli" · "vamos a ver una peli" | apaga el techo y la lampara, y deja la tira tenue y calida |
| "modo escritorio" · "me pongo a trabajar" | tira LED en blanco al maximo + luz de techo + lampara |

Las escenas tambien son botones en el panel (vista *Casa*, seccion *Escenas*).

**Para agregar una frase nueva:** se suma la sentencia en `casa.yaml`, la accion
en `scripts.yaml` y el enganche en `intent_script`. Despues **hay que reiniciar
HA**: las frases propias se leen solo al arrancar, no hay recarga en caliente.
Y conviene validar antes, que un error en `intent_script` impide que HA arranque:

```bash
sudo docker exec homeassistant hass --script check_config -c /config
```

## Rendimiento medido (en este Mac, sin placa de video)

La CPU es un i5-4278U de 2014: **no** hace `float16`, así que Whisper corre en
`int8`, que en esta máquina va 2-3 veces más rápido. Medido con
[`probar_voz.py`](probar_voz.py), que hace hablar a Piper y le da ese audio a
Whisper (prueba de punta a punta, sin micrófono):

| Configuración | Tarda | Entiende |
|---|---|---|
| `base`, beam 1 | **1,2 s** | flojo: *"la ampogeta del límim"* |
| **`base`, beam 5** ← el que está puesto (el `small` se siente lento de verdad) | **1,3 s** | bien los nombres: *"la ampolleta del living"* |
| `small`, beam 1 | 3,7 s | el mejor, pero se siente lento |

Piper sintetiza 2 segundos de audio en 0,2 s: por ese lado no hay nada que
ajustar. Para cambiar de modelo, editar `instalar.sh` y recrear el contenedor:

```bash
sudo docker rm -f whisper && sudo bash ~/homelab/voz/instalar.sh
```

> Ojo al leer esa tabla: las pruebas usan una voz sintética, que no es lo mismo
> que una persona hablando. La medida que vale es probar con la propia voz.

## Gotchas

- **El protocolo Wyoming no lleva los datos en la línea JSON.** La cabecera es
  una línea, y si trae `data_length`, los datos van en un bloque aparte pegado
  atrás, sin salto de línea. Si no se lee ese bloque, la lectura siguiente
  mezcla basura con la cabecera (`JSONDecodeError: Extra data`).
- **Los trozos de audio van alineados a muestras completas.** Cada muestra ocupa
  `width * canales` bytes; si un trozo queda partido al medio, el servidor corta
  la conexión con `audioop.error: not a whole number of frames` y el cliente ve
  un silencio inexplicable.
- **Los modelos (600 MB) NO van al respaldo**: están excluidos en
  [`backup-servidor.sh`](../servidor/backup-servidor.sh) porque se rebajan solos.
- Las zonas se renombraron a **Living / Pieza / Cocina** justamente para la voz:
  en inglés había que decir "of the Bedroom".

## La palabra de activación: "okay nabu", no "hey jarvis"

Las cinco palabras que trae openWakeWord (*okay nabu*, *hey jarvis*, *alexa*,
*hey mycroft*, *hey rhasspy*) están entrenadas con **pronunciación inglesa**.
Dichas a la española, casi ninguna dispara. Medido con
[`probar_palabra.py`](probar_palabra.py), que le hace decir cada una a Piper con
voz española y se la entrega al detector:

| Dicho | Detectó |
|---|---|
| "hey jarvis" · "ei yarvis" | no |
| "okey nabu" | no |
| **"oquei nabu"** | **sí** |
| "alexa" | no |
| "hey mycroft" | no |

Por eso el satélite usa **`okay_nabu`**, y hay que decirla *"oquéi nabu"*. Si
alguna vez se quiere una palabra propia ("oye casa", el nombre del perro, lo que
sea), se entrena gratis con
[openWakeWord](https://github.com/dscripka/openWakeWord) y se deja el `.tflite`
en `~/homelab/voz/openwakeword`.

## El Mac mini NO sirve como micrófono (comprobado)

El conector de 3,5 mm del **Mac mini Late 2014 (`Macmini7,1`) es solo salida**.
Apple le sacó la entrada de audio que sí tenía el modelo 2012, y el conector que
queda es de audífonos/óptico. Engaña bastante, porque el códec CS4208 igual
declara un pin de micrófono (`Node 0x18`, `[Jack] Mic at Ext`, combo, rosa, con
alimentación `VREF_80` encendida) y el conversor de entrada está enganchado
justo ahí (`Connection: 0x16 0x18* 0x1a`): en Linux se ve todo perfecto.

La prueba que lo zanja, con unos audífonos con micrófono enchufados: 20 tramos
de 3 segundos hablando, soplando y golpeando el micrófono, **todos con nivel 1
de 32767**. Ni el ruido de fondo que tendría cualquier entrada real. La pista
que lo anticipaba estaba en el nombre del control ALSA, *Mic **Phantom** Jack*,
y en `Misc = NO_PRESENCE`: el conector ni siquiera detecta que enchufaron algo.

Conclusión: para un micrófono en el servidor hay que ir por **USB** (un
adaptador de sonido USB con conector combo, un micrófono USB o una cámara web).
El servicio [`homelab-satelite.service`](../servidor/systemd/homelab-satelite.service)
quedó escrito y probado —arranca, se conecta a openWakeWord y escucha—, solo hay
que apuntarlo a la placa USB nueva y volver a habilitarlo:

```bash
arecord -l                       # ver que numero de placa le toco
sudo systemctl enable --now homelab-satelite
```

## Gotchas del micrófono USB

Con un micrófono USB barato (chip **Jieli 4c4a:4155**) aparecieron dos cosas que
costaron horas y no tienen nada de obvio:

- **Solo entrega audio si su salida está abierta.** Grabando a secas devuelve
  ceros digitales perfectos — idéntico a estar muteado, pero no lo está. Con un
  `aplay` de silencio corriendo en paralelo, capta normal. Por eso existe
  [`homelab-mic-usb.service`](../servidor/systemd/homelab-mic-usb.service), que
  no hace más que mantenerle la salida ocupada.
- **Se desconecta solo del bus USB.** En `dmesg` se ve `USB disconnect` y la
  reenumeración un par de segundos después. No es el ahorro de energía
  (`power/control` ya estaba en `on` y `runtime_suspended_time` en 0): es el
  aparato o el cable. Cuando pasa, `arecord` muere con *"no existe el
  dispositivo"* y el satélite queda mudo. Los dos servicios llevan
  **`StartLimitIntervalSec=0`** para que systemd reintente indefinidamente; sin
  eso se rinde a los 5 intentos en 10 s y el asistente no vuelve nunca solo.

Diagnóstico rápido cuando "no escucha":

```bash
journalctl -u homelab-satelite -n 30        # "Mic service disconnected"?
sudo dmesg -T | grep -i "usb disconnect"    # se cayo el aparato?
arecord -D plughw:CARD=Device,DEV=0 -f S16_LE -r 16000 -c 1 -d 3 /tmp/x.wav
```

## Estado hoy: sin palabra de activación

El micrófono USB era prestado del PC y volvió allá, así que **el satélite está
apagado a propósito**:

```bash
sudo systemctl disable --now homelab-satelite homelab-mic-usb
```

Los tres contenedores (whisper, piper, openwakeword) **siguen corriendo**: el
asistente del celular los usa igual, y así el día que aparezca un micrófono se
vuelve a levantar el satélite con un comando y nada más.

### Lista de compras para el satélite propio

Lo que hace falta para tener "oquéi nabu" en la pieza que uno quiera, sin
depender de dónde esté el Mac:

| Pieza | Para qué | Aprox. |
|---|---|---|
| **ESP32-S3** (con PSRAM) | el cerebro; el S3 detecta la palabra a bordo | US$6 |
| **INMP441** (micrófono I2S) | el oído | US$3 |
| **MAX98357A** (amplificador I2S) | para que conteste hablando | US$3 |
| Parlante 4Ω 3W | | US$2 |

Se arma con ESPHome (componente `voice_assistant` + `micro_wake_word`), que ya
habla con Home Assistant sin escribir una línea de C. La alternativa sin soldar
es el **HA Voice PE** oficial, ~US$59, que hace lo mismo listo de fábrica.

## Lo que sigue (opcional, todo sin mensualidad)

- **Palabra de activación** ("OK Nabu") para no apretar ningún botón: se agrega
  el contenedor `wyoming-openwakeword` y un satélite que escuche siempre.
- **Satélite propio**: un ESP32-S3 con micrófono I2S (INMP441) y amplificador
  (MAX98357A), ~US$12, con el componente `voice_assistant` de ESPHome. Queda un
  parlante inteligente por pieza, hecho en casa.
- **Que además converse** (tipo ChatGPT local): Ollama con un modelo de 3B entra
  en RAM, pero en esta CPU cada respuesta tarda 10-20 s. Para órdenes conviene
  el Assist de arriba, que es instantáneo.
