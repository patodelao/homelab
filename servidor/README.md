# servidor/ — el Mac mini del home-lab

Desde **septiembre 2026** el servidor del home-lab es un **Mac mini Late 2014**
con **Debian 13**. Reemplaza a la Raspberry Pi, que quedó solo como consola
RetroPie.

| | |
|---|---|
| Hardware | i5-4278U 2,6 GHz (2 núcleos), 8 GB RAM, HDD 1 TB, BT 4.0 (BLE), Ethernet |
| Sistema | Debian 13.7 (trixie), UEFI, **modo texto** (GNOME instalado pero no arranca) |
| Nombre / usuario | `homelab` / **`macmini`** (no `pi`) |
| IP | `192.168.1.104` — **fija en el propio Debian**, fuera del rango DHCP |
| Entrar | `ssh homelab` — **solo con clave** (`~/.ssh/id_ed25519_homelab`) |
| Home Assistant | http://192.168.1.104:8123 |

## Comandos

Desde cualquier terminal (PowerShell, bash o Git Bash), sin entrar al servidor:

| Para | Comando |
|---|---|
| Ver cómo está todo | `ssh homelab homelab/estado.sh` |
| Un servicio | `ssh homelab systemctl status homelab-led` |
| Su log (`-f`: en vivo) | `ssh homelab journalctl -u homelab-led -n 50 -o cat` |
| Reiniciarlo | `ssh homelab sudo systemctl restart homelab-led` |
| Un contenedor | `ssh homelab docker logs --tail 50 homeassistant` |
| ¿El repo y la casa son iguales? | `servidor/desplegar.sh -q` (Git Bash o notebook, desde la raíz del repo): los archivos del servidor y, al final, si el HomeDeck o el agente del PC corren algo más viejo que el repo |
| Copiar un archivo | el `scp` que da `desplegar.sh`, por ejemplo `scp servidor/tuya/tuya_bulb.py homelab:/home/macmini/homelab/tuya_bulb.py` |
| El respaldo | `ssh homelab tail -20 backup-servidor.log` |

[`estado.sh`](estado.sh) corre en el servidor y solo mira: servicios,
contenedores, luces, lo que dice cada nodo, el disco y el último respaldo, con
`!!` y el comando siguiente en lo que esté mal. Vive en el servidor para que
llamarlo no necesite comillas: PowerShell 5.1 rompe las comillas dobles que le
pasa a `ssh`.

Todos los comandos, por aparato y por síntoma: [`COMANDOS.md`](../COMANDOS.md).

## Las carpetas

Todo lo que corre en el Mac mini está acá, una carpeta por servicio:

| Carpeta | Qué hay | Corre como |
|---|---|---|
| [`homeassistant/`](homeassistant/README.md) | La configuración de HA: automatizaciones, scripts y panel | contenedor `homeassistant` |
| [`mosquitto/`](mosquitto/README.md) | La configuración del broker y su ACL | `mosquitto` |
| [`tuya/`](tuya/README.md) | Los puentes locales de la ampolleta y el interruptor, y el ayudante para sumar uno | `homelab-tuya`, `homelab-tuya-switch@` |
| [`led/`](led) | El puente BLE de la tira LED, y dos scripts para probarla | `homelab-led` |
| [`tuya_beacon/`](tuya_beacon/README.md) | El puente de la ampolleta solo-Bluetooth (Tuya Beacon Mesh) | `homelab-beacon@` |
| [`teclado/`](teclado/README.md) | El puente del MK-16 y su mapa de teclas | `homelab-teclado` |
| [`push/`](push) | El reenvío de alertas al celular, por ntfy | `homelab-push` |
| [`monitor/`](monitor) | La salud del servidor, por MQTT | `homelab-monitor` |
| [`logger/`](logger) | El registro de sensores en CSV, y un script para graficarlo | `homelab-logger` |
| [`presencia/`](presencia) | Si el celular está en el WiFi de la casa: la presencia que usa HA | `homelab-presencia` |
| [`graficos/`](graficos/README.md) | Los módulos de gráficos del celular (temperatura, CPU, juego, disco, respaldo), como cámaras MQTT | `homelab-graficos.timer` (cada 10 min) |
| [`wireguard/`](wireguard/README.md) | El túnel propio para entrar a HA desde afuera, y el aviso si cambia la IP pública | `wg-quick@wg0`, `homelab-ip-publica.timer` |
| [`obsidian/`](obsidian/README.md) | CouchDB para sincronizar la bóveda de Obsidian (LiveSync) | contenedor `couchdb-livesync` |
| [`systemd/`](systemd), [`ssh/`](ssh) | Las unidades de los servicios y la configuración de SSH | |
| [`backup-servidor.sh`](backup-servidor.sh), [`restaurar.sh`](restaurar.sh) | El respaldo semanal y la restauración | `cron` (`/etc/cron.d/homelab-backup`) |
| [`estado.sh`](estado.sh) | La foto de todo, para empezar a arreglar algo | a mano: `ssh homelab homelab/estado.sh` |
| [`desplegar.sh`](desplegar.sh) | Qué está distinto entre el repo y el servidor, y qué aparato corre un firmware atrasado | a mano, **en el equipo con el repo** |

> **En el servidor los scripts van sueltos en `~/homelab/`**, no como una copia
> del repo: se copian con `scp` desde la carpeta de cada uno (por ejemplo
> `scp servidor/tuya/tuya_bulb.py homelab:~/homelab/`). Por eso reordenar las
> carpetas del repo no toca nada en el servidor.
>
> Como nadie lo copia todo de una vez, el repo y la casa se separan solos.
> [`desplegar.sh`](desplegar.sh) lo muestra: compara un hash por archivo en una
> sola conexión y, por cada diferencia, da el `scp` exacto y el servicio que hay
> que reiniciar. También lista lo que corre en el servidor y el repo no conoce.
> Solo mira, no copia ni reinicia nada. `-q` muestra solo las diferencias y `-d`
> agrega el diff (`-` servidor, `+` repo).

## Qué corre

| Servicio | Qué hace |
|---|---|
| `mosquitto` | El broker MQTT. Anónimos en la LAN, con un ACL que reserva las órdenes a los PC para el usuario `fleet` (ver [`mosquitto/`](mosquitto/README.md)) |
| `docker` → `homeassistant` | HA en contenedor, `--network host`, config en `~/homelab/ha-config` |
| `docker compose` → `couchdb-livesync` | CouchDB de la sincronización de Obsidian, en `~/homelab/obsidian` (ver [`obsidian/`](obsidian/README.md)) |
| `homelab-tuya` | Ampolleta del living (Tuya v3.5) → `light.ampolleta` |
| `homelab-tuya-switch@luz_pieza` | Interruptor de la pieza (Tuya v3.3) → `light.luz_pieza` |
| `homelab-led` | Tira LED por Bluetooth (ELK-BLEDOM) → `light.tira_led` |
| `homelab-beacon@luz_bt` | Ampolleta solo-Bluetooth (Tuya Beacon Mesh, por anuncios) → `light.luz_bluetooth` (ver [`tuya_beacon/`](tuya_beacon/README.md)) |
| `homelab-teclado` | Teclado MK-16 por Bluetooth clásico (RFCOMM) → dispositivo **MK-16** en HA (ver [`teclado/`](teclado/README.md)) |
| `homelab-push` | Reenvía alertas `labo/alerta/#` al celular (ntfy) |
| `homelab-monitor` | Salud del propio Mac: `labo/sensor/macmini/{temp,cpu,disco,uptime}`. Publica su propio discovery, así aparece en HA como el dispositivo **Servidor**. Cada 10 min, además, arma desde los CSV del logger las últimas 24 h y las publica retenidas en `labo/historial/macmini/{temp,cpu,disco}`, para el Historial del HomeDeck |
| `homelab-logger` | Guarda `labo/sensor/#` en CSV (`~/homelab/logs`) |
| `homelab-presencia` | Ping al celular por su MAC; publica `labo/presencia/celular` (ver [`presencia/`](presencia)) |
| `mac-autoencendido` | Hace que el Mac **vuelva a prender solo tras un corte de luz** |
| `cron` → `backup-servidor.sh` | Respaldo semanal (domingos 04:00) de HA, broker y `.env` en el **disco externo**, rotando 24 |

Todos los servicios de Python usan un **único entorno virtual**: `~/venv`
(paho-mqtt, requests, tinytuya, bleak, aiomqtt).

## El disco externo de los respaldos

Desde el **30-09-2026** hay un Hitachi de 232 GB enchufado al Mac mini, con
tres particiones:

| Partición | Formato | Monta en | Para qué |
|---|---|---|---|
| `respaldo` | ext4, 100 GB | `/mnt/respaldo` | los respaldos del home-lab |
| `windows` | NTFS, 66 GB | `/mnt/windows` | trabajar desde Windows |
| `linux` | ext4, 67 GB | `/mnt/linux` | trabajar desde Linux |

NTFS y no exFAT para la de Windows porque **tiene journal**: en un disco que se
enchufa y desenchufa, un corte a mitad de escritura no lo deja corrupto. Linux
la escribe igual, con `ntfs3`.

Dos decisiones del `fstab` que no son opcionales en esta máquina:

- **Se montan por UUID**, no por `/dev/sdb1`. Ese nombre depende del orden en
  que el kernel ve los discos: basta enchufar otra cosa al arrancar para que
  cambie y el respaldo se escriba en el lugar equivocado.
- **`nofail`**, o arrancar sin el disco deja al Mac mini colgado esperándolo —
  y no tiene pantalla para que nadie se entere. Con
  `x-systemd.device-timeout=10` además no regala 90 segundos de arranque.

### El script se niega a correr sin el disco

Si `/mnt/respaldo` no está montado, esa ruta es un **directorio vacío en el
disco interno**. Escribir ahí daría un respaldo con nombre y fecha correctos,
viviendo justo donde no debe, y nadie se enteraría hasta necesitarlo. Por eso
lo primero que hace el script es `mountpoint -q` y, si falla, sale sin escribir
nada.

Por lo mismo su **log vive en el disco interno** (`~/backup-servidor.log`):
tiene que poder escribirse justo cuando el externo no está, que es cuando hay
algo que contar.

```bash
tail -20 ~/backup-servidor.log      # qué pasó en los últimos respaldos
ls -lh /mnt/respaldo/homelab/       # qué hay guardado
```

### El respaldo avisa cómo terminó

Negarse sin avisar a nadie es lo mismo que no respaldar. Del **04-10 al
15-11-2026** el disco externo estuvo desenchufado: el script se negó ocho
domingos seguidos y nadie se enteró, porque el único registro era el log.
Desde el 21-11-2026 avisa por dos lados:

| Quién | Cuándo | Por dónde |
|---|---|---|
| `backup-servidor.sh` | al terminar, salga bien o mal | retenidos `labo/respaldo/resultado` (`ok` o el motivo) y `labo/respaldo/ultimo_ok` (fecha ISO, solo cambia si salió bien); si falla, una alerta en `labo/alerta/respaldo` |
| HA, `respaldo_viejo` | cada día a las 09:00, si el último respaldo bueno tiene más de 8 días | `labo/alerta/respaldo` |

Las alertas llegan al celular (`homelab-push`) y al HomeDeck. En HA son dos
sensores del dispositivo **Servidor**: *Último respaldo* y *Respaldo*. El
script los anuncia solo por discovery.

Hacen falta las dos partes porque cubren fallas distintas. El script avisa
cuando corre y algo sale mal, pero si no corre (el Mac apagado el domingo a las
04:00, cron roto, el script borrado) no tiene cómo avisar. HA no sabe por qué
falló, pero sí cuántos días tiene el último respaldo bueno, sea cual sea la
causa. La fecha del último respaldo bueno se guarda también en
`~/backup-servidor.ultimo-ok`, en el disco interno, y se vuelve a publicar en
cada corrida: así sobrevive aunque el broker pierda sus retenidos.

### Qué guarda, además de HA y el broker

Desde el 21-11-2026 también guarda lo que obligaba a rehacer cosas a mano
después de reinstalar Debian:

| Ruta | Para qué |
|---|---|
| `/var/lib/bluetooth` | el emparejamiento del teclado MK-16 (sin esto se empareja de nuevo) |
| `/var/lib/tailscale` | la identidad del nodo: sin ella se da de alta de nuevo y **cambia de IP** (pasó el 20-09-2026) |
| `/etc/fstab`, `/etc/NetworkManager/system-connections` | los discos por UUID y la IP fija |
| `/etc/sudoers.d`, `~/.ssh/authorized_keys` | `sudo` sin contraseña y la entrada por clave |
| `docker-inspect.json` (en la raíz del archivo) | cómo estaban lanzados `homeassistant` y `couchdb-livesync`: imagen, red, volúmenes y variables |

> El archivo tiene **todos los secretos del servidor** (las claves de Tuya, el
> broker, el permiso del PC, la identidad de Tailscale). Por eso sigue solo en
> el disco externo, al lado del Mac. Una copia fuera de la casa tendría que ir
> cifrada (por ejemplo con `age`); quedó pendiente a propósito.

Se guardan **24** y no 4: pesan ~125 MB, o sea unos 3 GB en total, y con cuatro
sólo se podía volver un mes atrás. Ahora se llega a medio año.

## Qué está abierto

Los puertos que el Mac expone **a toda la LAN**, y por qué:

| Puerto | Qué | Por qué está abierto |
|---|---|---|
| 22 | SSH | administración. Solo con clave: sin root, sin contraseña ([`ssh/`](ssh)) |
| 1883 | MQTT | los nodos y los PC viven en la LAN, no hay alternativa |
| 8123 | Home Assistant | el panel, desde el celular y desde afuera por Tailscale |
| 18555 | go2rtc | viene dentro de HA (`default_config`); sin cámaras no hace nada |

Todo lo demás escucha **solo en `127.0.0.1`**, aunque el cliente que lo usa
viva en el mismo Mac:

- **5984** — CouchDB (Obsidian). Desde afuera se entra solo por
  `tailscale serve`, en `https://homelab.<tailnet>.ts.net:6984`, que existe
  únicamente dentro de la tailnet.
- **631** (CUPS) y el resto, igual.

> **Ojo con Docker y los cortafuegos.** Los puertos que publica Docker se
> saltan `ufw`: escribe sus propias reglas en nftables, por debajo. Por eso acá
> la defensa es *no publicar* lo que no hace falta, en vez de publicarlo y
> taparlo después.

El **20-09-2026** se dieron de baja `homelab-cam` y `homelab-gallery`: la
cámara se retiró del home-lab hace meses y la galería seguía viva en el 8088,
sirviendo fotos viejas a quien pasara. Sus scripts y unidades se borraron el 20-11-2026; si el nodo vuelve, están en
el historial de git: `git log --all -- archivo/camara`.

## Dispositivos y red

Los dispositivos y su protocolo están en
[`docs/arquitectura.md`](../docs/arquitectura.md#los-dispositivos). Sus MAC,
la configuración del router y las **reservas DHCP** no van en el repo público:
están en `privado/OPERACION.md`, que queda solo en local. Las claves
locales de Tuya viven **solo en el Mac**: `~/homelab/tuya*.env` (chmod 600) y
`~/devices.json`. Para sumar un dispositivo:
[`tuya/AGREGAR-AMPOLLETA.txt`](tuya/AGREGAR-AMPOLLETA.txt).

Si el Mac cambia de IP: actualizar `HostName` en `~/.ssh/config`,
limpiar la huella vieja con `ssh-keygen -R <ip>`, y recordar que el firmware de
los nodos ESP y `pc/pc_agente.py` llevan la IP del broker fija.

## Entrar desde afuera de la casa (Tailscale)

El servidor está en una **tailnet** privada, así que se llega a él desde
cualquier lado sin abrir un solo puerto en el router:

| | |
|---|---|
| Nombre en la tailnet | `homelab.<tailnet>.ts.net` (MagicDNS activo) |
| IP de Tailscale | `100.88.254.118` |
| Home Assistant afuera | **http://homelab.<tailnet>.ts.net:8123** |
| Obsidian (CouchDB) | **https://homelab.<tailnet>.ts.net:6984**, por `tailscale serve` (HTTPS activado en la tailnet el 01-10-2026) |

En el celular y en el PC alcanza con tener el cliente de Tailscale conectado;
en casa también funciona esa dirección, porque Tailscale arma la conexión
directa por la LAN (medido: 165 ms por IP, 414 ms por nombre).

```bash
sudo tailscale up --hostname=homelab --accept-dns=false
```

- **`--accept-dns=false` a propósito**: sin eso, Tailscale se adueña del
  `/etc/resolv.conf` del servidor, y si la tailnet se cae el servidor se queda
  sin DNS (adiós actualizaciones, clima, todo). Los nombres MagicDNS los
  resuelven igual los clientes (celular, PC), que es donde hacen falta.
- **Al re-autenticar, el nodo cambia de IP.** Pasó el 20-09-2026: el servidor
  había sido borrado de la tailnet (`tailscaled` repetía `404: node not found`)
  y al darlo de alta otra vez pasó de `100.108.150.11` a `100.88.254.118`. Por
  eso conviene usar **el nombre MagicDNS y no la IP** en la app del celular.
- En Home Assistant, esa dirección va en *Ajustes → Sistema → Red* como **URL
  externa** (la interna sigue siendo `http://192.168.1.104:8123`).
- **La clave del nodo vence el 19-03-2027.** Ese día el servidor se cae de la
  tailnet y el acceso remoto muere en silencio, sin aviso previo y justo cuando
  no estás en casa para arreglarlo. Un servidor no debería tener vencimiento:
  conviene desactivárselo en https://login.tailscale.com/admin/machines → el
  nodo `homelab` → *Disable key expiry*.
- El dominio del servidor de coordinación es `controlplane.tailscale.**com**`;
  `tailscale.net` no existe y consultarlo da `NXDOMAIN`, que despista al
  diagnosticar.

## Particularidades del Mac (gotchas)

- **Encendido tras cortes de luz:** con Linux, el Mac queda apagado al volver la
  luz. Lo resuelve `mac-autoencendido.service`, que pone en 0 el bit `AFTERG3_EN`
  del registro `0xa4` del controlador LPC Intel (`00:1f.0`, `8086:9c43`), tocando
  solo ese bit (máscara `01`). Verificar: `sudo setpci -s 00:1f.0 0xa4.b` → `08`.
- **GNOME quedó instalado por error.** Está desactivado (`multi-user.target`) y la
  suspensión **enmascarada** (la pantalla de login de GNOME duerme la máquina
  sola). **No desinstalarlo:** arrastra a NetworkManager, que maneja la red, y el
  Mac quedaría sin red y sin SSH.
- **La IP es fija en el servidor, no una reserva del router.** El rango DHCP del
  router es `.81`–`.100`, así que `.104` no se la puede dar a nadie más. Está
  configurada en NetworkManager:

  ```bash
  nmcli con mod "Wired connection 1" ipv4.method manual \
      ipv4.addresses 192.168.1.104/24 ipv4.gateway 192.168.1.1 \
      ipv4.dns "<dns-1> <dns-2> 192.168.1.1" ipv4.ignore-auto-dns yes
  sudo systemd-run nmcli con up "Wired connection 1"
  ```

  Se hizo así porque el lease era de 8 h y el servidor es el punto del que cuelga
  todo (SSH, broker, HA). **Al cambiarla, correr `nmcli con up` con
  `systemd-run`**, no directo: la sesión SSH se corta en el medio y el comando
  queda a medias.
- **`sudo` sin contraseña** para `macmini` (como tenía la Pi), compensado con SSH
  **solo por clave** (`ssh/10-solo-clave.conf`).
- HA registra al arrancar `Missing required permissions for Bluetooth management`:
  es inofensivo. HA no usa Bluetooth (la tira la maneja `homelab-led` en el
  sistema) y no hay integración `bluetooth` configurada.
- Temperatura: el Mac tiene un único sensor, `thermal_zone0` = `x86_pkg_temp`
  (CPU), que es justo el que lee el monitor.
- **Un adaptador, dos Bluetooth.** El BT 4.0 del Mac es dual: maneja la tira
  por BLE y el teclado MK-16 por Bluetooth clásico **a la vez**, sin pisarse.
  El teclado está **emparejado** (PIN 1234) y eso vive en `/var/lib/bluetooth`:
  reinstalar Debian lo borra y hay que emparejarlo de nuevo (pasos en
  [`teclado/`](teclado/README.md#reconstruir-desde-cero)).
- **Tira LED y conexiones BLE "fantasma":** si el puente muere sin desconectar
  (reinicio del servicio, corte, deploy), BlueZ deja la tira conectada; con una
  conexión abierta la tira **deja de anunciarse** y el puente nuevo no la
  encuentra nunca. `led_ble.py` lo resuelve solo (`bluetoothctl disconnect` y
  reintenta). Diagnóstico manual: `bluetoothctl info <MAC de la tira>` →
  `Connected: yes` con el puente diciendo `INALCANZABLE`.

## Reconstruir desde cero

1. Debian 13 netinst (UEFI, modo DD con Rufus), usuario `macmini`, solo SSH +
   utilidades estándar. Autorizar la clave y activar `sudo` sin contraseña.
2. Paquetes: `mosquitto mosquitto-clients docker.io docker-compose python3-venv bluez rsync pciutils sqlite3`,
   y Tailscale con su instalador oficial (su identidad sale del respaldo).
3. `python3 -m venv ~/venv && ~/venv/bin/pip install -r requirements.txt` (copiar antes
   [`requirements.txt`](requirements.txt) al servidor: tiene las versiones que
   andaban, para que un reinstalado no baje un salto mayor que rompa un puente)
4. **Restaurar el último respaldo** del disco externo. Tiene todo lo que no se
   reinstala: `~/homelab` con los `.env`, la config de HA y las copias de las
   claves del firmware, el broker (usuarios y retenidos), las unidades de
   systemd, Tailscale, el emparejamiento Bluetooth del MK-16, la conexión de red
   con la IP fija, sudoers y las claves de SSH:
   ```bash
   sudo mkdir -p /mnt/respaldo && sudo mount LABEL=respaldo /mnt/respaldo
   A=$(ls -1t /mnt/respaldo/homelab/homelab-*.tar.gz | head -1); echo "$A"
   sudo tar -xzf "$A" -C / --exclude=etc/fstab --exclude=home-assistant_v2.db \
        --exclude=ficha-servidor.txt --exclude=docker-inspect.json
   tar -xzOf "$A" home-assistant_v2.db > /home/macmini/homelab/ha-config/home-assistant_v2.db
   tar -xzOf "$A" etc/fstab | grep /mnt/ | sudo tee -a /etc/fstab   # solo los discos externos
   sudo systemctl daemon-reload && sudo systemctl restart mosquitto
   ```
   **`/etc/fstab` NO se restaura entero:** el del respaldo tiene el UUID del
   disco raíz viejo, y con él un Debian recién instalado no vuelve a arrancar.
   Solo se suman sus líneas de `/mnt/`. Para ver qué había (servicios, versión
   de HA, paquetes del venv): `tar -xzOf "$A" ficha-servidor.txt`; cómo estaban
   lanzados los contenedores: `tar -xzOf "$A" docker-inspect.json`.

   [`restaurar.sh`](restaurar.sh) es otra cosa: armó este Mac desde el paquete
   de la Pi en la migración de septiembre de 2026. Ese paquete vivía en el PC,
   que se formateó; queda solo como registro de cómo se hizo.
5. Las unidades de [`systemd/`](systemd) ya vienen en el respaldo: activarlas
   (`sudo systemctl enable --now homelab-tuya homelab-tuya-switch@luz_pieza homelab-led homelab-teclado homelab-push homelab-monitor homelab-logger homelab-presencia homelab-graficos.timer`),
   levantar CouchDB (`docker compose up -d` en `~/homelab/obsidian`) y lanzar HA:
   ```bash
   sudo docker run -d --name homeassistant --restart unless-stopped --network host --log-opt max-size=10m --log-opt max-file=3 -e TZ=America/Santiago -v /home/macmini/homelab/ha-config:/config -v /etc/localtime:/etc/localtime:ro ghcr.io/home-assistant/home-assistant:stable
   ```
   `--log-opt` limita el registro de Docker a 3 archivos de 10 MB, como el de
   CouchDB. El contenedor de hoy se creó sin eso y no rota (solo se fija al
   crearlo): se suma la próxima vez que se recree, por ejemplo al actualizar HA.
   Si `docker logs` falla con `invalid character '\x00'` (un corte de luz a
   mitad de una escritura), `sudo truncate -s 0 $(docker inspect -f '{{.LogPath}}' homeassistant)`.
6. `ssh/10-solo-clave.conf` → `/etc/ssh/sshd_config.d/`, validar con `sudo sshd -t`.
