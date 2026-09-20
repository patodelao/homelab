# Retomar acá: sumar el PC de escritorio al home-lab

> Documento de traspaso. Lo escribió una sesión anterior que trabajaba desde el
> **notebook** y no tenía acceso a esta máquina. Si estás leyendo esto desde el
> PC de escritorio, la tarea es tuya. Cuando esté hecha, borrá este archivo.

## Dónde estás

| | |
|---|---|
| Esta máquina | **PC de escritorio**, `192.168.1.91`, Windows |
| El servidor | Mac mini con Debian, `192.168.1.104` (HA, broker MQTT, puentes de luces) |
| El notebook | `192.168.1.88` — de ahí vino este trabajo; ahí vive el entorno de ESP-IDF |
| Panel de HA | http://192.168.1.104:8123 |

El repo ya está clonado acá, así que **no hay que descargar nada**.

## La tarea

Que este PC se pueda **apagar desde el HomeDeck** (el reloj redondo del
escritorio) y desde Home Assistant. Todo el código ya está escrito y probado;
falta instalarlo en esta máquina, que es la única a la que la sesión anterior no
podía llegar.

### 1. Instalar

```powershell
cd pc
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1
```

Verifica Python, instala `paho-mqtt`, copia el agente a `%LOCALAPPDATA%\homelab`,
crea el acceso directo en la carpeta de Inicio, lo arranca y comprueba el broker.
Correrlo dos veces no duplica nada. **No necesita administrador.**

Si falta Python, el propio script lo dice: `winget install Python.Python.3.12`.

### 2. Verificar

```powershell
py verificar.py
```

Comprueba tres cosas en orden y dice cuál falla: que el broker responda, que
este PC figure encendido, y que obedezca órdenes. Usa el comando `probar`, que
**no apaga nada** — existe para poder verificar el camino completo sin quedarse
sin máquina a mitad de la prueba.

### 3. Probarlo de verdad

En el HomeDeck: **menú → PC → Apagar PC → Sí**. Tiene que aparecer el cartel de
Windows con la cuenta regresiva de 20 segundos. Si te arrepentís, el reloj
muestra "Cancelar apagado" mientras corre.

En HA aparece solo el dispositivo **PC escritorio**, con su conectividad y los
botones *Apagar*, *Cancelar apagado* y *Bloquear*.

## Lo que hay que saber antes de tocar nada

- **No corras el agente con el mismo `--nodo` en dos máquinas.** Comparten
  `client_id` y topic retenido: el broker echa a una y el estado queda mintiendo.
  Esta máquina va con el valor por defecto (`pc`). El notebook, si alguna vez se
  suma, va con `--nodo note --nombre "Note"`. Ya pasó una vez: el agente quedó
  instalado en el notebook publicándose como "PC escritorio".
- **El apagado tiene dos frenos a propósito**: confirmación en la pantalla del
  HomeDeck y 20 segundos de gracia en Windows (`GRACIA_S` en `pc_agente.py`).
  El HomeDeck es táctil y vive sobre el escritorio; un roce no puede costar lo
  que estabas haciendo.
- **El nodo `pc` conserva el `unique_id` histórico** (`pc_escritorio`) para no
  romper la automatización del apagado de la TV, que apunta a
  `binary_sensor.pc_escritorio`. No lo cambies.
- **`instalar.ps1` va en UTF-8 CON BOM.** PowerShell 5.1 lee los `.ps1` sin BOM
  como ANSI y el guion largo termina partiendo las cadenas, con un error que
  señala una línea que se ve perfecta.
- Si editás `pc_agente.py` o `instalar.ps1`, hay una copia publicada en el
  servidor para instalar en máquinas sin el repo. Republicar con:
  `scp pc/pc_agente.py pc/instalar.ps1 homelab:/home/macmini/homelab/ha-config/www/homelab/`

## Si necesitás llegar al servidor

Casi todo el home-lab se administra por SSH contra el Mac mini. Desde el
notebook eso es `ssh homelab` (con clave, sin contraseña). Desde **esta**
máquina probablemente no esté configurado. Dos caminos:

- **Copiar la clave del notebook** (misma persona, misma clave):
  `~/.ssh/id_ed25519_homelab` + la entrada `homelab` de `~/.ssh/config`.
- **Generar una nueva acá** (`ssh-keygen -t ed25519`) y autorizarla en el
  servidor agregando la pública a `/home/macmini/.ssh/authorized_keys`, cosa que
  se puede hacer desde el notebook, que sí entra.

Ojo: el servidor acepta **solo clave**, no contraseña (`ssh/10-solo-clave.conf`).

## Contexto del sistema, si hace falta

| Dónde | Qué hay |
|---|---|
| [`README.md`](README.md) | el mapa general: dispositivos, red, reservas DHCP |
| [`pc/README.md`](pc/README.md) | este agente en detalle: topics, comandos, por qué no se usa ping |
| [`servidor/README.md`](servidor/README.md) | el Mac mini: servicios, respaldos, acceso remoto por Tailscale |
| [`nodos/homedeck/`](nodos/homedeck/README.md) | el reloj: sus cinco herramientas y cómo actualizarlo por WiFi |
| [`voz/README.md`](voz/README.md) | el asistente de voz local (Whisper + Piper), hoy sin micrófono |
| [`nodos/PROXIMOS-NODOS.md`](nodos/PROXIMOS-NODOS.md) | qué conviene sumar después, y qué no |

Los topics que usa todo esto:

```
labo/nodo/pc/estado    -> online / offline (retenido, con Last Will)
labo/nodo/pc/cmd       <- apagar · cancelar · bloquear · probar
labo/nodo/pc/ack       -> confirmación de cada orden
```

## Estado al momento del traspaso (20-09-2026)

Funcionando: las tres luces (ampolleta del living, luz de techo y tira LED de la
pieza), sus automatizaciones, el asistente de voz desde el celular, el HomeDeck
con sus cinco herramientas, el acceso remoto por Tailscale y el respaldo semanal
del servidor.

Pendiente, además de esta tarea:

- Probar el OTA del HomeDeck de punta a punta (compila y el endpoint responde,
  pero todavía no se subió un firmware por WiFi).
- Las reservas DHCP en el router (ver la tabla del README principal).
- El asistente de voz quedó sin palabra de activación: el micrófono USB era
  prestado y volvió a este PC.
