# homelab

[![Firmware](https://github.com/patodelao/homelab/actions/workflows/firmware.yml/badge.svg)](https://github.com/patodelao/homelab/actions/workflows/firmware.yml)
[![Home Assistant](https://github.com/patodelao/homelab/actions/workflows/homeassistant.yml/badge.svg)](https://github.com/patodelao/homelab/actions/workflows/homeassistant.yml)
[![Scripts](https://github.com/patodelao/homelab/actions/workflows/scripts.yml/badge.svg)](https://github.com/patodelao/homelab/actions/workflows/scripts.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Una casa inteligente sin nube, hecha de punta a punta.** Abarca firmware propio
para ESP32, un control de escritorio con pantalla táctil redonda, puentes locales
para luces comerciales, un agente para el PC de juegos y un Mac mini que corre
Home Assistant y un broker MQTT. Nada depende de la nube de un fabricante. Desde
afuera se entra por Tailscale, con cero puertos abiertos en el router.

🇬🇧 [Read in English](README.md)

<p align="center">
  <img src="docs/img/homedeck-herramientas.png" alt="Seis pantallas del HomeDeck: la casa de un vistazo, las luces, el control del PC, un juego a 60 fps, los recursos del PC y las escenas" width="760">
</p>
<p align="center"><sub>
  El <b>HomeDeck</b>: un ESP32-S3 con pantalla táctil redonda de 240×240 sobre mi escritorio.
  Son pantallas reales, capturadas del propio aparato por HTTP.
</sub></p>

## Qué hace

- **Luces que se manejan solas.** Siguen el atardecer y solo se encienden si
  hay alguien en casa. La tira LED del escritorio sube a lo largo de la tarde y
  se vuelve una baliza roja mientras corre la cuenta regresiva de apagado del
  PC.
- **Tres formas de mandar.** El HomeDeck en el escritorio, un teclado casero
  de 16 teclas (MK-16) y la app de Home Assistant en el celular.
- **El PC de escritorio es parte de la casa.** Avisa en segundos si está
  encendido. Se puede encender desde el HomeDeck, y entra solo a su sesión
  únicamente si ese encendido trajo un permiso firmado y de un solo uso. También
  se puede bloquear, desbloquear o programar su apagado. Cuando empieza un
  juego, la casa pasa a modo juego: la tira LED del escritorio se vuelve morada,
  y el HomeDeck muestra solo, en vivo, los FPS del juego y la CPU, la GPU y la
  temperatura del PC.
- **Un temporizador de foco con compañía.** Eliges un rato de trabajo en el
  HomeDeck: la mascota se concentra, los avisos que no urgen esperan, la tira
  del escritorio se pone azul y después viene sola una pausa.
- **Sigue andando cuando algo falla.** La lámpara del escritorio le responde al
  HomeDeck por ESP-NOW aunque estén caídos el router o el broker. El gesto de
  "apagar todo" va directo por MQTT, así que no necesita a Home Assistant.
- **Se vigila sola.** El servidor publica su propia temperatura, CPU y disco,
  y tocar un aro en el HomeDeck muestra sus últimas 24 horas.
  Las alertas llegan al celular por ntfy. Los cambios de configuración se
  revisan en CI antes de salir, y cada semana se respalda todo en un disco
  externo.

## Arquitectura

```mermaid
flowchart TB
  subgraph control["Quién manda"]
    direction LR
    HD["HomeDeck<br/>ESP32-S3 táctil"]
    MK["Teclado MK-16<br/>Arduino, OLED, IR"]
    PHONE["Celular<br/>app de HA, ntfy"]
  end
  subgraph server["Mac mini, Debian 13"]
    direction LR
    HA["Home Assistant<br/>Docker"]
    MQ(("Broker<br/>MQTT"))
    BR["Puentes<br/>Tuya, BLE, teclado"]
    SVC["Monitor, registro,<br/>avisos"]
  end
  subgraph devices["Aparatos"]
    direction LR
    BULB["Ampolleta e<br/>interruptor Tuya"]
    LED["Tira LED<br/>BLE"]
    LAMP["Lámpara<br/>relé ESP-01S"]
    PC["PC de juegos<br/>agente"]
  end

  HD <--> MQ
  MK <-->|"USB o Bluetooth"| BR
  PHONE <-->|Tailscale| HA
  HA <--> MQ
  BR <--> MQ
  SVC <--> MQ
  BR -->|"protocolo local de Tuya"| BULB
  BR -->|BLE| LED
  MQ <--> LAMP
  MQ <--> PC
  HD -.->|"ESP-NOW, sin router"| LAMP
```

**MQTT es la columna vertebral.** Todos los aparatos, puentes y agentes le
hablan al broker, y Home Assistant también. Por eso el HomeDeck y el teclado
siguen funcionando cuando HA se reinicia. Cada luz publica su estado real y su
disponibilidad, y se presenta sola ante HA por MQTT Discovery. Los topics, los
flujos y el modelo de seguridad están en
[`docs/arquitectura.md`](docs/arquitectura.md).

## Las piezas

| | Qué es | Con qué está hecho |
|---|---|---|
| [**HomeDeck**](firmware/homedeck/README.md) | Control de escritorio con pantalla táctil redonda. Tiene una pantalla por cada área de la casa, una mascota y un servidor HTTP para actualizarse por OTA y probarlo a distancia | ESP32-S3, ESP-IDF 5.3, LVGL 8, C |
| [**Relé de la lámpara**](firmware/esp01_relay/README.md) | ESP-01S que prende la lámpara del escritorio, por MQTT y por un enlace ESP-NOW firmado con el HomeDeck | ESP8266, PlatformIO/Arduino, C++ |
| [**Riego** *(en progreso)*](firmware/riego/README.md) | NodeMCU que mide la humedad del aire y de la tierra y maneja una bomba chica. El riego automático corre en la placa, así que la planta se sigue regando si se cae la red. El firmware y sus pruebas están escritos; falta armar el hardware | ESP8266, PlatformIO/Arduino, C++ |
| [**Agente del PC**](pc/README.md) | Presencia con un Last Will de MQTT, órdenes a distancia, permiso firmado para entrar a la sesión, y un monitor de recursos a pedido que incluye los FPS | Python, ctypes sobre Win32 (PDH, DXGI, D3DKMT), memoria compartida de RTSS |
| [**Puente del MK-16**](servidor/teclado/README.md) | Conecta un teclado casero de 16 teclas con la casa. También maneja los dos monitores por infrarrojo | Python asyncio, serie por USB o Bluetooth RFCOMM |
| [**Puentes Tuya**](servidor/tuya/README.md) | Una ampolleta y un interruptor de pared, manejados en local sin la nube del fabricante | Python, tinytuya (protocolos 3.3 y 3.5) |
| [**Puente de la tira LED**](servidor/led/led_ble.py) | Una tira LED BLE barata, convertida en una luz normal | Python, bleak |
| [**Ampolleta solo-Bluetooth**](servidor/tuya_beacon/README.md) | Una ampolleta Smart Life sin WiFi, que no acepta conexiones. El servidor le manda los mismos anuncios BLE cifrados que manda la app | Python, HCI crudo, Tuya Beacon Mesh |
| [**Home Assistant**](servidor/homeassistant/README.md) | Panel, automatizaciones, presencia por el WiFi del celular, escenas | YAML, plantillas Jinja, GitHub Actions |
| [**Broker**](servidor/mosquitto/README.md) | Mosquitto, con un ACL que cierra solo los topics que pueden hacer daño de verdad | Mosquitto |
| [**Servidor**](servidor/README.md) | Mac mini Late 2014 con Debian 13: unidades de systemd, SSH solo con clave, respaldos semanales, reconstrucción desde cero | Debian, Docker, systemd, Tailscale |

## Decisiones de ingeniería

**Una interfaz embebida que se prueba desde el notebook.** El HomeDeck sirve su
propio framebuffer en `/captura` y acepta toques simulados en `/toque`. También
puede saltar a cualquier pantalla (`/abrir`) y actualizarse (`/update`). Todas
las capturas de este README salieron de ahí, y ese mismo ciclo (compilar, OTA,
capturar, revisar) es como se verifica la interfaz.
→ [`firmware/homedeck`](firmware/homedeck/README.md#ver-y-tocar-la-pantalla-desde-la-computadora)

**Dos caminos de radio a la lámpara.** Cada orden sale por MQTT y por ESP-NOW a
la vez. Las órdenes dicen "encender" o "apagar", nunca "cambiar", así que una
repetida no hace nada. Las tramas van firmadas con HMAC-SHA256 y llevan sesión,
contador y nonce, así que una orden grabada no se puede repetir. Que un ESP8266
y un ESP32-S3 se oyeran costó: el HomeDeck tiene que transmitir a 6 Mbps,
porque el relé, forzado a 802.11g, no oye las tramas 802.11b.
→ [`firmware/comun/rele_directo_trama.h`](firmware/comun/rele_directo_trama.h)

**Presencia sin ping.** El Inicio rápido de Windows deja la tarjeta de red
respondiendo pings varios minutos después de apagar, así que un sensor de ping
tardaba unos 13 minutos en darse cuenta. Con un *Last Will* de MQTT, el broker
avisa `offline` unos 20 segundos después de un corte duro, y al instante tras
un apagado limpio. Tampoco depende de la IP del PC.
→ [`pc/README.md`](pc/README.md#por-qué-no-por-ping)

**Un permiso firmado y de un solo uso para entrar.** Encender el PC desde el
HomeDeck publica un permiso firmado con HMAC-SHA256. El PC entra solo a la
sesión, y un guardia revisa la firma del permiso, su edad (menos de 3 minutos) y
que no se haya usado antes. Después lo borra del broker. En cualquier otro caso
bloquea la sesión: sin permiso, firma mala, sin red, una excepción, o si pasan 8
segundos sin veredicto.
→ [`pc/README.md`](pc/README.md#entrar-a-la-sesión-al-encenderlo-desde-el-homedeck)

**Un monitor de recursos que no cuesta nada si nadie mira.** El HomeDeck pide
datos cada 5 segundos mientras su pantalla Rendimiento está abierta. Solo
entonces el agente publica, una vez por segundo, CPU, GPU, memoria de video,
temperatura, disco, red y los FPS del juego al frente. Cada muestra tarda unos
20 ms. Los datos salen de las mismas fuentes que usa el Administrador de tareas
(PDH, DXGI, D3DKMT), más la memoria compartida de RTSS para los FPS. Cuando
resultó que al PC de juegos le faltaban los contadores de rendimiento antiguos
de Windows, el disco, la red y los procesos pasaron a leerse directo de Win32.
→ [`pc/README.md`](pc/README.md#el-monitor-de-recursos)

**El modelo de amenaza está escrito.** La frontera de seguridad es la clave del
WiFi. Dentro de la LAN el broker acepta clientes anónimos a propósito: son nueve
clientes, cuatro de ellos firmware. El ACL cierra solo lo que hace daño de
verdad, que es apagar un PC y los permisos para entrar a la sesión. El README
explica el costo de la decisión y qué cambiar si la LAN deja de ser de
confianza.
→ [`servidor/mosquitto`](servidor/mosquitto/README.md)

**Tuya en local, y se repara solo.** Volver a emparejar una ampolleta Tuya le
cambia la clave local y la MAC. Los puentes vuelven a encontrar un dispositivo
cuando cambia de IP, y un script ayudante renueva la clave.
→ [`servidor/tuya`](servidor/tuya/README.md)

**Operación.** Cada servicio es una unidad de systemd. Los respaldos van cada
semana a un disco externo, y el script se niega a correr si el disco no está
montado, para no llenar el mismo disco que protege. El Mac vuelve a encenderse
solo tras un corte de luz. GitHub Actions valida la configuración de Home
Assistant con la misma imagen de contenedor que corre el servidor.
→ [`servidor`](servidor/README.md), [`.github/workflows`](.github/workflows)

## Algunos errores que vale la pena contar

- **El router WiFi 6 perdía cerca de la mitad de los paquetes de los ESP8266.**
  Se arregló forzando 802.11g y bajando la potencia de transmisión a 14 dBm.
- **Un deslizamiento largo hacía "volver" tres veces en el HomeDeck.** Borrar
  una pantalla de LVGL reinicia el dispositivo de entrada, así que el mismo dedo
  seguía generando gestos nuevos. Se arregló esperando a que se levante el dedo.
- **Las respuestas ESP-NOW del relé llegaban al HomeDeck y se descartaban.**
  Escuchar el aire en modo promiscuo mostró por qué. El ESP8266 pone la MAC de
  destino donde ESP-NOW espera `ff:ff:ff:ff:ff:ff`, y ESP-IDF 5 descarta esas
  tramas. Ahora el relé contesta por difusión, y la firma igual dice para quién
  es cada respuesta.
- **Sin router, el ESP8266 recorre los 13 canales buscándolo**, y ESP-NOW solo
  funciona en un canal compartido. Los dos aparatos guardan el canal del router
  y esperan ahí.

## Las mascotas

<p align="center">
  <img src="docs/img/homedeck-mascotas.png" alt="Las tres mascotas del HomeDeck en la pantalla de reposo: un nigiri de salmón, una rana abrazando un nigiri y un completo italiano" width="640">
</p>

La pantalla de reposo tiene una mascota cuyo ánimo sale de la casa. Se pierde
sin WiFi, se preocupa cuando el servidor llega a 70 °C, se duerme de
madrugada y sonríe cuando hay luces encendidas. También reacciona al IMU del
aparato: mira hacia donde se inclina el HomeDeck y se marea si lo sacuden. Cada
cuerpo es arte vectorial original (SVG), convertido en una imagen de LVGL. La
cara se dibuja encima con objetos chicos de LVGL que se animan a 30 cuadros por
segundo, así que todas las expresiones sirven para todas las mascotas.
→ [`firmware/homedeck`](firmware/homedeck/README.md#la-mascota)

## Cómo está ordenado el repo

```
homelab/
├── firmware/            Firmware de los aparatos
│   ├── homedeck/        Control de escritorio: ESP32-S3, ESP-IDF, LVGL
│   ├── esp01_relay/     Relé de la lámpara: ESP-01S, PlatformIO
│   ├── riego/           Nodo de riego (en progreso): ESP8266, PlatformIO
│   └── comun/           Formato de las tramas ESP-NOW, compartido por los dos
├── servidor/            Todo lo que corre en el Mac mini
│   ├── homeassistant/   Configuración, automatizaciones, panel
│   ├── mosquitto/       Configuración del broker y ACL
│   ├── tuya/  led/      Puentes de luces: Tuya (local) y BLE
│   ├── tuya_beacon/     Ampolleta Tuya solo-Bluetooth (anuncios BLE)
│   ├── teclado/         Puente del teclado MK-16
│   ├── push/  monitor/  logger/   Avisos al celular, salud del servidor, registro de sensores
│   ├── obsidian/        CouchDB para sincronizar Obsidian por Tailscale
│   └── systemd/  ssh/   Unidades de servicio, SSH, scripts de respaldo y restauración
├── pc/                  Agente de Windows
├── docs/                Arquitectura e imágenes
└── COMANDOS.md          La terminal: mirar y arreglar cada parte
```

## Documentación

Cada carpeta tiene su propio README. Explica por qué se tomó cada decisión, qué
salió mal en el camino y cómo rearmar esa parte desde cero. Para empezar,
[`docs/arquitectura.md`](docs/arquitectura.md).

Para el día a día, [`COMANDOS.md`](COMANDOS.md): los comandos para mirar y
arreglar cada parte desde la terminal, por aparato y por síntoma. Cada README
empieza, además, con los de su parte.

## Usarlo en otra red

El código tiene las direcciones reales de mi red: IPs `192.168.1.x` (el
servidor, el HomeDeck, el relé) y algunas MAC (la tira LED, el teclado, el PC
para Wake-on-LAN). Son direcciones de la red local, que no se alcanzan desde
internet. Para correr alguna parte en otra casa, hay que cambiarlas por las de
esa red: `grep -rn "192\.168\." .` las lista. Las claves nunca están en el
repo; cada una tiene un archivo `.example` para copiar.

## En números

Cerca de 11.600 líneas de C en el HomeDeck, 5.500 de Python, 900 de C++ en el
relé y 1.000 de YAML de Home Assistant, más 4.800 líneas de documentación. En
uso diario desde septiembre de 2026.

## Licencia

[MIT](LICENSE).
