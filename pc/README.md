# pc/ — el PC de escritorio dentro del home-lab

`pc_agente.py` hace dos cosas desde el PC:

1. **Avisa si está encendido**, por MQTT con *Last Will*, para que HA y el
   HomeDeck lo sepan en segundos.
2. **Obedece órdenes**: apagar, cancelar el apagado y bloquear la sesión, sin
   levantarse del sillón.

Viene de `pc_presence.py`, que solo hacía lo primero.

## Por qué no por ping

Tras "Apagar", Windows (Inicio rápido + Wake-on-LAN) deja la placa de red
respondiendo pings varios minutos, así que un `binary_sensor` de tipo *ping*
tardaba ~13 min en marcar el PC como apagado. Con un **Last Will** el broker
publica `offline` en cuanto el PC se va de la red (~20 s en un corte duro, al
instante si el apagado es limpio). Además no depende de la IP del PC.

## Topics

| Topic | Dir | Qué |
|---|---|---|
| `labo/nodo/pc/estado` | → | `online` / `offline`, retenido, con Last Will |
| `labo/nodo/pc/cmd` | ← | `apagar` · `apagar:<segundos>` · `cancelar` · `bloquear` · `probar` |
| `labo/nodo/pc/ack` | → | confirmación: `apagar:ok`, `cancelar:error`, `desconocido:<lo que sea>` |
| `labo/nodo/pc/wol` | → | lo publica **HA**, no el agente: `enviado` · `encendido` · `sin_aviso` · `ya_encendido` (ver *Encenderlo*) |

`probar` no hace nada a propósito: sirve para verificar el camino completo
—reloj → broker → PC— **sin apagar el PC de verdad**. Es la forma de probar
esto sin quedarse sin máquina en el medio de la prueba.

## Encenderlo: Wake-on-LAN desde Home Assistant

El agente no puede prender el PC —si está apagado, no corre—, así que el
encendido lo hace **HA con un paquete mágico** (`script.encender_pc`). Se pide
de tres formas, y las tres terminan en ese script:

| Desde | Cómo |
|---|---|
| Panel | *Home-lab → Casa → PC escritorio → Encender PC* |
| Voz | *"prende el PC"*, *"enciende mi computador"*, *"despierta el pc"* |
| HomeDeck | herramienta **PC** → *Encender PC* (aparece donde va *Apagar PC* cuando el PC está apagado) |

El script cuenta lo que pasa en `labo/nodo/pc/wol`: `enviado`, y después
`encendido` o `sin_aviso` si a los 3 minutos el agente no apareció. Si el PC ya
estaba prendido contesta `ya_encendido` y no manda nada. Es lo que muestra el
HomeDeck, que así no da por hecho nada que no pasó.

> **`sin_aviso` no quiere decir que no prendió.** El agente arranca **al
> iniciar sesión** (acceso directo en *Inicio*) y este PC no tiene inicio de
> sesión automático: un PC que quedó en la pantalla de login está prendido y se
> sigue viendo apagado. Si no se ve ni la pantalla, el paquete no sirvió.

### Lo que tiene que estar configurado

- **Windows**, tarjeta *Realtek PCIe GbE* (`2C:F0:5D:DC:3E:83`): *Reactivar en
  Magic Packet* y *Activación con LAN de apagado* activados, e **Inicio rápido
  apagado**. Ya estaba así el 30-09-2026. Para revisarlo:

  ```powershell
  Get-NetAdapterAdvancedProperty -Name Ethernet | Where-Object DisplayName -match 'Magic|apagado'
  ```

- **BIOS**: *Wake on LAN* / *Power On By PCI-E* activado y *ErP* **desactivado**
  (con ErP la placa corta la corriente de la tarjeta de red al apagar).
- **HA con `--network host`**: el paquete es un broadcast a `192.168.1.255` y
  desde la red puente de Docker no saldría a la LAN.

### Cuándo no funciona

- **Después de un corte de luz**, muchas placas no despiertan hasta que el PC
  se prende a mano una vez. Pasa si el BIOS no guarda el estado de la tarjeta
  sin corriente.
- **Por WiFi**: solo sirve por cable. Este PC está por cable.
- **Si cambia la tarjeta de red** cambia la MAC, y hay que actualizarla en
  `script.encender_pc` ([`homeassistant/scripts.yaml`](../homeassistant/scripts.yaml)).

Desde fuera de la casa funciona igual (por Tailscale al panel o a la voz): el
paquete sale desde el servidor, que está dentro de la LAN.

Encender **no pide llave**: `labo/escena/set` sigue abierto a los clientes
anónimos. Despertar un PC no le cuesta nada a nadie, al revés que apagarlo.

## El apagado se puede programar

`apagar` usa los 20 segundos de `GRACIA_S`. `apagar:600` apaga dentro de diez
minutos: el número viaja en la propia orden y termina en `shutdown /s /t 600`,
así que **la cuenta la lleva Windows**. Sobrevive a que el reloj que la pidió se
reinicie o se quede sin red, y `cancelar` la aborta en cualquier momento.

Se acepta entre 5 segundos y una hora (`GRACIA_MIN` / `GRACIA_MAX`). Los límites
existen para que un número corrupto en el bus no se traduzca en un apagado
instantáneo ni en uno dentro de tres meses.

El ack sigue siendo `apagar:ok`, **sin** el número: hay automatizaciones de HA
enganchadas a ese texto exacto y el número no les aporta nada.

## El apagado tiene dos frenos

- **Confirmación en el HomeDeck** antes de mandar la orden. Desde el
  30-09-2026 esa confirmación es el propio dial del temporizador: para llegar
  al botón rojo hay que haber elegido cuándo.
- **La gracia** en el PC (20 s por defecto): Windows muestra su cartel y
  `cancelar` aborta el apagado.

### El cancelar puede llegar tarde

`cancelar` no siempre gana. Si el apagado ya pasó su punto de no retorno,
`shutdown /a` falla con el **código 1116** —"no se puede anular el apagado del
sistema porque no se estaba apagando"— y el agente responde `cancelar:error`.
El mismo código sale cuando no había ningún apagado pendiente, que es el caso
inofensivo y sirve para probar el camino sin arriesgar nada.

Un `cancelar:error` con una cuenta corriendo significa **el PC se va a apagar
igual**. El HomeDeck lo muestra desde el 30-09-2026: sigue con la cuenta y el
anillo, y avisa "No se pudo cancelar". Antes no procesaba ese ack y lo
terminaba mostrando como "El PC no contestó", que era justo al revés —el PC
contestaba, y contestaba que no podía—. Ese malentendido es el que hizo creer
durante una semana que había un cancelar roto; el detalle está en
[`../RETOMAR-EN-EL-PC.md`](../RETOMAR-EN-EL-PC.md).

No es paranoia: el HomeDeck es una pantalla táctil que vive sobre el escritorio,
y un roce no puede costarte lo que estabas haciendo.

Y desde el 21-09-2026 hay un tercer aviso, esta vez visual: al arrancar la
cuenta, la tira LED del escritorio se pone **roja parpadeando** como una
baliza, y vuelve a como estaba si se cancela (`script.sirena_apagado` en
[`homeassistant/`](../homeassistant/README.md)).

> Si cambiás `GRACIA_S`, cambiá también las vueltas del parpadeo: son 24 de
> 0,8 s para quedar apenas por debajo de los 20 segundos. Es el único número
> que vive en dos lados.

## Instalar en un PC (el de escritorio, por ejemplo)

Ese PC no tiene el repo, así que los dos archivos se bajan **del propio
servidor**: viven en la carpeta `www` de Home Assistant, que se sirve en
`/local/` sin pedir credenciales dentro de la LAN.

En **ese** PC, PowerShell normal (sin administrador):

```powershell
cd $env:USERPROFILE\Downloads
iwr http://192.168.1.104:8123/local/homelab/pc_agente.py -OutFile pc_agente.py -UseBasicParsing
iwr http://192.168.1.104:8123/local/homelab/instalar.ps1 -OutFile instalar.ps1 -UseBasicParsing
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1
```

`instalar.ps1` hace el resto: verifica Python (y dice cómo instalarlo si falta),
instala `paho-mqtt`, copia el agente a `%LOCALAPPDATA%\homelab`, **pregunta las
credenciales del broker**, crea el acceso directo en la carpeta de Inicio, lo
arranca y comprueba que el broker responda. Correrlo dos veces no duplica nada
(y si las credenciales ya estaban, no las vuelve a pedir).

**Una máquina más** lleva su propia identidad, para que no se pisen entre ellas:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1 -Nodo note -Nombre "Note"
```

El nodo `pc` conserva el `unique_id` histórico (`pc_escritorio`) para no romper
la automatización del apagado de la TV, que ya apunta a
`binary_sensor.pc_escritorio`.

Para republicar los archivos tras editarlos, desde el equipo que tiene el repo:

```bash
scp pc/pc_agente.py pc/instalar.ps1 homelab:/home/macmini/homelab/ha-config/www/homelab/
```

> La carpeta `/local/` de HA **no pide autenticación**. Sirve para archivos como
> estos, que no llevan secretos (solo la IP del broker); nunca para credenciales.

### El instalador pregunta en qué máquina está

Antes de tocar nada muestra el nombre del equipo y pide confirmación. Parece
exceso de celo para un script que se corre tres veces en la vida, pero **dos
equipos con el mismo `--nodo` comparten el topic de órdenes**: los dos escuchan
`apagar` y los dos se apagan. Ya pasó dos veces.

La segunda fue de manual: las instrucciones venían en un bloque de comandos con
botón de ejecutar, y se corrieron en el equipo desde el que se estaba
escribiendo en vez del de destino. El notebook quedó anunciándose como *PC
escritorio* y fue el que se apagó al probar el botón.

Si no hay nadie que conteste —corrido desde otro script— `Read-Host` devuelve
vacío y se cancela. El default es no instalar.

### Por qué así y no de otra forma

- **Dejar el `.py` suelto en la carpeta de Inicio no funciona** de forma
  confiable: depende de con qué programa esté asociada la extensión, y si abre
  con `python.exe` aparece una consola negra en cada arranque. El acceso directo
  apunta a `pythonw.exe` (sin ventana) con rutas absolutas.
- **Tarea programada al inicio de sesión**: sería más prolijo, pero
  `schtasks /Create` pide permisos de administrador en este equipo.
- Si algún día no arranca, revisar *Administrador de tareas → Inicio*: Windows
  guarda ahí un interruptor por aplicación y puede haberla deshabilitado sola
  (el instalador lo corrige si lo encuentra así).
- **`instalar.ps1` va en UTF-8 CON BOM.** PowerShell 5.1 lee los `.ps1` sin BOM
  como ANSI: los acentos se rompen y, peor, el último byte del guion largo cae
  justo en el código de una comilla y parte las cadenas. El error que da es
  "falta el terminador de cadena", señalando una línea que se ve perfecta.

## El log del agente

`pythonw.exe` no tiene consola, así que **todo lo que el agente imprime se
pierde**. Cuando algo sale raro —una orden que no llega, un apagado que no se
cancela— no queda ni una línea que mirar y hay que reproducirlo a ciegas.

Desde el 21-09-2026 escribe en `%LOCALAPPDATA%\homelab\agente.log`, con la
hora de cada orden recibida, **el comando exacto que ejecutó, su código de
salida y lo que contestó Windows**:

```
2026-09-21 22:57:45 orden recibida: apagar
2026-09-21 22:57:45 apagar: shutdown /s /t 20 /c ... -> codigo 0
2026-09-21 22:57:50 orden recibida: cancelar
2026-09-21 22:57:50 cancelar: shutdown /a -> codigo 0
```

Eso importa porque `shutdown.exe` explica sus negativas por ahí —*"no hay
ningún apagado en curso"*, *"ya hay un apagado programado"*— y antes se
descartaban: el código corría con `check=True` y sin capturar la salida, así
que un fallo llegaba como una excepción sin detalle y un éxito no dejaba nada.

Se trunca solo al pasar los 200 KB. Para verlo:

```powershell
Get-Content "$env:LOCALAPPDATA\homelab\agente.log" -Tail 30
```

Y para contrastarlo con lo que dice Windows —quién pidió el apagado, con cuánto
aviso, y si llegó a completarse:

```powershell
Get-WinEvent -FilterHashtable @{LogName='System'; Id=1074,6006,6008} -MaxEvents 5 |
  Format-List TimeCreated, Message
```

## En Home Assistant

Aparece solo (MQTT Discovery), sin tocar YAML: el dispositivo **PC escritorio**
con la conectividad y tres botones — *Apagar*, *Cancelar apagado* y *Bloquear*.
Los botones se marcan no disponibles cuando el PC está apagado.

Para encenderlo está `script.encender_pc`, que no es parte del discovery: vive
en [`homeassistant/scripts.yaml`](../homeassistant/scripts.yaml).

## Seguridad

`labo/nodo/pc/cmd` es **el único topic del home-lab que pide credenciales**. El
ACL del broker se las niega a los clientes anónimos, así que sin usuario y clave
este agente arranca igual y sigue anunciando presencia, pero no recibe órdenes.
El síntoma es **silencio, no un error**: el broker acepta la suscripción y
después no le entrega nada.

Las luces siguen abiertas a cualquiera en la LAN, y es a propósito: el peor caso
ahí es quedarse a oscuras. Apagar un PC cuesta lo que estuvieras haciendo, y eso
merece una llave. El razonamiento completo está en
[`mosquitto/README.md`](../mosquitto/README.md).

`instalar.ps1` pregunta el usuario y la clave y los deja en
`%LOCALAPPDATA%\homelab\mqtt.env`. Nunca van en el repo ni por línea de
comandos, que se ve entera en el Administrador de tareas. El agente también las
toma de `HOMELAB_MQTT_USER` / `HOMELAB_MQTT_PASS` si están en el entorno.

Para cambiarlas: borrar `mqtt.env` y volver a correr el instalador.
