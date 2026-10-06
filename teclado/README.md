# teclado/ — el MK-16, teclas físicas que le hablan al servidor

El MK-16 es un teclado casero de 16 teclas con pantalla, armado sobre un Arduino
Uno. Vive en la pieza, a metros del Mac mini, así que le habla **directo al
servidor por Bluetooth**: sin PC de por medio, sin WiFi, sin nube.

Es lo que le faltaba al escritorio. El HomeDeck es para mirar y ajustar con
calma; el MK-16 es para lo que se hace **sin mirar**: una tecla, una acción, y
la confirmación en la pantalla.

| | |
|---|---|
| Hardware | Arduino Uno, matriz 4×4 con diodos, OLED SSD1306 128×64, Bluetooth **HC-06** |
| Firmware | en el proyecto de KiCad: `Documents\KiCad\teclado custom\firmware\mk16` (v2.0.0) |
| Se conecta a | el Mac mini, por **RFCOMM** (el "puerto serie" del HC-06), MAC `98:D3:32:70:C8:BE` |
| Puente | [`teclado_mk16.py`](teclado_mk16.py) → servicio `homelab-teclado` |
| Mapa de teclas | [`teclado.toml`](teclado.toml), se recarga solo |
| Aparece en HA | como el dispositivo **MK-16**: un sensor de enlace y un disparador por tecla |

## Cómo se usa

```
[ESC] [LIV] [PZA] [LED]     luces: alternan al presionar
[NOC] [PEL] [TRB] [OFF]     escenas de HA y "apagar todo"
[ L-] [ L+] [ T-] [ T+]     brillo de ampolleta y tira; mantenidas, se repiten
[ PC] [BLQ] [APG] [CAN]     PC: encender, bloquear, apagar (mantener), cancelar
```

- **Cada tecla confirma lo que pasó de verdad.** La caja grande muestra la
  etiqueta al instante; un momento después la línea de abajo dice *Pieza ON*,
  *Living 40%* o *PC apaga* — recién cuando el puente de la luz o el agente del
  PC contestaron. Si nadie contesta dice *Pieza ?* o *PC no resp*, y si la
  luz está desconectada, *Tira n/d*, sin mandar nada.
- **APG pide mantener.** Mientras se aprieta, una barra se llena bajo la caja;
  a los 0,6 s se dispara. Un toque suelto solo muestra *Mantenla*. Apagar un PC
  no puede ser un roce.
- **ESC es del teclado.** Tocarla muestra el **mapa**: la pantalla entera se
  vuelve una grilla de 4×4 con cada etiqueta en el lugar físico de su tecla, y
  las que tienen su luz encendida en video inverso. Mantenerla muestra los
  **datos del equipo** (pulsaciones, encendido, enlace, crc del mapa, errores).
- La barra de arriba muestra la **hora** del servidor y el estado del enlace;
  sin servidor, la hora pasa a `--:--` y el icono a una cruz.
- **Las alertas del bus** (`labo/alerta/#`) despiertan la pantalla y quedan en
  video inverso hasta la próxima tecla.
- De noche (23:00–07:30) la pantalla baja el contraste sola.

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

Las acciones posibles están explicadas al principio del propio archivo. La
regla de oro: si una tecla tiene `mantener`, su toque se dispara al **soltar**
(hay que esperar a ver si era un toque); si no, al **presionar**, que se siente
más rápido. Por eso las luces no tienen `mantener`.

## En Home Assistant

El puente publica por MQTT Discovery, sin configurar nada en HA:

- `binary_sensor` **MK-16 Enlace**: *conectado* mientras el teclado está
  enlazado al servidor.
- Un **disparador de dispositivo por tecla** (`tecla_NN`, pulsación corta, y
  larga en las que tienen `mantener`). En el editor de automatizaciones:
  *Dispositivo → MK-16*. Llegan siempre, tenga la tecla acción propia o no, así
  que una tecla se puede dejar con `toque = "nada"` y manejarla entera desde HA.

Y al revés, **HA puede escribir en la pantalla** del teclado:

```yaml
- action: mqtt.publish
  data:
    topic: labo/nodo/mk16/mostrar
    payload: "Cena lista"     # 10 letras; las tildes se caen solas
```

| Topic | Qué es |
|---|---|
| `labo/nodo/mk16/status` | `online` con el teclado enlazado, `offline` si no (y como Last Will del puente) |
| `labo/nodo/mk16/tecla` | `05_toque`, `14_mantener`: cada tecla, para los disparadores de HA |
| `labo/nodo/mk16/mostrar` | texto a mostrar en la pantalla |
| `labo/nodo/mk16/version` | versión del puente, retenida |

Las acciones usan los topics de siempre: `labo/actuador/<luz>/set` directo a
los puentes (igual que el HomeDeck, así las luces andan con HA caído),
`labo/escena/set` para las escenas y `labo/nodo/pc/cmd` para el PC.

## El protocolo

Texto, una línea por mensaje, a 9600 baudios (lo que da el HC-06 de fábrica).
El firmware habla el mismo protocolo por USB a 115200, así que se puede probar
desde cualquier PC con un monitor serie.

| Teclado → servidor | |
|---|---|
| `I,MK-16,2.0.0,<crc>` | al arrancar |
| `K,<id>,<1\|0>,<etiqueta>` | tecla presionada / soltada (`id` = fila × 4 + columna) |
| `M,<id>` | tecla mantenida 0,6 s (solo las que tienen `mantener` o `repetir`) |
| `?` | el mapa no coincide: pide que se lo reenvíen |

| Servidor → teclado (cada línea termina en `*<XOR en hex>`) | |
|---|---|
| `H,<HH:MM>,<crc>,<activas>` | latido cada 5 s: hora, crc del mapa y qué teclas tienen su luz encendida |
| `L,<id>,<banderas>,<etiqueta>` | una tecla del mapa (bandera 1 = mantener, 2 = repetir) |
| `T,<texto>` / `A,<texto>` | aviso breve / alerta |
| `B,<contraste>` | contraste de la pantalla (0–255) |

Tres decisiones que conviene no deshacer:

- **El checksum no es adorno.** El HC-06 está en `SoftwareSerial`, que apaga
  las interrupciones mientras transmite cada byte: si llega algo justo cuando el
  teclado manda una tecla, ese byte se corrompe. El teclado descarta la línea
  dañada (se cuentan en *Errores*, en la pantalla de datos).
- **El servidor manda estado, no órdenes.** Como todo se repite en el próximo
  latido, una línea perdida se arregla sola en 5 segundos. Nada de lo que viaja
  hacia el teclado es grave si se pierde.
- **El mapa se verifica por crc.** El teclado guarda el mapa en su EEPROM y
  calcula un CRC-8 que el servidor también calcula y manda en cada latido. Si
  no coinciden —un `L` corrompido, un `teclado.toml` nuevo— el teclado pide el
  mapa con `?`. La EEPROM se escribe recién cuando el crc cierra, así un mapa a
  medio llegar no gasta ciclos de escritura.

Probado el 06-10-2026 contra el teclado real: el crc de Python y el del
firmware coinciden, una línea con checksum roto se descarta y el teclado vuelve
a pedir el mapa, y tras reiniciarlo el mapa sigue en la EEPROM.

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

## Si algo no anda

| Síntoma | Qué mirar |
|---|---|
| El icono de la barra es una cruz y la hora `--:--` | `systemctl status homelab-teclado`; el log dice por qué no enlaza (`sin teclado: Host is down` = apagado o fuera de alcance) |
| El log dice `Permission denied` o `Connection refused` al enlazar | Se perdió el emparejamiento: repetir el paso 1 |
| Las teclas del PC dicen *Sin clave* | Falta `teclado.env` (paso 2) |
| Las teclas del PC dicen *PC no resp* | El agente del PC no contestó en 3 s (ver [`pc/`](../pc/README.md)) |
| Una luz dice *?* | Su puente no confirmó el cambio en 3 s: mirar su servicio (`homelab-tuya`, `homelab-led`) |
| *Errores* sube en la pantalla de datos | Líneas que llegaron dañadas. Unas pocas son normales (ver el protocolo); muchas, mala señal o el HC-06 a otros baudios |

## Pendientes e ideas

- **Mover el HC-06 a los pines 8 y 9** (dos cables) permitiría usar
  `AltSoftSerial`, que recibe por timer y no pierde bytes mientras transmite.
  El checksum ya tapa el problema, pero sería mejor no tenerlo.
- Que el modo noche sepa del sol, como las luces, en vez de una franja fija.
- Mostrar la cuenta regresiva del PC cuando el apagado sale de otro lado (HA,
  la voz, el HomeDeck): hoy el teclado solo avisa lo que pidió él.
