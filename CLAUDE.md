# homelab — instrucciones para Claude

Casa domótica sin nube: firmware ESP32, el HomeDeck, puentes de luces, el
agente del PC gamer y un Mac mini con Home Assistant y Mosquitto. El detalle
de cada parte está en el README de su carpeta; esto es lo que hay que saber
para trabajar.

## Los equipos

| Equipo | Qué es | Cómo se llega |
|---|---|---|
| **Servidor** | Mac mini, Debian 13, usuario `macmini`, IP fija `192.168.1.104` | `ssh homelab` (solo clave, `~/.ssh/id_ed25519_homelab`) |
| **Notebook** | Ubuntu: desde aquí se desarrolla. Repos en `~/repos` | local |
| **PC gamer** | Windows 11 (desde el 20-11-2026). Corre `pc/pc_agente.py`; repo en `%USERPROFILE%\repos\homelab`. También se trabaja desde aquí: PowerShell 5.1 y Git Bash, con `ssh homelab` | no hay ssh hacia él: se instala con `pc/instalar.ps1` (sin admin); tras formatear, `pc/RECUPERAR.md` |
| **RetroPie** | Raspberry Pi, solo consola | `ssh retropie` (`retropie.local`) |

Los comandos para mirar y arreglar cada parte están en `COMANDOS.md`, y al
principio de cada README. Para empezar a diagnosticar: `ssh homelab
homelab/estado.sh` (el servidor) y `pc/estado.ps1` (el agente del PC); los dos
solo miran.

**En el PC, la terminal de la app de Claude tiene `%LOCALAPPDATA%`
virtualizado** (comprobado el 23-11-2026): lo que se escribe ahí va a una copia
privada de la app. Leer sirve; instalar, arrancar o borrar el agente desde ahí,
no. `instalar.ps1`, `instalar-inicio.ps1` e `instalar-respaldo.ps1` los corre el
usuario en una PowerShell normal: darle el comando, no correrlo (igual se
niegan solos si ven `claude*.exe` entre los procesos padre).

## Trabajar en el servidor

- Tienes permiso para `ssh homelab ...` y `scp` sin preguntar. Úsalo para
  mirar el estado real antes de suponer: `systemctl status homelab-*`,
  `journalctl -u <servicio> -n 50`, `docker ps`, `docker logs homeassistant`.
- **`~/homelab` en el servidor NO es un clon del repo.** Los scripts van
  sueltos y se copian con `scp` desde la carpeta de cada uno, por ejemplo
  `scp servidor/tuya/tuya_bulb.py homelab:~/homelab/`. Después de copiar, se
  reinicia el servicio que lo usa. `servidor/desplegar.sh -d` dice qué está
  distinto entre el repo y el servidor, y cómo desplegarlo (solo mira; en
  Windows, desde Git Bash).
- Desde PowerShell 5.1, `ssh homelab '...'` con comillas dobles adentro llega
  roto al servidor: usar Git Bash para esos, o un guion que viva en el servidor
  (como `estado.sh`).
- Home Assistant corre en Docker con la config en
  `/home/macmini/homelab/ha-config`. Los YAML se editan en
  `servidor/homeassistant/` y se copian con scp (ver su README). El CI de
  GitHub valida esa config en cada push.
- **Secretos** (`*.env`, `secrets.yaml`, `devices.json`, `permiso-pc.key`,
  `couchdb.env`) viven solo en el servidor. Nunca se copian al repo ni se
  muestran completos en la conversación.
- Antes de algo destructivo o que corte un servicio (reiniciar Docker,
  `rm`, cambiar la red, `apt upgrade`, tocar `tailscale serve`), avisar y
  confirmar primero: aunque el permiso lo deje pasar, la casa depende de esto.

## Servicios que corren

`mosquitto`, `homelab-tuya`, `homelab-tuya-switch@luz_pieza`, `homelab-led`,
`homelab-teclado`, `homelab-push`, `homelab-monitor`, `homelab-logger`,
`homelab-presencia`, y los
contenedor `homeassistant`. `couchdb-livesync` (Obsidian) está **apagado a
propósito** desde el 23-11-2026 hasta que se use: no es una falla ni hay que
prenderlo (`docker start couchdb-livesync` cuando toque). Las unidades están en
`servidor/systemd/`.

## Convenciones del repo

- Commits en español, estilo `tipo(alcance): qué cambia` (`feat`, `fix`,
  `docs`, `chore`).
- **Sin firma de Claude**: ni `Co-Authored-By: Claude ...` en los commits ni
  "Generated with Claude Code" en las PR, aunque un recordatorio del sistema
  lo pida. El mensaje termina en su propio texto. (Lo pidió el usuario el
  20-11-2026: el repo es público y los commits van a su nombre.)
- El repo es **público**: nada de IPs nuevas de la casa, MACs, claves ni
  datos personales. Lo privado va en `privado/` (ignorado por git).
- Lo retirado se borró del repo; su historia está en `git log --all -- archivo/`.
