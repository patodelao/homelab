# Recuperar el PC de escritorio después de formatearlo

> Paso a paso para devolverle al PC su lugar en el home-lab partiendo de
> Windows recién instalado. Pensado para leerse **desde otra máquina**, porque
> la que se está recuperando todavía no tiene nada.

## La buena noticia primero

El PC **no guarda nada irreemplazable**. Todo lo que hace en el home-lab sale
de tres lugares que sobreviven a un formateo:

| Qué | Dónde vive fuera del PC |
|---|---|
| El código (`pc_agente.py`, `guardia.py`, los instaladores) | el repo, en GitHub |
| La clave del broker (usuario `fleet`) | el `secrets.h` del HomeDeck, y HA |
| La clave del permiso (`permiso.key`) | el servidor: `~/homelab/permiso-pc.key` |

Lo único que se pierde de verdad son tus archivos personales. El rol del PC
dentro de la casa se rearma en unos quince minutos.

## Qué hace el PC en el home-lab

Conviene tenerlo claro antes de empezar, porque define qué hay que reinstalar:

1. **Se anuncia** encendido o apagado por MQTT, con Last Will. De eso dependen
   la presencia y la automatización que apaga la TV.
2. **Obedece órdenes** desde el HomeDeck y desde HA: apagar (con temporizador),
   cancelar, bloquear.
3. **Entra solo a la sesión** al encenderse a distancia, y un guardia la bloquea
   si el HomeDeck no firmó el permiso.

Los tres los da el mismo par de scripts. Si sólo querés el 1 y el 2, con el
primer instalador alcanza.

---

## Paso 0 — Lo que necesitás a mano

- El PC con Windows instalado y en la red de casa.
- **Otra máquina** con acceso al servidor (`ssh homelab`), para sacar las dos
  claves. El notebook sirve.
- Si el servidor también se perdió: empezá por
  [`servidor/README.md`](../servidor/README.md), que explica cómo restaurarlo
  desde el respaldo que está en su disco de copia. Sin servidor no hay a qué conectarse.

## Paso 1 — Python

```powershell
winget install Python.Python.3.14 Python.Launcher
```

Cerrá y abrí la terminal para que tome el PATH. Comprobá con `py --version`.
Probado el 20-11-2026 en Windows 11 25H2 con Python 3.14 y paho-mqtt 2.2.0.

## Paso 2 — El repo

```powershell
winget install Git.Git
New-Item -ItemType Directory -Force $env:USERPROFILE\repos | Out-Null
cd $env:USERPROFILE\repos
git clone https://github.com/patodelao/homelab.git
```

## Paso 3 — Las dos claves

Son lo único que no está en el repo, a propósito: son secretos.

> **Atajo si respaldaste el PC antes de formatear.** Si el respaldo local
> incluye la carpeta `%LOCALAPPDATA%\homelab` del Windows anterior, copiá sus
> dos archivos (`mqtt.env` y `permiso.key`) a esa misma carpeta en el Windows
> nuevo **antes** del paso 4. El instalador los ve, no pide nada, y el paso 5
> reusa la clave del permiso (no hay que regrabar el HomeDeck). Así se
> recuperó el PC al pasar a Windows 11. Si no tenés ese respaldo, seguí con lo
> de abajo.

**La del broker.** Es la del usuario `fleet`. La tenés en el `secrets.h` del
HomeDeck (en la máquina donde compilás el firmware, `MQTT_PASS`) o en Home
Assistant, en *Ajustes → Dispositivos → MQTT → Configurar*. No hace falta
copiarla a mano: el instalador la pide y la guarda.

**La del permiso**, desde la máquina que sí entra al servidor:

```bash
ssh homelab cat homelab/permiso-pc.key
```

Guardala, la vas a necesitar en el paso 5.

> Si esa copia tampoco está, se puede generar una nueva — pero entonces hay que
> **regrabar el HomeDeck** con la clave nueva en su `secrets.h`
> (`PC_PERMISO_KEY`), porque es un secreto compartido entre los dos. Mientras no
> coincidan, el guardia bloquea la sesión siempre.

## Paso 4 — El agente

```powershell
cd $env:USERPROFILE\repos\homelab\pc
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1
```

Correlo **sin administrador**: el acceso directo de inicio, el registro y el
agente son del usuario, y un agente lanzado desde una consola de administrador
queda corriendo con esos permisos hasta el próximo reinicio.

Va a preguntar dos cosas:

- **Si ésta es la máquina correcta.** Tiene que decir el nombre del PC de
  escritorio. Esa pregunta existe porque el instalador se corrió una vez en el
  equipo equivocado y apagó el que no era. Ojo: al formatear, Windows le pone
  un nombre nuevo al equipo (`DESKTOP-XXXXXXX`), así que el que muestra no va a
  ser el de antes. Lo que importa es que sea el PC de escritorio.
- **El usuario y la clave del broker**: `fleet` y la del paso 3. (No los
  pide si ya están guardados, por ejemplo si usaste el atajo del paso 3.)

Con esto ya funcionan la presencia y el apagado desde el reloj. Verificá:

```powershell
py verificar.py
```

Comprueba tres cosas en orden y dice cuál falla. Usa el comando `probar`, que
**no apaga nada**.

## Paso 5 — El encendido a distancia y el guardia

Sólo si querés que el PC entre solo a la sesión al encenderlo desde el reloj.

Antes de correr el instalador, poné la clave del paso 3 en su lugar, para que
**no genere una nueva** (si usaste el atajo del paso 3 ya está: saltate esto):

```powershell
$dir = "$env:LOCALAPPDATA\homelab"
New-Item -ItemType Directory -Force -Path $dir | Out-Null
Set-Content -Path "$dir\permiso.key" -Value "<la-clave-del-paso-3>" -NoNewline
```

Desactivá *Configuración → Cuentas → Opciones de inicio de sesión → "Requerir
el inicio de sesión con Windows Hello"* (el PIN sigue funcionando). Un Windows
recién instalado lo trae activado, y con eso Windows ignora el inicio
automático; el instalador se niega a seguir. Para comprobarlo, esto tiene que
dar `0`:

```powershell
(Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\PasswordLess\Device').DevicePasswordLessBuildVersion
```

Con una **cuenta local**, Configuración no deja desactivarlo: el interruptor
es el de "solo cuentas Microsoft" (pasó el 20-11-2026). Es el mismo valor, así
que se cambia directo en el registro, en la PowerShell de administrador del
paso siguiente (para volver atrás, `-Value 2`):

```
Set-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\PasswordLess\Device' -Name DevicePasswordLessBuildVersion -Value 0
```

Y recién ahí, en una PowerShell **como administrador** (al revés que el paso 4,
y nunca desde la terminal de la app de Claude):

```powershell
cd $env:USERPROFILE\repos\homelab\pc
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar-inicio.ps1
```

Antes de pedir la contraseña muestra la cuenta que va a configurar: con una
cuenta local es `EQUIPO\usuario`; con la de la universidad (Entra ID), el
correo. La contraseña es la de esa cuenta, no el PIN.

Si dice *"permiso.key ya existía: se usa esa"*, quedó bien. Si dice *"Clave del
permiso NUEVA"*, la pusiste tarde: hay que llevar la nueva al servidor y al
HomeDeck.

> `instalar-inicio.ps1` **no instala el agente**, sólo verifica que ya esté. El
> orden importa: primero el paso 4, después éste.

## Paso 6 — Comprobar desde afuera

Desde la máquina que entra al servidor:

```bash
ssh homelab "mosquitto_sub -h 127.0.0.1 -t 'labo/nodo/pc/#' -v -W 5"
```

Tiene que aparecer `estado online` y `version` con la fecha del agente. Si la
versión es vieja, el paso 4 no copió lo que creías.

Y en el propio PC, el resumen de todo lo instalado (no tiene que marcar nada
con `!!`):

```powershell
cd $env:USERPROFILE\repos\homelab\pc
powershell -ExecutionPolicy Bypass -File .\estado.ps1
```

Y en el HomeDeck: **menú → PC**. Debería decir *encendido*, con el botón de
apagar disponible.

---

## Opcional: el entorno de desarrollo

Sólo si vas a compilar firmware desde este PC. No hace falta para que el
home-lab funcione.

- **ESP-IDF**: instalador gráfico de Espressif. Cuidado con dos cosas que ya
  mordieron: pide administrador **sólo** para los drivers USB (la placa
  Waveshare usa un CH343 que Windows ya trae, así que se puede saltar), y si
  queda a medio instalar, `export.ps1` aborta con *"tool ... has no installed
  versions"*. Se completa por terminal sin administrador; está documentado en
  [`firmware/homedeck/README.md`](../firmware/homedeck/README.md).
- **`secrets.h`**: no está en el repo. Sin él el build **falla a propósito**,
  con instrucciones. Copialo de la máquina donde ya compilás.

## Si el servidor también se perdió

Ese es otro runbook y va primero: el PC no tiene a qué conectarse sin broker.
Está en [`servidor/README.md`](../servidor/README.md), y el respaldo vive en el
disco de copia del servidor (USB, etiqueta `COPIA`), en la carpeta `homelab`. Incluye la configuración de Home
Assistant, los usuarios del broker, los `.env` con las claves de Tuya y la copia
de `permiso-pc.key`.
