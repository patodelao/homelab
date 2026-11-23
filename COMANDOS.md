# Comandos — la casa desde la terminal

Lo que hay que escribir para mirar y arreglar cada parte, en un solo lugar y
listo para copiar. El porqué de cada cosa está en el README de su carpeta,
enlazado en cada sección.

Los bloques `powershell` son para el PC, pero todo lo que empieza con
`ssh homelab` o `scp` está escrito para funcionar igual en bash (notebook o Git
Bash). Los bloques `bash` van solo en bash. Cuando un comando cambia según la
terminal, están los dos.

> Las rutas relativas (`servidor/...`, `pc/...`) son desde la raíz del repo:
> `cd $env:USERPROFILE\repos\homelab` en el PC, `cd ~/repos/homelab` en el
> notebook.

## Antes de nada: en qué terminal estás

| Estás en | Abrir | Sirve para |
|---|---|---|
| **PC, PowerShell normal** | Win+X → *Terminal* | el agente del PC, `ssh`/`scp` al servidor, `git` |
| **PC, Git Bash** | menú Inicio → *Git Bash* | los `.sh` del repo (`servidor/desplegar.sh`, `firmware/homedeck/armar-claves.sh`) |
| **PC, terminal de la app de Claude** | — | **solo para mirar.** Lo que escribe en `%LOCALAPPDATA%` va a una copia privada de la app (comprobado el 23-11-2026): instalar desde ahí no instala nada, y por eso los instaladores se niegan. Ojo con el botón *Run* de los bloques de comandos: corre ahí |
| **Notebook** | bash | todo, tal cual |
| **Servidor** | `ssh homelab` | servicios, Home Assistant, el broker |

Los comandos de una línea para el servidor van como `ssh homelab <comando>`:
entran, lo corren en `~` y vuelven. Por eso las rutas relativas
(`homelab/estado.sh`) apuntan a `/home/macmini/homelab`.

### Las trampas de PowerShell

El PowerShell que trae Windows es el 5.1, y tiene cuatro diferencias con bash
que rompen comandos copiados de los README:

| En bash | En PowerShell | Por qué |
|---|---|---|
| `curl ...` | `curl.exe ...` | `curl` es otro comando (un alias de `Invoke-WebRequest`) |
| `scp a/{x,y}.yaml ...` | un `scp` por archivo, o `scp a/x.yaml a/y.yaml ...` | no hay llaves |
| `git diff HEAD@{1}` | `git diff 'HEAD@{1}'` | `@{` abre una tabla de PowerShell |
| `ssh homelab 'algo "con comillas"'` | `ssh homelab homelab/estado.sh`, o Git Bash | PowerShell 5.1 le borra las comillas dobles a lo que le pasa a `ssh.exe`, y el comando llega roto |

Y en PowerShell, `$` dentro de comillas dobles lo expande PowerShell antes de
mandarlo: `ssh homelab "echo $HOME"` manda tu carpeta de Windows. Lo que lleve
`$` para el servidor, entre comillas simples o desde Git Bash.

## Lo primero cuando algo no anda

```powershell
ssh homelab homelab/estado.sh
```

Una pantalla con los servicios, los contenedores, las luces, lo que dice cada
nodo, el disco y el último respaldo. Lo que está mal sale con `!!` y, al lado,
el comando para mirar más a fondo. Solo mira: no reinicia nada.
([`servidor/estado.sh`](servidor/estado.sh))

Si el problema es el PC, en el PC:

```powershell
cd $env:USERPROFILE\repos\homelab\pc
powershell -ExecutionPolicy Bypass -File .\estado.ps1
```

Dice si el agente corre, si es el del repo o hay que reinstalarlo, si están el
acceso directo, las tareas y las claves, y las últimas líneas de su log.
([`pc/estado.ps1`](pc/estado.ps1))

Para ver el bus en vivo (Ctrl+C para salir):

```powershell
ssh homelab mosquitto_sub -h 127.0.0.1 -v -t labo/#
```

## Después de un `git pull`: qué hay que reinstalar

El repo no se despliega solo: ni el PC ni el servidor leen el repo. Para saber
qué trajo el último pull:

```powershell
git diff --stat 'HEAD@{1}' HEAD
```

| Si cambió | Dónde | Qué correr |
|---|---|---|
| `pc/pc_agente.py`, `pc/instalar.ps1` | PC, PowerShell **normal** | `cd $env:USERPROFILE\repos\homelab\pc` y `powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1` (contestar `s`). Después `py verificar.py` |
| `pc/guardia.py`, `pc/instalar-inicio.ps1`, `pc/desbloquear*` | PC, PowerShell **como administrador** | `powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar-inicio.ps1` (pide la contraseña de la cuenta). Solo la tarea de desbloqueo: `-SoloDesbloqueo` |
| `pc/respaldo_obsidian.py`, `pc/instalar-respaldo.ps1` | PC, PowerShell normal | `powershell -ExecutionPolicy Bypass -File .\instalar-respaldo.ps1` (no pisa lo que ya existe) |
| cualquier cosa en `servidor/` | Git Bash o notebook | `servidor/desplegar.sh -q`: da el `scp` exacto de cada archivo y qué reiniciar después |
| `firmware/homedeck/` | notebook | compilar y subir por WiFi ([HomeDeck](#el-homedeck)) |
| `firmware/esp01_relay/` | notebook | `pio run -e rele_ota -t upload` ([lámpara](#la-lámpara-del-escritorio)) |
| `firmware/riego/` | notebook | `pio run -e riego_ota -t upload` ([riego](#el-riego)) |

`desplegar.sh` también muestra lo contrario: un archivo que alguien cambió en
el servidor y nunca volvió al repo. En ese caso se trae con `scp` al revés
(ver [Servidor](#el-servidor)).

## El PC

Detalle: [`pc/README.md`](pc/README.md). Formatear y volver a armarlo:
[`pc/RECUPERAR.md`](pc/RECUPERAR.md).

### Mirar

```powershell
cd $env:USERPROFILE\repos\homelab\pc
powershell -ExecutionPolicy Bypass -File .\estado.ps1    # el resumen
py verificar.py                                          # ¿obedece? manda "probar", que no apaga nada
Get-Content "$env:LOCALAPPDATA\homelab\agente.log" -Tail 30          # el log
Get-Content "$env:LOCALAPPDATA\homelab\agente.log" -Tail 5 -Wait     # el log en vivo
```

Lo que el PC dice de sí mismo, visto desde el broker (sirve desde cualquier
máquina):

```powershell
ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 3 -t labo/nodo/pc/#
```

`version` tiene que ser la fecha de `VERSION` en `pc/pc_agente.py`. Si es más
vieja, el agente que corre no es el del repo.

Quién apagó el PC y cuándo, según Windows:

```powershell
Get-WinEvent -FilterHashtable @{LogName='System'; Id=1074,6006,6008} -MaxEvents 5 | Format-List TimeCreated, Message
```

### Arreglar

Todo esto en una PowerShell **normal**, no en la de la app de Claude: un
agente arrancado desde ahí muere cuando la app se cierra.

| Para | Comando |
|---|---|
| Actualizar el agente tras un pull | `.\instalar.ps1` (ver la tabla de arriba). Cierra el que corre y arranca el nuevo |
| Reiniciarlo sin reinstalar | `Get-CimInstance Win32_Process -Filter "Name='pythonw.exe'" \| Where-Object CommandLine -like '*pc_agente.py*' \| ForEach-Object { Stop-Process -Id $_.ProcessId -Force }` y después `Start-Process "$([Environment]::GetFolderPath('Startup'))\HomeLab - agente del PC.lnk"` |
| Verlo con consola, para leer un error | cerrar el `pythonw` (fila de arriba) y `py "$env:LOCALAPPDATA\homelab\pc_agente.py" --nodo pc`. Al terminar, Ctrl+C y abrir el acceso directo: dos copias a la vez se echan del broker |
| Cambiar la clave del broker | borrar `%LOCALAPPDATA%\homelab\mqtt.env` y volver a correr `.\instalar.ps1` |
| Comparar `permiso.key` con el servidor | `estado.ps1` muestra su huella; en el servidor, desde Git Bash: `ssh homelab 'tr -d "\r\n" < ~/homelab/permiso-pc.key \| sha256sum \| cut -c1-12'`. Tienen que dar lo mismo |
| Quitar el inicio automático y el guardia | como administrador: `.\instalar-inicio.ps1 -Deshacer` |

## El servidor

Detalle: [`servidor/README.md`](servidor/README.md).

### Mirar

```powershell
ssh homelab homelab/estado.sh                          # todo junto
ssh homelab systemctl status homelab-led               # un servicio
ssh homelab journalctl -u homelab-led -n 50 -o cat     # su log
ssh homelab journalctl -u homelab-led -f -o cat        # su log en vivo (Ctrl+C)
ssh homelab docker logs --tail 50 homeassistant        # un contenedor
```

| Servicio | Qué hace | Su código en el repo | README |
|---|---|---|---|
| `mosquitto` | el broker | `servidor/mosquitto/` (configuración) | [mosquitto](servidor/mosquitto/README.md) |
| `homelab-tuya` | ampolleta del living | `servidor/tuya/tuya_bulb.py` | [tuya](servidor/tuya/README.md) |
| `homelab-tuya-switch@luz_pieza` | interruptor de la pieza | `servidor/tuya/tuya_switch.py` | [tuya](servidor/tuya/README.md) |
| `homelab-led` | tira LED por Bluetooth | `servidor/led/led_ble.py` | [servidor](servidor/README.md#particularidades-del-mac-gotchas) |
| `homelab-teclado` | teclado MK-16 | `servidor/teclado/teclado_mk16.py`, `teclado.toml` | [teclado](servidor/teclado/README.md) |
| `homelab-push` | alertas al celular (ntfy) | `servidor/push/homelab_push.py` | |
| `homelab-monitor` | salud del servidor | `servidor/monitor/pi_monitor.py` | |
| `homelab-logger` | sensores a CSV | `servidor/logger/mqtt_logger.py` | |
| contenedor `homeassistant` | Home Assistant | `servidor/homeassistant/` | [homeassistant](servidor/homeassistant/README.md) |
| contenedor `couchdb-livesync` | la sincronización de Obsidian | `servidor/obsidian/` | [obsidian](servidor/obsidian/README.md) |

### Arreglar

```powershell
ssh homelab sudo systemctl restart homelab-led         # reiniciar un servicio
```

> Reiniciar `mosquitto` o un contenedor corta la casa entera unos segundos (y
> Docker entero, más). Se puede, pero mejor saberlo antes.

**Desplegar un archivo del repo.** `~/homelab` en el servidor no es un clon:
los archivos van sueltos. `desplegar.sh` dice qué está distinto y el comando
exacto; solo mira, no copia nada. Desde Git Bash o el notebook, en la raíz del
repo:

```bash
servidor/desplegar.sh -q     # solo lo distinto
servidor/desplegar.sh -d     # y en qué (- servidor, + repo)
```

El `scp` que muestra sirve igual en PowerShell. Por ejemplo:

```powershell
scp servidor/tuya/tuya_bulb.py homelab:/home/macmini/homelab/tuya_bulb.py
ssh homelab sudo systemctl restart homelab-tuya
```

**Traer al repo algo que se cambió en el servidor** (cuando `-d` muestra que el
bueno es el del servidor): el mismo `scp`, al revés.

```powershell
scp homelab:/home/macmini/homelab/backup-servidor.sh servidor/backup-servidor.sh
```

### El respaldo

```powershell
ssh homelab tail -20 backup-servidor.log           # cómo terminaron los últimos
ssh homelab ls -lh /mnt/respaldo/homelab/          # qué hay guardado
ssh homelab sudo homelab/backup-servidor.sh        # correrlo ahora (cron lo corre los domingos 04:00)
ssh homelab sudo mount /mnt/respaldo               # el disco está enchufado pero sin montar
ssh homelab sudo umount /mnt/respaldo              # ANTES de desenchufarlo
```

Al enchufar el disco, el servidor lo monta solo y, si el último respaldo
bueno tiene más de 6 días, respalda en el momento
(`homelab-respaldo-disco.service`, que arranca la regla de
[`servidor/udev/`](servidor/udev/90-homelab-respaldo.rules)). Lo que hizo queda
en el mismo `backup-servidor.log`, con `--si-toca` en la línea de inicio.

## Home Assistant

Detalle: [`servidor/homeassistant/README.md`](servidor/homeassistant/README.md).
El panel: http://192.168.1.104:8123 (con el `http://`).

```powershell
# 1. copiar lo que cambió (en PowerShell, un archivo por scp o varios seguidos)
scp servidor/homeassistant/automations.yaml servidor/homeassistant/scripts.yaml homelab:/home/macmini/homelab/ha-config/
# 2. validar antes de reiniciar: avisa de un YAML roto sin dejar HA caído
ssh homelab docker exec homeassistant python -m homeassistant --script check_config -c /config
# 3. aplicar: automatizaciones y scripts se recargan sin reiniciar
ssh homelab homelab/recargar.sh todo
# configuration.yaml (http:, default_config:) sí pide reiniciar
ssh homelab docker restart homeassistant
```

`recargar.sh` espera el acuse de HA y dice si no llegó. Las plantillas se
recargan desde *Herramientas para desarrolladores → YAML*.

| Para | Comando |
|---|---|
| Ver qué dice HA | `ssh homelab docker logs --since 10m homeassistant` |
| ¿Llegó el intento de login? | `ssh homelab docker logs --since 10m homeassistant` y buscar `login` |
| Traer `automations.yaml` tras editar en la interfaz | `scp homelab:/home/macmini/homelab/ha-config/automations.yaml servidor/homeassistant/` |
| Me baneé | borrar mi IP de `ha-config/ip_bans.yaml` y reiniciar HA |
| Resetear una contraseña | ver [Entrar a HA](servidor/homeassistant/README.md#entrar-a-ha) |

## El broker

Detalle: [`servidor/mosquitto/README.md`](servidor/mosquitto/README.md).

```powershell
ssh homelab mosquitto_sub -h 127.0.0.1 -v -t labo/#                    # todo, en vivo
ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 2 -t labo/nodo/+/version  # qué versión corre cada nodo
ssh homelab mosquitto_pub -h 127.0.0.1 -t labo/actuador/luz_pieza/set -m ON   # prender la luz de la pieza
```

Los anónimos no pueden mandar órdenes a los PC (`labo/nodo/+/cmd`): para
probar ese camino está `py verificar.py`, que usa las credenciales del agente.

## Las luces

Detalle: [`servidor/tuya/README.md`](servidor/tuya/README.md) y, para la tira,
[`servidor/README.md`](servidor/README.md#particularidades-del-mac-gotchas).

```powershell
ssh homelab journalctl -u homelab-tuya -n 30 -o cat                    # ampolleta
ssh homelab journalctl -u homelab-tuya-switch@luz_pieza -n 30 -o cat   # interruptor de la pieza
ssh homelab journalctl -u homelab-led -n 30 -o cat                     # tira LED
```

| El log dice | Qué hacer |
|---|---|
| `Check device key or version` (Err 914) | la clave local cambió: `ssh homelab python3 homelab/refrescar_clave.py homelab/tuya.env` (el `.env` de esa luz) y reiniciar su servicio |
| `la ampolleta cambio de IP` | nada: el puente la encontró solo. Conviene anotar la IP nueva en el `.env` con `refrescar_clave.py <env> <IP>` |
| tira `INALCANZABLE` sin parar | conexión BLE fantasma; el puente la suelta solo. Si no, `ssh homelab sudo systemctl restart homelab-led` |

Sumar un dispositivo: [`servidor/tuya/AGREGAR-AMPOLLETA.txt`](servidor/tuya/AGREGAR-AMPOLLETA.txt).

## El teclado MK-16

Detalle y tabla de síntomas: [`servidor/teclado/README.md`](servidor/teclado/README.md#si-algo-no-anda).

```powershell
ssh homelab journalctl -u homelab-teclado -n 20 -o cat                 # qué dice el puente
scp servidor/teclado/teclado.toml homelab:/home/macmini/homelab/       # cambiar el mapa: se recarga solo, sin reiniciar
```

## El HomeDeck

Detalle: [`firmware/homedeck/README.md`](firmware/homedeck/README.md). Se
compila en el notebook (en este PC el ESP-IDF quedó a medio instalar).

```bash
cd ~/repos/homelab/firmware/homedeck
./armar-claves.sh                    # trae secrets.h del servidor (sin mostrar claves)
. ~/esp/v5.3.2/esp-idf/export.sh     # o el alias get_idf
idf.py build
curl -X POST --data-binary @build/homedeck.bin "http://192.168.1.60/update?key=homedeck-ota"
```

Mirarlo sin tocarlo, desde cualquier máquina (en PowerShell, `curl.exe` y la
URL entre comillas simples):

```powershell
curl.exe -s http://192.168.1.60/                                          # versión, red, memoria
curl.exe -o pantalla.bmp 'http://192.168.1.60/captura?key=homedeck-ota'   # captura de la pantalla
ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 2 -t labo/nodo/homedeck/#
```

## La lámpara del escritorio

Detalle: [`firmware/esp01_relay/README.md`](firmware/esp01_relay/README.md).

```bash
cd ~/repos/homelab/firmware/esp01_relay
scp homelab:/home/macmini/homelab/firmware/esp01_relay-secrets.ini secrets.ini   # si no está
pio run -e rele_ota -t upload       # subir por WiFi (~11 s; la lámpara se apaga al reiniciar)
```

```powershell
ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 2 -t labo/nodo/rele/#     # ¿está en el broker?
curl.exe -s http://192.168.1.60/directo                                # ¿el camino directo con el HomeDeck anda?
```

## El riego

Detalle, cableado y calibración: [`firmware/riego/README.md`](firmware/riego/README.md).

```bash
cd ~/repos/homelab/firmware/riego
scp homelab:/home/macmini/homelab/firmware/riego-secrets.ini secrets.ini   # si no está
pio run -e riego_ota -t upload      # subir por WiFi (la 1ra vez: -e nodemcu, por USB)
make -C test                        # las pruebas de la lógica, sin placa
```

```powershell
ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 40 -t labo/riego/# -t labo/sensor/riego/#
```

## La presencia

Detalle: [`servidor/presencia/README.md`](servidor/presencia/README.md).

```powershell
ssh homelab journalctl -u homelab-presencia -n 20
ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 3 -t labo/presencia/#
```

## Obsidian

Detalle: [`servidor/obsidian/README.md`](servidor/obsidian/README.md); síntomas:
[`DESDE-CERO.md`](servidor/obsidian/DESDE-CERO.md#si-algo-no-anda).

```powershell
ssh homelab docker logs --tail 30 couchdb-livesync
ssh homelab sudo tailscale serve status        # ¿sigue publicado el 6984?
tailscale status                               # en el equipo que no sincroniza
```

El respaldo diario de las bóvedas corre en el PC (`respaldo_obsidian.py`):

```powershell
cd $env:LOCALAPPDATA\homelab
py respaldo_obsidian.py --snapshots            # qué fotos hay
Get-Content respaldo-obsidian.log -Tail 20
```

## Síntoma → por dónde empezar

| Síntoma | Primero | Después |
|---|---|---|
| El HomeDeck dice *El PC no contestó*, o el PC no se apaga | `estado.ps1` en el PC | `py verificar.py`; [pc/README](pc/README.md#si-algo-no-anda) |
| El teclado dice *Ag. viejo* | el agente del PC es viejo | reinstalarlo (tabla de [después de un pull](#después-de-un-git-pull-qué-hay-que-reinstalar)) |
| Una luz no responde, o el teclado dice *?* | `ssh homelab homelab/estado.sh` | el log de su puente ([Las luces](#las-luces)) |
| El panel de HA no carga | `ssh homelab homelab/estado.sh` | `docker logs` y `check_config` ([Home Assistant](#home-assistant)) |
| *Encender PC* termina en `sin_aviso` | mirar la pantalla del PC: ¿quedó en el login? | [Wake-on-LAN](pc/README.md#encenderlo-wake-on-lan-desde-home-assistant) |
| `agente.log` dice `BLOQUEA - firma invalida` | comparar las huellas de `permiso.key` | [pc/README](pc/README.md#entrar-a-la-sesión-al-encenderlo-desde-el-homedeck) |
| Llegó una alerta de respaldo | `ssh homelab tail -20 backup-servidor.log` | [El respaldo](#el-respaldo) |
| No llegan las alertas al celular | `ssh homelab journalctl -u homelab-push -n 30 -o cat` | |
| Obsidian no sincroniza | `tailscale status` en ese equipo | [DESDE-CERO](servidor/obsidian/DESDE-CERO.md#si-algo-no-anda) |
| El repo y el servidor ya no coinciden | `servidor/desplegar.sh -d` | |
