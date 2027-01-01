# pc/ — el PC de escritorio dentro del home-lab

`pc_agente.py` hace cuatro cosas desde el PC:

1. **Avisa si está encendido**, por MQTT con *Last Will*, para que HA y el
   HomeDeck lo sepan en segundos.
2. **Obedece órdenes**: apagar, cancelar el apagado, bloquear la sesión y las
   teclas multimedia (volumen, pausa, pista), sin levantarse del sillón.
3. **Mide sus recursos** —lo del Administrador de tareas, más los FPS— cuando
   el HomeDeck los mira (ver *El monitor de recursos*).
4. **Avisa qué juego está al frente**, para el modo juego: la tira LED se pone
   morada y el HomeDeck abre Rendimiento solo (ver *El modo juego*).

Al lado, y aparte del agente, `respaldo_obsidian.py` respalda cada día las
bóvedas de Obsidian (ver *El respaldo de Obsidian*).

Viene de `pc_presence.py`, que solo hacía lo primero.

| Archivo | Qué es | Cómo llega al PC |
|---|---|---|
| `pc_agente.py` | el agente | `instalar.ps1`, **sin** administrador: lo copia a `%LOCALAPPDATA%\homelab` y deja un acceso directo en *Inicio* |
| `guardia.py`, `desbloquear.cmd`, `desbloquear-tarea.xml` | entrar solo a la sesión al encenderlo, y desbloquearla | `instalar-inicio.ps1`, **como** administrador |
| `respaldo_obsidian.py` | el respaldo diario de las bóvedas | `instalar-respaldo.ps1`, sin administrador |
| `estado.ps1` | qué hay instalado, si es lo del repo, qué dice el log | no se instala: se corre desde aquí |
| `verificar.py` | prueba el camino entero (broker → PC → respuesta) sin apagar nada | ídem |
| [`RECUPERAR.md`](RECUPERAR.md) | volver a armar el PC después de formatearlo | |

**Nada de esto se actualiza solo.** El agente que corre es la copia de
`%LOCALAPPDATA%\homelab`, no el archivo del repo: un `git pull` no cambia nada
hasta que se vuelve a correr el instalador.

## Comandos

En una PowerShell **normal** (Win+X → *Terminal*), nunca en la terminal de la
app de Claude (ver *Instalar el agente*), y desde esta carpeta:

```powershell
cd $env:USERPROFILE\repos\homelab\pc
```

| Para | Comando |
|---|---|
| ¿Qué hay instalado? ¿Está al día? | `powershell -ExecutionPolicy Bypass -File .\estado.ps1` |
| Actualizar el agente | `powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1` y contestar `s` |
| ¿Obedece? | `py verificar.py` (manda `probar`, que no apaga nada) |
| El log | `Get-Content "$env:LOCALAPPDATA\homelab\agente.log" -Tail 30` (con `-Wait`, en vivo) |
| Actualizar el guardia o el desbloqueo | como administrador: `powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar-inicio.ps1` |
| Actualizar el respaldo de Obsidian | `powershell -ExecutionPolicy Bypass -File .\instalar-respaldo.ps1` |

Reiniciarlo sin reinstalar, verlo con consola o mirarlo desde el servidor:
[`COMANDOS.md`](../COMANDOS.md#el-pc).

### Después de un `git pull`

1. Ver si el pull tocó esta carpeta (las comillas de `'HEAD@{1}'` hacen falta
   en PowerShell):

   ```powershell
   git diff --stat 'HEAD@{1}' HEAD -- .
   ```

2. Según qué archivo cambió:

   | Cambió | Correr |
   |---|---|
   | `pc_agente.py` o `instalar.ps1` | `.\instalar.ps1` (sin administrador). No vuelve a pedir la clave del broker si ya estaba |
   | `guardia.py`, `instalar-inicio.ps1` o `desbloquear*` | `.\instalar-inicio.ps1` como administrador (pide la contraseña de la cuenta); solo la tarea de desbloqueo: `-SoloDesbloqueo` |
   | `respaldo_obsidian.py` o `instalar-respaldo.ps1` | `.\instalar-respaldo.ps1` (lo que ya existe no lo pisa) |
   | `estado.ps1`, `verificar.py`, un README | nada: se usan desde el repo |

3. Comprobar: `estado.ps1` no tiene que marcar nada con `!!`, y `py verificar.py`
   tiene que pasar los tres pasos. Desde cualquier máquina, la versión que
   anuncia el agente tiene que ser la de `VERSION` en `pc_agente.py`:

   ```powershell
   ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 3 -t labo/nodo/pc/version
   ```

## Si algo no anda

| Síntoma | Por qué suele ser | Qué hacer |
|---|---|---|
| `estado.ps1` dice `repo ... / instalado ...` | se hizo `git pull` y no se reinstaló | `.\instalar.ps1` |
| `estado.ps1` dice que el agente *arrancó antes de que se copiara el archivo* | se copió, pero sigue corriendo el viejo | `.\instalar.ps1` (cierra el que corre y arranca el nuevo) |
| El teclado dice *Ag. viejo*, o el ack es `desconocido:<orden>` | corre un agente anterior a esa orden | lo mismo |
| Se ve encendido pero no obedece, y `verificar.py` falla en el tercer paso | falta `mqtt.env` (el broker no da error: calla), o corren dos agentes y se echan entre ellos | `estado.ps1` dice cuál; `.\instalar.ps1` arregla las dos |
| Se instaló y todo sigue igual | se instaló desde la terminal de la app de Claude, y fue a parar a su copia privada (desde el 23-11-2026 los instaladores se niegan, pero una copia vieja puede seguir ahí) | `estado.ps1` lo avisa; instalar desde una PowerShell normal |
| El instalador dice *Esto corre dentro de la app de Claude* | se lanzó desde la terminal de la app (o con su botón *Run*) | abrir una PowerShell con Win+X → *Terminal* y pegar el comando que muestra |
| No arrancó con Windows | Inicio lo deshabilitó, o se cayó al arrancar | `estado.ps1`; el motivo queda en `agente.log` (o en `%TEMP%\homelab-agente.log`) |
| `agente.log` dice `guardia: BLOQUEA - firma invalida` | las tres copias de `permiso.key` no son la misma | comparar las huellas (ver *Entrar a la sesión*) |
| *Encender PC* termina en `sin_aviso` | quedó en la pantalla de login, o el paquete mágico no lo despertó | ver *Encenderlo* |
| Rendimiento dice *abre RTSS* | RTSS cerrado: sin él no hay FPS ni modo juego | ver *Los FPS: RTSS* |
| Rendimiento sin disco, red o procesos | falta un contador de Windows | `agente.log` dice `monitor: sin contador para ...` |

### Lo que ya pasó

- **09-10-2026: el agente que arrancó con Windows respondía como la versión
  vieja** (`desconocido:volumen+`) y no escribía su `agente.log`, aunque el
  archivo era el nuevo. Relanzado desde el mismo acceso directo de Inicio
  anduvo bien. Era la copia privada de la app de Claude (ver *Instalar el
  agente*): el agente "instalado" desde su terminal nunca llegó a la carpeta
  real. El puente del teclado lo deja en su log (`el agente del PC es el ...`)
  y el teclado dice *Ag. viejo*.
- **13-10-2026: directamente no arrancó.** El servidor estaba apagado al
  iniciar sesión, `connect()` lanzó `TimeoutError` y el agente murió sin dejar
  nada (con `pythonw` no hay consola). Desde la versión `2026-10-13` conecta con
  `connect_async()` y reintenta hasta que el broker aparezca; si algo lo hace
  caer, el error queda en `agente.log` (o en `%TEMP%\homelab-agente.log` si ese
  no se puede escribir), y al arrancar anota su PID y su Python.
- **30-09 al 14-10-2026: todo encendido desde el HomeDeck terminaba en
  `BLOQUEA - firma invalida`.** Dos `permiso.key` distintas, por lo mismo: ver
  *Entrar a la sesión*.
- **22 al 23-11-2026: después de un `git pull` siguió corriendo la
  `2026-11-01b`.** El pull trae el archivo al repo, no a `%LOCALAPPDATA%`. De
  ahí salió `estado.ps1`.

## Instalar el agente

Desde el 20-11-2026 el PC tiene el repo (`%USERPROFILE%\repos\homelab`), así
que se instala desde ahí. En una PowerShell normal, **sin** administrador:

```powershell
cd $env:USERPROFILE\repos\homelab\pc
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1
```

Es el mismo comando para instalar de cero y para actualizar después de un
`git pull`.

> **Desde una PowerShell normal, nunca desde la terminal de la app de Claude.**
> La app de escritorio de Claude es una app empaquetada (MSIX), y Windows le da
> una **copia privada de `%LOCALAPPDATA%`** (`AppData\Local\Packages\Claude_*\LocalCache\Local`):
> lo que se copia desde ahí no llega a la carpeta real, que es la que usa el
> acceso directo de Inicio. Además, un agente arrancado desde ahí muere cuando
> la app se cierra o se actualiza. Pasó del 09 al 13-10-2026: el agente
> "instalado" nunca llegó a la carpeta real, al arrancar Windows corría el del
> 30-09 (que no entiende las teclas multimedia nuevas), y el log que se leía
> desde Claude era el de la copia privada.
>
> Se volvió a comprobar el 23-11-2026: un archivo escrito en `%LOCALAPPDATA%`
> desde esa terminal aparece en la copia privada. **Para mirar sirve** (leer la
> carpeta real anda, y `estado.ps1` se puede correr desde ahí); para instalar,
> arrancar o borrar, no. `estado.ps1` avisa si encuentra la copia privada.
>
> **Desde ese día los tres instaladores se niegan solos**: si encuentran
> `claude*.exe` entre los procesos padre, dicen dónde correrlos y salen antes
> de escribir nada (antes incluso del log de `instalar-inicio.ps1`).

`instalar.ps1` verifica Python (y dice cómo instalarlo si falta),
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

### En una máquina sin el repo

Los dos archivos se bajan **del propio servidor**: viven en la carpeta `www`
de Home Assistant, que se sirve en `/local/` sin pedir credenciales dentro de
la LAN. En **esa** máquina, PowerShell normal (sin administrador):

```powershell
cd $env:USERPROFILE\Downloads
iwr http://192.168.1.104:8123/local/homelab/pc_agente.py -OutFile pc_agente.py -UseBasicParsing
iwr http://192.168.1.104:8123/local/homelab/instalar.ps1 -OutFile instalar.ps1 -UseBasicParsing
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1
```

Esa copia **no se actualiza sola** (y `desplegar.sh` no la mira). Para
republicarla tras cambiar el agente, desde el equipo que tiene el repo:

```powershell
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
| `labo/nodo/pc/version` | → | la `VERSION` del agente que corre, retenida. Es la forma de saber, desde afuera, si el que corre es el del repo |
| `labo/nodo/pc/pantallas` | → | los monitores conectados, por su código EDID, retenido (ver *Las pantallas*) |
| `labo/nodo/pc/cmd` | ← | `apagar` · `apagar:<segundos>` · `cancelar` · `bloquear` · `probar` · multimedia: `volumen+` · `volumen-` · `silencio` · `play` · `siguiente` · `anterior` · flechas: `arriba` · `abajo` · `izquierda` · `derecha` · letras: `pantalla` (F) · `subtitulos` (C) |
| `labo/nodo/pc/imagen` | → | `ON` si Windows manda imagen a las pantallas, `OFF` si las apagó por inactividad (retenido). Con esto el MK-16 prende la Samsung |
| `labo/nodo/pc/bloqueado` | → | `ON` si la sesión está bloqueada, `OFF` si no (retenido; `binary_sensor.pc_escritorio_bloqueado`) |
| `labo/nodo/pc/desbloquear` | ← | pedido **firmado** `<epoch>:<hmac>` para desbloquear (como el permiso de entrada, con el texto `pc:desbloquear:<epoch>`) |
| `labo/nodo/pc/ack` | → | confirmación: `apagar:ok`, `cancelar:error`, `desconocido:<lo que sea>` |
| `labo/nodo/pc/apagado` | → | la cuenta de un apagado en curso, `<epoch en que se apaga>:<gracia>`, retenido; vacío si no hay. La usa el HomeDeck para mostrar una cuenta que no pidió él (ver [`firmware/homedeck`](../firmware/homedeck/README.md#un-apagado-que-no-salió-del-reloj)) |
| `labo/nodo/pc/permiso` | ← | permiso firmado para entrar a la sesión: lo publica el **HomeDeck**, retenido; lo consume `guardia.py` |
| `labo/nodo/pc/wol` | → | lo publica **HA**, no el agente: `enviado` · `encendido` · `sin_aviso` · `ya_encendido` (ver *Encenderlo*) |
| `labo/nodo/pc/monitor/ver` | ← | "alguien está mirando": lo manda el **HomeDeck** cada 5 s con la pantalla Rendimiento abierta (ver *El monitor de recursos*) |
| `labo/nodo/pc/monitor` | → | lo del Administrador de tareas más los FPS, en JSON, una vez por segundo mientras alguien mira |
| `labo/nodo/pc/juego` | → | el juego al frente (`StardewModdingAPI`) o `ninguno`, retenido. De ahí sale `binary_sensor.pc_escritorio_jugando` (ver *El modo juego*) |

`probar` no hace nada a propósito: sirve para verificar el camino completo
—reloj → broker → PC— **sin apagar el PC de verdad**. Es la forma de probar
esto sin quedarse sin máquina en el medio de la prueba.

### Las teclas multimedia y las flechas

Desde el 06-10-2026 el agente **aprieta** teclas multimedia, flechas y, desde
el 09-10-2026 (`VERSION = "2026-10-09"`), la F y la C de los reproductores,
como si vinieran de un teclado que las tiene (`keybd_event`, sin
dependencias). Flechas y letras van a la ventana que tenga el foco, igual que
las de un teclado de verdad. Las multimedia y las flechas se mandan como
teclas "extendidas" y las letras no: una letra marcada así a veces llega
como otra cosa.

Funcionan porque el agente corre en la sesión del usuario, que es donde las
escucha el reproductor que esté sonando. Las usa el **MK-16** en su modo
*Media* ([`servidor/teclado/`](../servidor/teclado/README.md)).

Van por el mismo topic con llave que el apagado: el ACL ya lo protegía, y
subirle el volumen a alguien a las 3 de la mañana tampoco es una travesura. Un
agente anterior contesta `desconocido:volumen+`, y el teclado lo muestra como
*Ag. viejo* en vez de culpar a la red. Probado: `volumen+:ok`, `volumen-:ok`,
`izquierda:ok`, `derecha:ok`.

### Las pantallas

Desde el 14-10-2026 el agente publica retenido en `labo/nodo/pc/pantallas` qué
monitores tiene conectados, por el código de su EDID (`GSM5C1A,SAM0AD2`). Una
salida va a un switch HDMI de botón (Samsung o Sony), y lo que aparece ahí es
su posición, esté la tele prendida o no. El puente del teclado lo usa para
prender solo la tele que va a recibir la imagen. Se mira cada 5 s con
`EnumDisplayDevices` (sin lanzar procesos) y se anota en `agente.log` cada
cambio.

## El monitor de recursos

Desde la versión `2026-10-28` el agente mide lo que muestra el Administrador de
tareas, más los FPS, para la pantalla **Rendimiento** del HomeDeck (se abre
tocando la ficha de **PC**, ver [`firmware/homedeck/README.md`](../firmware/homedeck/README.md#rendimiento-el-monitor-del-pc)).

**Solo mide si alguien mira.** El reloj publica `labo/nodo/pc/monitor/ver` cada
5 s mientras la pantalla está abierta; el agente mide y publica
`labo/nodo/pc/monitor` una vez por segundo hasta 12 s después del último aviso
(`MON_PASO_S`, `MON_MIRANDO_S`), y después se queda quieto. Medir cuesta unos
20 ms por vuelta, y nadie mira el monitor el 99 % del tiempo.

```json
{"cpu":37,"cpu_mhz":4520,"procesos":287,"ram":58,"ram_usada":18.4,"ram_total":31.9,
 "disco":6,"red_rx":2875000,"red_tx":51000,"gpu_nombre":"GeForce RTX 4070",
 "vram_total":12.0,"vram":7.6,"gpu":97,"gpu_temp":68,"rtss":true,"fps":144,
 "app":"Cyberpunk2077","encendido_min":312}
```

Lo que no se pudo medir **no viene** (no viene como cero): el reloj muestra `--`.

| Dato | De dónde sale |
|---|---|
| `cpu`, `cpu_mhz` | Contadores de rendimiento (PDH): `% Processor Utility`, el mismo número del Administrador de tareas, y la frecuencia real |
| `ram`, `ram_usada`, `ram_total` | `GlobalMemoryStatusEx` (en uso = total − disponible), en GB |
| `disco` | `IOCTL_DISK_PERFORMANCE` a cada `PhysicalDriveN` (sin permisos, no pide administrador): tiempo activo del disco más ocupado, 1 − inactivo / transcurrido |
| `red_rx`, `red_tx` | `GetIfTable2`: bytes/s de la interfaz con más tráfico. Sumarlas contaría dos veces lo que pasa por un adaptador virtual (WSL, Hyper-V) o por las capas de filtro que Windows lista aparte |
| `gpu` | PDH `GPU Engine`: como el Administrador de tareas, se suma por motor (3D, copia, video...) lo de todos los procesos, y vale el motor más cargado |
| `gpu_nombre`, `vram_total` | DXGI: la GPU con más memoria propia (en un PC con tarjeta, la de los juegos y no la integrada). El nombre va sin la marca ni los *(R)* |
| `vram` | PDH `GPU Adapter Memory`: memoria dedicada en uso, en GB |
| `gpu_temp` | D3DKMT, lo que usa el Administrador de tareas (drivers WDDM 2.4 o más nuevos). Si el driver no la da y hay `nvidia-smi`, de ahí, cada 3 s |
| `fps`, `app`, `rtss` | RTSS (ver abajo) |
| `procesos`, `encendido_min` | `EnumProcesses` y `GetTickCount64` |

Todo con `ctypes`, **sin dependencias nuevas ni administrador**. Probado el
28-10-2026 en el notebook (Intel UHD, sin RTSS): todo mide salvo la temperatura
de la GPU, que una integrada no informa. La lectura de RTSS se probó contra una
memoria compartida armada a mano con su formato.

> **Disco, red y procesos no van por PDH** (desde la `2026-10-29`). Sus
> contadores son de la familia antigua (*perflib*), y en el PC de escritorio
> no existían: la `2026-10-28` mandaba CPU, GPU y memoria, pero ni disco, ni
> red, ni procesos (ni siquiera `\System\Processes`, que es un simple conteo).
> Los de CPU y GPU son de la familia nueva y ahí sí estaban. Esos contadores
> los apagan algunos "optimizadores" para juegos, o se corrompen (`lodctr /R`
> como administrador los reconstruye). Preguntarle directo a Windows, como el
> Administrador de tareas, no depende de ellos. Si falta un contador de los que
> quedan, el agente lo anota en `agente.log` al abrir el monitor
> (`monitor: sin contador para ...`).

### Los FPS: RTSS

Windows no cuenta los FPS de un juego en ningún contador. Los cuenta **RTSS**
(RivaTuner Statistics Server, el que viene con MSI Afterburner o suelto, gratis),
que se engancha a cada juego y deja la cuenta en una memoria compartida
(`RTSSSharedMemoryV2`) que cualquiera puede leer. El agente lee ahí la entrada
del proceso de la **ventana que está al frente**: cuadros dividido por el
periodo que midió RTSS.

- Con RTSS cerrado: `"rtss": false` y el reloj dice *abre RTSS*.
- Con RTSS abierto y nada al frente que cuente (el escritorio, un navegador si
  RTSS no lo engancha): sin `fps`, y el reloj dice *sin juego al frente*.

RTSS tiene que estar abierto mientras se juega. **Que arranque con Windows**
no sale de dejarlo en la carpeta de Inicio: RTSS pide administrador, y Windows
no abre así los programas elevados (los bloquea sin avisar). Lo que funciona,
igual que el *Start with Windows* de MSI Afterburner, es una tarea programada
al iniciar sesión con permisos altos. En el escritorio se creó así el
29-10-2026, desde una PowerShell **como administrador**:

```powershell
$rtss    = "${env:ProgramFiles(x86)}\RivaTuner Statistics Server\RTSS.exe"
$accion  = New-ScheduledTaskAction -Execute $rtss
$inicio  = New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME
$quien   = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Highest
$ajustes = New-ScheduledTaskSettingsSet -ExecutionTimeLimit 0 -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
Register-ScheduledTask -TaskName "RTSS" -Action $accion -Trigger $inicio -Principal $quien -Settings $ajustes
Start-ScheduledTask -TaskName "RTSS"
```

`-ExecutionTimeLimit 0` importa: sin eso, Windows mata la tarea a los 3 días.
Con Afterburner instalado basta su *Start with Windows*, que abre RTSS.

> El nombre de la app es el del ejecutable del juego (`Cyberpunk2077`), y solo
> sale cuando RTSS le cuenta FPS. El monitor no publica qué ventana tienes al
> frente en otro caso: el bus lo lee cualquiera en la LAN.

## El modo juego

Desde la versión `2026-11-01`, mientras hay un juego al frente:

- la **tira LED** del escritorio se pone **morada**, y al terminar vuelve a como
  estaba (automatización `pc_modo_juego` en HA, con la misma foto de
  `scene.create` que la sirena del apagado);
- el **HomeDeck abre Rendimiento solo**, si estaba en reposo, en el menú o con
  la pantalla apagada, y vuelve al reposo cuando el juego termina. Si estabas
  usando otra herramienta, no te la quita;
- los **avisos que no son críticos** van solo al historial del HomeDeck, como en
  el modo noche.

Lo decide `vigilar_juego`, un hilo del agente que mira RTSS cada 2 s aunque
nadie esté mirando Rendimiento: leer su memoria compartida no cuesta nada, a
diferencia del monitor (PDH, la GPU). El juego se publica retenido en
`labo/nodo/pc/juego`, y `ninguno` cuando no hay: un retenido vacío se borra
del broker.

| | |
|---|---|
| Empieza | tras **6 s** al frente con RTSS contándole cuadros (`JUEGO_EMPIEZA_S`) |
| Termina | tras **20 s** sin juego al frente (`JUEGO_TERMINA_S`): un Alt-Tab para mirar algo no corta el modo |
| No cuenta | lo que RTSS engancha sin ser un juego: navegadores, Discord, Spotify, VS Code, OBS, los launchers (`NO_SON_JUEGOS`) |
| PC apagado | el sensor queda *no disponible* (Last Will), y eso también termina el modo |

Igual que el monitor, solo publica el nombre de algo a lo que RTSS le cuenta
cuadros. Sin RTSS abierto, no hay modo juego.

## Encenderlo: Wake-on-LAN desde Home Assistant

El agente no puede prender el PC —si está apagado, no corre—, así que el
encendido lo hace **HA con un paquete mágico** (`script.encender_pc`). Se pide
de dos formas, y las dos terminan en ese script:

| Desde | Cómo |
|---|---|
| Panel | *Home-lab → Casa → PC escritorio → Encender PC* |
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

- **Windows**, tarjeta *Realtek PCIe GbE*: *Reactivar en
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
  `script.encender_pc` ([`servidor/homeassistant/scripts.yaml`](../servidor/homeassistant/scripts.yaml)).

Desde fuera de la casa funciona igual (por Tailscale al panel): el
paquete sale desde el servidor, que está dentro de la LAN.

Encender **no pide llave**: `labo/escena/set` sigue abierto a los clientes
anónimos. Despertar un PC no le cuesta nada a nadie, al revés que apagarlo.

## Entrar a la sesión al encenderlo desde el HomeDeck

Encender no sirve de mucho si el PC se queda en la pantalla de login. Desde el
30-09-2026 el PC **entra solo a la sesión en cada arranque**, y un guardia
decide en segundos si la deja abierta:

1. Al tocar *Encender PC* en el HomeDeck, o la tecla **PC** del teclado MK-16,
   se publica **retenido** en `labo/nodo/pc/permiso` un permiso
   `<epoch>:<firma>`. La firma es un HMAC-SHA256 de `pc:entrar:<epoch>` con una
   clave que tienen el HomeDeck (`PC_PERMISO_KEY` en `secrets.h`), el servidor
   (`~/homelab/permiso-pc.key`, con la que firma el puente del teclado) y el PC
   (`permiso.key`). Recién después se le pide a HA el paquete mágico.
2. El PC arranca y entra solo (Winlogon `AutoAdminLogon`, con la contraseña
   guardada como **secreto LSA**, cifrada).
3. Al empezar la sesión, la tarea *HomeLab - guardia de inicio* corre
   [`guardia.py`](guardia.py): lee el permiso, comprueba la firma, que tenga
   menos de 3 minutos y que no se haya usado. Si sirve, lo borra del broker y
   deja la sesión abierta. **En cualquier otro caso bloquea**: sin clave, sin
   red, sin broker, firma mala, vencido, una excepción, o si pasan 8 segundos
   sin veredicto.

Encendido desde el botón, el panel o tras un corte de luz: entra, el
guardia no encuentra permiso y bloquea a los pocos segundos. Pide el PIN como
siempre.

**Por qué firma y no la llave del broker.** El ACL le niega el topic a los
anónimos, pero no puede decir "solo el HomeDeck escribe": `fleet` tiene `#`, y
los agentes de los PC usan `fleet`. La firma sí: sin la clave no hay permiso
válido, venga de donde venga. La MAC no sirve para esto: el broker no la ve, y
se falsifica con un comando.

**Lo que queda al descubierto, dicho claro:**

- **Los segundos entre que entra y bloquea.** Quien prenda el PC con el botón
  estando sentado frente a él ve el escritorio un momento.
- **La contraseña guardada.** El secreto LSA protege contra quien mira el
  registro, **no** contra quien se lleva el disco: sin BitLocker (hoy está
  apagado) se descifra desde otro sistema en minutos. Desde el 20-11-2026 es
  la de una cuenta local (antes era la de la universidad, con su correo y su
  OneDrive). Activar BitLocker cierra eso; con una cuenta local la clave de
  recuperación no se respalda sola en ninguna parte, hay que guardarla aparte.
- **Si cambias la contraseña de la cuenta**, el inicio automático falla y
  aparece la pantalla de login de siempre. Vuelve a correr el instalador.
- **El HomeDeck no tiene PIN**: quien lo toque puede entrar al PC. Lo mismo
  la tecla PC del teclado, desde el 14-10-2026.
- **Las tres copias de la clave tienen que ser la misma.** Del 30-09 al
  14-10-2026 no lo fueron, y todo encendido desde el HomeDeck terminaba en
  `BLOQUEA - firma invalida`: el instalador se corrió una vez desde la
  terminal de la app de Claude, que tiene `%LOCALAPPDATA%` virtualizado (ver
  arriba), y la clave que creó ahí fue la que se copió al HomeDeck; la de la
  carpeta real, creada después desde una PowerShell normal, era otra. Para
  compararlas sin mostrarlas, la huella (los primeros 12 caracteres del
  SHA-256) tiene que dar lo mismo en el PC y en el servidor:

  ```powershell
  $c = (Get-Content "$env:LOCALAPPDATA\homelab\permiso.key" -Raw).Trim()
  $h = [Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($c))
  (-join ($h | ForEach-Object { $_.ToString('x2') })).Substring(0,12)
  ```

  ```bash
  ssh homelab 'tr -d "\r\n" < ~/homelab/permiso-pc.key | sha256sum | cut -c1-12'
  ```

### Instalarlo

Requisito: *Configuración → Cuentas → Opciones de inicio de sesión → "Requerir
el inicio de sesión con Windows Hello"* **desactivado**. Con eso activo Windows
ignora el inicio automático, y el instalador se niega a seguir. Con una cuenta
local Configuración no deja cambiarlo; es `DevicePasswordLessBuildVersion` en
`HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\PasswordLess\Device`, que
tiene que quedar en `0` (el instalador muestra el comando).

Antes tiene que estar instalado el agente (`instalar.ps1`: deja `pc_agente.py` y
`mqtt.env` en `%LOCALAPPDATA%\homelab`). El instalador copia `guardia.py` desde
el repo y, si no existe, crea `permiso.key` (64 caracteres hex). Cuando la crea
lo avisa: hay que copiarla al servidor (`~/homelab/permiso-pc.key`, `chmod 600`,
y la copia de HA en `ha-config/permiso-pc.key`, ver
[`servidor/homeassistant/`](../servidor/homeassistant/README.md)) y al
`secrets.h` del HomeDeck. En PowerShell **como administrador**, desde
`pc/`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar-inicio.ps1
```

Sirve con una cuenta local (usuario y nombre del equipo) o con una de Entra ID
(UPN y `AzureAD`), y antes de pedir nada muestra cuál va a configurar. Pide la
contraseña de la cuenta (no el PIN) dos veces y no la muestra ni la deja en el
registro. `-Deshacer` borra el secreto, apaga el inicio automático y
quita la tarea. Lo que hizo queda en `instalar-inicio.log` y lo que decide el
guardia en `agente.log`:

```
2026-09-30 16:40:12 guardia: permiso del HomeDeck valido: la sesion queda abierta
2026-09-30 17:02:44 guardia: BLOQUEA - no hay permiso
```

Si el PC lleva más de 5 minutos encendido, el guardia no hace nada: esa sesión
no es la del arranque, alguien entró a mano.

> Microsoft no garantiza el inicio automático con cuentas de Entra ID (las de
> la universidad). Si no funciona, aparece la pantalla de login de siempre y no
> se pierde nada.

## Desbloquear la sesión

Bloquear es una orden más (`bloquear`, por `labo/nodo/pc/cmd`): la sesión
queda en la pantalla del PIN. Desbloquear no puede ser una orden cualquiera
—sería saltarse el PIN desde el bus—, así que va por el mismo camino firmado
que el permiso de arranque: solo quien tiene la clave (`permiso.key`: el
teclado por el puente, el HomeDeck y, desde el 20-11-2026, Home Assistant con
el candado *Sesión* del panel) puede pedirlo, nunca un cliente con las
credenciales del broker.

El agente publica si la sesión está bloqueada (`labo/nodo/pc/bloqueado`, lo
lee de `WTSINFOEX`). Cuando llega un pedido a `labo/nodo/pc/desbloquear`,
comprueba la firma con `permiso.key`, que sea reciente (30 s) y que no se haya
usado, y recién ahí actúa. El texto firmado es `pc:desbloquear:<epoch>`, no
`pc:entrar:...`, así que un permiso de entrada capturado no sirve para
desbloquear.

El agente corre como el usuario y **no puede reconectar su propia sesión**:
eso solo lo hace SYSTEM. Entonces deja un evento (fuente `HomeLab`, id 1000)
con el id de sesión, y la tarea **HomeLab - desbloquear** —que dispara ese
evento y corre como SYSTEM— reconecta la sesión a la consola, que es lo que la
abre sin el PIN. Es el mismo truco que usan las herramientas de escritorio
remoto (`tsdiscon` + `tscon /dest:console`), con unos segundos de espera entre
medio: reconectar apenas se desconecta choca con la pantalla de login que
Windows está levantando (error `0xD0000008`, visto el 14-10-2026).

La tarea la crea `instalar-inicio.ps1` (su XML está en `desbloquear-tarea.xml`, al lado). Para agregarla a una instalación que ya tenía el guardia, sin reingresar la contraseña:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar-inicio.ps1 -SoloDesbloqueo
```

`-Deshacer` la quita.

**Lo que esto abre, dicho claro:** desbloquear sin el PIN desde el teclado o
el HomeDeck es la misma concesión que ya hiciste para entrar al escritorio al
encender. Quien tenga el teclado a mano, o toque el HomeDeck, abre tu sesión.
Desde HA es un paso más: quien entre a HA, **también desde afuera** por
Tailscale o con la app del celular, la abre. La llave está en el PC, el
HomeDeck y el servidor, en dos copias: `~/homelab/permiso-pc.key` para el
teclado y `ha-config/permiso-pc.key` para HA (ver
[`servidor/homeassistant/`](../servidor/homeassistant/README.md)). Quien no la
tenga, aunque hable con el broker, no puede.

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
`archivo/RETOMAR-EN-EL-PC.md`, en el historial de git (`git log --all -- archivo/`).

No es paranoia: el HomeDeck es una pantalla táctil que vive sobre el escritorio,
y un roce no puede costarte lo que estabas haciendo.

Y desde el 21-09-2026 hay un tercer aviso, esta vez visual: al arrancar la
cuenta, la tira LED del escritorio se pone **roja parpadeando** como una
baliza, y vuelve a como estaba si se cancela (`script.sirena_apagado` en
[`servidor/homeassistant/`](../servidor/homeassistant/README.md)).

> Si cambiás `GRACIA_S`, cambiá también las vueltas del parpadeo: son 24 de
> 0,8 s para quedar apenas por debajo de los 20 segundos. Es el único número
> que vive en dos lados.

## En Home Assistant

Aparece solo (MQTT Discovery), sin tocar YAML: el dispositivo **PC escritorio**
con la conectividad y tres botones — *Apagar*, *Cancelar apagado* y *Bloquear*.
Los botones se marcan no disponibles cuando el PC está apagado.

Para encenderlo está `script.encender_pc`, que no es parte del discovery: vive
en [`servidor/homeassistant/scripts.yaml`](../servidor/homeassistant/scripts.yaml).

En el panel los dos van juntos en `switch.pc_escritorio`, una plantilla de
[`configuration.yaml`](../servidor/homeassistant/configuration.yaml): prender corre
`script.encender_pc` y apagar aprieta `button.pieza_pc_escritorio_apagar`. Los
`entity_id` de los botones llevan `pieza_` adelante (el dispositivo está en el
área Pieza), al revés que `binary_sensor.pc_escritorio`. Si se renombra el
dispositivo en la interfaz, HA los renombra y hay que corregir la plantilla.

## El respaldo de Obsidian

`respaldo_obsidian.py` saca, una vez al día, una foto con historia de
`%USERPROFILE%\Documents\Obsidian` y la deja en el servidor. No es parte del
agente: lo corre una tarea programada propia, **HomeLab - respaldo de
Obsidian**, a las 13:00 o apenas se prende el PC si a esa hora estaba apagado.

**Por qué hace falta, si LiveSync ya copia todo a cuatro equipos:**
sincronizar no es respaldar. Una nota borrada o pisada en un equipo se borra en
todos en segundos (ver [`servidor/obsidian`](../servidor/obsidian/README.md)).
Además, las carpetas con punto (`.generador`, `.claude`, `.obsidian`) no viajan
con LiveSync y solo existen en este PC.

| | |
|---|---|
| Herramienta | [restic](https://restic.net), por SFTP |
| Destino | `respaldo@192.168.1.104:/obsidian`, o sea `/srv/respaldo/obsidian` en el servidor |
| Cifrado | Con `%LOCALAPPDATA%\homelab\respaldo-obsidian.pass`, **copiada en el gestor de contraseñas** |
| Fuera | `workspace*.json` (las pestañas abiertas) y `.trash` (la papelera) |
| Retención | `politica_retencion()` en el script |
| Revisión | `restic check` los domingos |
| Log | `%LOCALAPPDATA%\homelab\respaldo-obsidian.log` |

**El usuario `respaldo` del servidor no es `macmini`, a propósito.** `macmini`
tiene sudo sin contraseña: una clave suya, aunque sea "solo para SFTP", puede
escribir `~/.ssh/authorized_keys` por SFTP y abrir una consola de root. Si se
roban el PC, se llevan también el servidor. `respaldo` solo puede hacer SFTP y
está encerrado en `/srv/respaldo`
([`servidor/ssh/20-respaldo.conf`](../servidor/ssh/20-respaldo.conf)). Lo peor
que puede hacer esa clave es borrar el repositorio, que está cifrado, y el
original sigue en el PC.

**Cómo avisa.** Igual que el respaldo del servidor: publica, retenido,
`labo/respaldo/obsidian/resultado` y `labo/respaldo/obsidian/ultimo_ok`, que en
HA aparecen como *Respaldo Obsidian* y *Último respaldo Obsidian* del
dispositivo PC escritorio. Si falla, manda una alerta a `labo/alerta/respaldo`,
que llega al celular y al HomeDeck. Si el script ni siquiera corre, avisa la
automatización `respaldo_obsidian_viejo`: más de 5 días sin respaldo con el PC
prendido. Una carpeta vacía o que no existe **no se respalda**: esa foto vacía
empujaría a las buenas fuera de la retención.

### Instalarlo

En el PC, en PowerShell sin administrador, con el agente ya instalado:

```powershell
cd $env:USERPROFILE\repos\homelab\pc
powershell -ExecutionPolicy Bypass -File .\instalar-respaldo.ps1
```

Instala restic, crea las dos claves y **se detiene dos veces**:

1. Muestra la línea para autorizar la clave SSH en el servidor. Se corre
   desde el notebook:
   ```bash
   scp servidor/obsidian/preparar-respaldo.sh servidor/ssh/20-respaldo.conf homelab:/tmp/
   ssh homelab sudo bash /tmp/preparar-respaldo.sh "ssh-ed25519 AAAA... respaldo-obsidian@PC"
   ```
   El script valida `sshd -t` antes de recargar: si la config no pasa, la saca
   y no toca nada.
2. Muestra la clave del repositorio y no sigue hasta que se escriba
   `guardada`. **Sin esa clave el respaldo no se puede leer**, y sin el PC no
   hay de dónde sacarla.

Después crea el repositorio, registra la tarea y corre el primer respaldo con
consola.

### Volver atrás una nota

restic tiene que estar en el equipo donde se restaura (en Ubuntu,
`sudo apt install restic`). Desde el PC:

```powershell
cd $env:LOCALAPPDATA\homelab
py respaldo_obsidian.py --snapshots          # qué fotos hay
$r = "sftp:respaldo@192.168.1.104:/obsidian"
restic -r $r --password-file respaldo-obsidian.pass `
  -o sftp.command="ssh -i respaldo-obsidian_ed25519 respaldo@192.168.1.104 -s sftp" `
  restore <id> --target $env:USERPROFILE\Desktop\restaurado --include "*/Nota.md"
```

**Se restaura a otra carpeta**, nunca encima de la bóveda: lo que se escribe
en la bóveda viaja con LiveSync a todos los equipos. Se mira, y lo que sirve
se copia a mano.

Tras formatear el PC, el repositorio sigue en el servidor. Se reinstala con
el mismo script, pero **antes** se deja la clave del gestor de contraseñas en
`%LOCALAPPDATA%\homelab\respaldo-obsidian.pass`, sin salto de línea al final.
El instalador ve que ya existe y no crea otra.

## Seguridad

`labo/nodo/pc/cmd` es **el único topic del home-lab que pide credenciales**. El
ACL del broker se las niega a los clientes anónimos, así que sin usuario y clave
este agente arranca igual y sigue anunciando presencia, pero no recibe órdenes.
El síntoma es **silencio, no un error**: el broker acepta la suscripción y
después no le entrega nada.

Las luces siguen abiertas a cualquiera en la LAN, y es a propósito: el peor caso
ahí es quedarse a oscuras. Apagar un PC cuesta lo que estuvieras haciendo, y eso
merece una llave. El razonamiento completo está en
[`servidor/mosquitto/README.md`](../servidor/mosquitto/README.md).

`instalar.ps1` pregunta el usuario y la clave y los deja en
`%LOCALAPPDATA%\homelab\mqtt.env`. Nunca van en el repo ni por línea de
comandos, que se ve entera en el Administrador de tareas. El agente también las
toma de `HOMELAB_MQTT_USER` / `HOMELAB_MQTT_PASS` si están en el entorno.

Para cambiarlas: borrar `mqtt.env` y volver a correr el instalador.
