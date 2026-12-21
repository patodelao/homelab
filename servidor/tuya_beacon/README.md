# tuya_beacon/ — la ampolleta solo-Bluetooth (Tuya Beacon Mesh)

Puente para las ampolletas Smart Life **sin WiFi**, que la app maneja solo por
Bluetooth. La expone como **luz en Home Assistant** (encendido, brillo, blanco
cálido/frío y color) por MQTT Discovery, igual que los puentes de [`tuya/`](../tuya/README.md)
y la tira de [`led/`](../led/led_ble.py).

| Dispositivo | Servicio | Entidad en HA | Nodo |
|---|---|---|---|
| Ampolleta "8003 pwmRGBCW", en la lámpara de escritorio | `homelab-beacon@luz_bt` | `light.luz_bluetooth` ("Lámpara") | `0003` |

## La lámpara: ampolleta y relé como una sola luz

Desde el 21-12-2026 la ampolleta va en la **lámpara de escritorio**, enchufada
al relé ESP-01 (`labo/nodo/rele`). En la otra punta de la pieza el servidor la
oía a -72 dBm y muchas órdenes no le llegaban; al lado del servidor, sí.

Con `TB_RELE=labo/nodo/rele` en el `.env`, el puente maneja las dos cosas como
**una sola luz**, `light.luz_bluetooth`:

- **Apagar es solo por Bluetooth: el relé queda cerrado.** Cortarle la
  corriente a cada rato puede resetear la ampolleta. El relé lo abren y
  cierran solo REL, el "Interruptor lámpara" de HA y el HomeDeck, y el nodo
  arranca cerrado (`POWER_ON_STATE = 1`).
- **Si el relé vuelve** (corte de luz, reinicio del nodo o del puente), la
  ampolleta pudo prenderse sola con la corriente: el puente le repone lo que
  tenía, y si estaba apagada la apaga. Los ecos del relé se cuentan orden por
  orden (`Ecos`): uno que llega tarde, después de otra orden nuestra, se
  ignora.
- **Prender cierra el relé si estaba abierto** y avisa al tiro que la lámpara está prendida
  (HA y el teclado lo ven de inmediato: antes tardaba ~6 s y un segundo toque
  a LAM la volvía a prender). A los `TB_ARRANQUE_S` (2 s), cuando la ampolleta
  ya arrancó, le manda el estado entero, dos veces (no hay acuse). Esa espera
  no traba nada: un apagado en medio se cumple en el acto.
- **Si otro prende el relé** (el HomeDeck, `light.lampara_escritorio`, el
  botón), el puente lo ve en `labo/nodo/rele/state` y la deja en blanco igual.
- **Prender sin pedir color es siempre blanco**: el último blanco que tuvo
  (brillo y temperatura, guardados en el estado como `blanco_brillo` y
  `blanco_temp`). Los colores son de las escenas o a mano, y se pierden al
  apagar. Es `aplicar()` en `tuya_beacon_luz.py`, con sus pruebas.
- Sin `TB_RELE`, el puente es como antes: solo Bluetooth.

## Cómo funciona, y en qué se diferencia de la tira

La tira LED se **conecta** por BLE (GATT) y el puente le escribe. Esta ampolleta
no acepta conexiones: habla **Tuya Beacon Mesh "P2"**. La app le manda cada
orden como un **anuncio BLE cifrado**, y ella no contesta nunca. El servidor
emite esos mismos anuncios por HCI crudo. De ahí salen tres límites:

- **HA muestra lo último que se mandó, no el estado real.** Si alguien usa la
  app o el interruptor de pared, HA no se entera.
- **No hay forma de saber si la ampolleta está energizada.** *No disponible* en
  HA quiere decir que la radio del servidor rechazó la orden, no que la
  ampolleta no escuchó.
- **Cada orden lleva una secuencia de 2 bytes que tiene que crecer.** Si un
  número no es mayor que el último, la ampolleta ignora la orden sin avisar. El
  puente la guarda en disco antes de emitir. El tope es 65535; al llegar
  hay que volver a emparejar y capturar.

Alcance medido el 19-12-2026, desde el lugar del servidor hasta el otro lado de
la pieza: el servidor la escucha a **-72 dBm** y la apaga y la prende sin fallar.

## Archivos

| Archivo | Qué es |
|---|---|
| `tuya_beacon_luz.py` | El puente MQTT → ampolleta. |
| `beacon_p2.py` | El protocolo (XXTEA, CRC-8, armado del anuncio) y la radio HCI. Viene de [tuya-beacon-linux](https://github.com/oLucasAguilar/tuya-beacon-linux), con un cambio: anuncios **no conectables** (ver abajo). Licencias en [`LICENCIAS.md`](LICENCIAS.md). |
| `importar_claves.py` | Arma `~/homelab/tuya-beacon-<slug>.env` con las claves que dejó tuya-beacon-linux. |
| `alcance_ble.py` | Mide si el servidor oye una ampolleta BLE y si conecta (sirve también para otros aparatos). |
| `test_beacon.py` | Pruebas sin radio: `cd servidor/tuya_beacon && python3 -m unittest test_beacon`. |
| `tuya-beacon.env.example` | Plantilla del `.env` (el real nunca va al repo). |

## Sumar una ampolleta (o rehacer las claves)

Las claves son dos: la **localKey** de la ampolleta (está en la nube de Tuya) y
la **beaconKey** de tu red (se saca de dos órdenes reales de la app). Las saca
[tuya-beacon-linux](https://github.com/oLucasAguilar/tuya-beacon-linux), que
está clonado en `~/tuya-beacon-linux` del servidor.

1. Emparejar la ampolleta en Smart Life (por Bluetooth). Dejar el celular cerca.
2. Escuchar un apagado y un encendido hechos desde la app:
   ```bash
   cd ~/tuya-beacon-linux && sudo bin/tuya-beacon capture 90
   ```
3. Sacar la localKey. Pide el *User Code* (Smart Life → Yo → Configuración →
   Cuenta y seguridad) y muestra un QR que se escanea desde Smart Life. La app
   lo muestra como "Home Assistant":
   ```bash
   bin/tuya-beacon login
   ```
   Si tienes vigente la suscripción a IoT Core de Tuya, sirve también
   `tinytuya wizard` y después `bin/tuya-beacon derive <localKey>`.
4. Armar el `.env` y arrancar el puente:
   ```bash
   python3 ~/homelab/importar_claves.py luz_bt "Luz Bluetooth"
   sudo systemctl enable --now homelab-beacon@luz_bt
   ```

**Si se vuelve a emparejar la ampolleta, las dos claves cambian:** hay que
repetir los pasos 2 a 4. El síntoma es que HA la muestra disponible pero la
ampolleta no obedece.

## Comandos

| Para | Comando |
|---|---|
| El log | `ssh homelab journalctl -u homelab-beacon@luz_bt -n 30 -o cat` |
| Prender o apagar a mano | `ssh homelab mosquitto_pub -h 127.0.0.1 -t labo/actuador/luz_bt/set -m '{"state":"OFF"}'` |
| Reiniciar | `ssh homelab sudo systemctl restart homelab-beacon@luz_bt` |
| Desplegar el puente editado | `scp servidor/tuya_beacon/{tuya_beacon_luz,beacon_p2}.py homelab:/home/macmini/homelab/` y reiniciar |

## Lo que aprendimos (gotchas)

- **Parecía fuera de alcance, pero no anuncia como Tuya BLE.** El escaneo normal
  (bleak) buscaba el fabricante `0x07D0` o los servicios `0xA201`/`0xFD50` y no
  encontró nada. La ampolleta emite `ADV_NONCONN_IND`, con sus datos disfrazados
  de lista de UUID de 16 bits (`0x0388, 0x7bef, …`). Dentro va su propia MAC,
  rellenada con `0x20`. Se encontró comparando capturas de `btmon` con la
  ampolleta sin emparejar.
- **El Broadcom del Mac no deja emitir anuncios conectables** mientras mantiene
  conectados la tira (LE) y el teclado (clásico): `LE Set Advertise Enable`
  responde `status 0xc` (*Command Disallowed*). Por eso `beacon_p2.py` emite
  `ADV_NONCONN_IND` cada 100 ms, el mínimo que permite BT 4.0 para ese tipo. A
  la ampolleta le da lo mismo.
- **Y tampoco deja volver a encender un anuncio que ya está andando** (otra vez
  `0xc`). Una orden de varios bloques (prender + modo + brillo + temperatura)
  fallaba desde el segundo bloque: el apagado, de un solo bloque, andaba, y el
  blanco cálido no. Ahora se enciende una vez y después solo se cambian los
  datos. tuya-beacon-linux tiene el mismo problema en `bright`, `temp` y
  `color` con este adaptador.
- **El anuncio tiene que empezar con `02 01 06`** (Flags), o la ampolleta lo
  ignora. Lo documenta tuya-beacon-linux.
- **No hay que prender y apagar la ampolleta varias veces seguidas en la pared:**
  así se resetea, y se pierde el emparejamiento.
