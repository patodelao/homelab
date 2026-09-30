# Retomar acá: el PC de escritorio dentro del home-lab

> Documento de traspaso, reescrito el **30-09-2026**. Lo dejó una sesión que
> trabajaba desde el **notebook** y no puede llegar a esta máquina. Si estás
> leyendo esto desde el PC de escritorio, las dos tareas de abajo son tuyas.
> Cuando estén hechas, actualizá este archivo o borralo.

## Dónde estás

| | |
|---|---|
| Esta máquina | **PC de escritorio**, `DESKTOP-131C7DL`, `192.168.1.91`, Windows |
| El servidor | Mac mini con Debian, `192.168.1.104` (HA, broker MQTT, puentes de luces) |
| El notebook | `DESKTOP-IKFJNFA`, `192.168.1.88` — de ahí vino este trabajo; **ahí vive el entorno de ESP-IDF** |
| El reloj | HomeDeck, `192.168.1.87` |
| Panel de HA | http://192.168.1.104:8123 |

El repo ya está clonado acá. **No compiles firmware desde esta máquina**: el
ESP-IDF está configurado en el notebook y el HomeDeck se actualiza por WiFi
desde allá.

---

## Tarea 1 — Actualizar el agente (5 minutos)

El HomeDeck estrenó un **temporizador de apagado**: un dial para elegir entre
20 segundos y una hora. El número viaja en la orden (`apagar:600`), y el agente
que corre en esta máquina es de antes: no entiende ese formato.

No está roto nada — el reloj manda `apagar` a secas cuando elegís la gracia por
defecto, justamente para no romperlo. Pero los tiempos a medida no funcionan
hasta que actualices.

En PowerShell **sin administrador**:

```powershell
cd $env:USERPROFILE\Downloads
iwr http://192.168.1.104:8123/local/homelab/pc_agente.py -OutFile pc_agente.py -UseBasicParsing
iwr http://192.168.1.104:8123/local/homelab/instalar.ps1 -OutFile instalar.ps1 -UseBasicParsing
powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1
```

> Se baja del servidor y no del repo a propósito: así esta máquina siempre
> instala la copia que está publicada, sin depender de que el repo local esté
> al día. Si preferís usar el repo, es `cd pc` y correr el `instalar.ps1` de
> ahí — es el mismo archivo.

Va a preguntar dos cosas: si `DESKTOP-131C7DL` es la máquina correcta (esa
pregunta existe porque el instalador se corrió en el equipo equivocado una vez
y apagó el que no era), y el usuario MQTT. Si ya hay credenciales guardadas no
las vuelve a pedir.

Verificar después:

```powershell
py verificar.py
```

Comprueba tres cosas en orden y dice cuál falla. Usa el comando `probar`, que
**no apaga nada**.

---

## Tarea 2 — El cancelar que no cancela (sin resolver)

Esto es lo importante, y está abierto.

**El síntoma:** se pide el apagado desde el HomeDeck, se toca *Cancelar
apagado*, y la máquina se apaga igual.

**Lo que ya se sabe**, reconstruido desde la base de datos de Home Assistant
(la automatización de la sirena escucha los mismos acks, así que quedó
registrado):

```
22:56:07  el agente se conecta al broker, como usuario fleet
22:57:45  llega "apagar:ok"   -> arranca la sirena roja de la tira LED
22:57:50  la sirena se corta  -> SOLO puede cortarla un "cancelar:ok"
22:57:51  el PC cierra su conexión, limpiamente
```

Descartado, con evidencia:

- **No es el ACL del broker.** El agente conecta como `fleet`; las órdenes le
  llegan.
- **No son dos agentes peleando.** En el log de mosquitto hay una sola conexión
  desde `.91`, nunca dos solapadas.
- **No es que la orden no llegue.** El PC contestó `cancelar:ok`, que es lo
  único que puede haber matado la sirena a los 5 segundos.

**Lo que no cierra:** el PC se fue **6 segundos** después de que arrancara la
cuenta. Una cuenta de 20 segundos no termina en 6, se cancele o no. Así que
además del cancelar que no cancela, la cuenta regresiva tampoco duró lo que
dice durar. Las dos cosas huelen a una sola causa.

### Por qué no se pudo saber más, y qué cambió

El agente corre con `pythonw.exe` para no mostrar una consola negra en cada
inicio de sesión, y eso significa que **todo lo que imprimía se perdía**.
Encima ejecutaba `shutdown` sin capturar su salida — justo donde Windows
explica sus negativas.

Desde el 21-09-2026 escribe en `%LOCALAPPDATA%\homelab\agente.log`: la hora de
cada orden, **el comando exacto, su código de salida y lo que contestó
Windows**. Con el agente actualizado (Tarea 1), reproducir el problema deja
evidencia.

### Cómo diagnosticarlo

**Primero**, mirá qué dice Windows del apagado anterior. El evento 1074 incluye
**quién lo pidió y con cuánto aviso**, que es el dato que falta:

```powershell
Get-WinEvent -FilterHashtable @{LogName='System'; Id=1074,6006,6008} -MaxEvents 8 |
  Format-List TimeCreated, Message
```

**Después**, reproducí: HomeDeck → PC → elegí un tiempo → *Apagar* → esperá
unos segundos → *Cancelar apagado*. Y leé:

```powershell
Get-Content "$env:LOCALAPPDATA\homelab\agente.log" -Tail 30
```

Tendría que verse algo así:

```
2026-09-30 22:57:45 orden recibida: apagar
2026-09-30 22:57:45 apagar: shutdown ... -> codigo 0
2026-09-30 22:57:50 orden recibida: cancelar
2026-09-30 22:57:50 cancelar: shutdown /a -> codigo 0
```

Las tres preguntas que ese log contesta y antes no:

1. ¿Llegó la orden de cancelar? (si no aparece, el problema está en el bus)
2. ¿Qué código devolvió `shutdown /a`? (≠ 0 significa que Windows se negó, y el
   mensaje capturado dice por qué)
3. ¿Con qué plazo se pidió el apagado? (si no son los segundos esperados, el
   problema está antes)

> Sospechas razonables que **todavía nadie verificó**: que Windows haya pasado
> el punto de no retorno antes de lo previsto, que *Inicio rápido* cambie el
> comportamiento de `/a`, o que algo más esté pidiendo el apagado. No inventes
> la causa: el log la va a decir.

---

## Lo que hay que saber antes de tocar nada

- **No corras el agente con el mismo `--nodo` en dos máquinas.** Comparten
  `client_id` y topic retenido, y las dos obedecen la orden de apagar. Ya pasó
  dos veces. Esta máquina va con el valor por defecto (`pc`); el notebook, si
  alguna vez se suma, con `--nodo note --nombre "Note"`.
- **Nunca pongas comandos para otra máquina en un bloque ejecutable.** La
  segunda vez que pasó lo de arriba fue por eso: las instrucciones venían con
  botón de ejecutar y se corrieron en el equipo desde el que se escribía.
- **No reescribas la historia de `main`.** Un `rebase` de commits ya subidos,
  seguido de `push --force`, deja el mismo contenido con hashes nuevos: cada
  otro clon queda "15 adelante y 17 atrás" de algo que en realidad ya tenía, y
  el `git pull` siguiente intenta fusionar todo contra todo. Pasó el
  21-09-2026 y costó media hora de forense para confirmar que no se perdía
  nada. Rebaseá sólo lo que todavía no subiste.
- **El nodo `pc` conserva el `unique_id` histórico** (`pc_escritorio`) para no
  romper la automatización del apagado de la TV. No lo cambies.
- **`instalar.ps1` va en UTF-8 CON BOM.** PowerShell 5.1 lee los `.ps1` sin BOM
  como ANSI y el guion largo parte las cadenas, con un error que señala una
  línea que se ve perfecta.
- **El broker tiene ACL desde el 20-09-2026.** `labo/nodo/+/cmd` exige
  credenciales; el resto sigue abierto en la LAN. Un `mosquitto_pub` denegado
  **devuelve 0 igual** y las denegaciones no se loguean salvo con
  `log_type all`: el único síntoma es silencio. Detalle en
  [`mosquitto/README.md`](mosquitto/README.md).
- **Si editás `pc_agente.py` o `instalar.ps1`, republicá la copia del
  servidor**, que es de donde se instalan las máquinas sin repo:
  `scp pc/pc_agente.py pc/instalar.ps1 homelab:/home/macmini/homelab/ha-config/www/homelab/`

## Si necesitás llegar al servidor

Casi todo el home-lab se administra por SSH contra el Mac mini. Desde el
notebook es `ssh homelab` (con clave, sin contraseña). Desde **esta** máquina
puede que no esté configurado. Dos caminos:

- **Copiar la clave del notebook** (misma persona, misma clave):
  `~/.ssh/id_ed25519_homelab` + la entrada `homelab` de `~/.ssh/config`.
- **Generar una nueva acá** (`ssh-keygen -t ed25519`) y autorizarla agregando la
  pública a `/home/macmini/.ssh/authorized_keys`, cosa que se puede hacer desde
  el notebook, que sí entra.

Ojo: el servidor acepta **solo clave**, no contraseña.

## Contexto del sistema

| Dónde | Qué hay |
|---|---|
| [`README.md`](README.md) | el mapa general: dispositivos, red, reservas DHCP, seguridad |
| [`pc/README.md`](pc/README.md) | este agente: topics, comandos, el temporizador, el log, por qué no se usa ping |
| [`mosquitto/README.md`](mosquitto/README.md) | el broker y hasta dónde llega su llave |
| [`servidor/README.md`](servidor/README.md) | el Mac mini: servicios, puertos abiertos, respaldos, Tailscale |
| [`homeassistant/README.md`](homeassistant/README.md) | automatizaciones, presencia, el panel |
| [`nodos/homedeck/README.md`](nodos/homedeck/README.md) | el reloj: herramientas, gestos, OTA |

Los topics que usa todo esto:

```
labo/nodo/pc/estado    -> online / offline (retenido, con Last Will)
labo/nodo/pc/cmd       <- apagar · apagar:<segundos> · cancelar · bloquear · probar
labo/nodo/pc/ack       -> apagar:ok · cancelar:ok · <cmd>:error · desconocido:<x>
```

## Pendientes que NO son de esta máquina

Para que no los persigas desde acá:

- **Las zonas de HA.** `depa` y `Home` están a 5 metros una de otra con 100 m de
  radio cada una: el celular vive dentro de las dos y salir a la esquina sigue
  contando como estar en casa. Se arregla en *Ajustes → Áreas y zonas*, y lo
  tiene que hacer el usuario.
- **Reservas DHCP** en el router: la ampolleta y el interruptor se mudan solos
  de IP (ver el README principal).
- **Los respaldos del servidor viven en el mismo disco que protegen.**
