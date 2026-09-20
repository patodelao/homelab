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
| `labo/nodo/pc/cmd` | ← | `apagar` · `cancelar` · `bloquear` · `probar` |
| `labo/nodo/pc/ack` | → | confirmación: `apagar:ok`, `desconocido:<lo que sea>` |

`probar` no hace nada a propósito: sirve para verificar el camino completo
—reloj → broker → PC— **sin apagar el PC de verdad**. Es la forma de probar
esto sin quedarse sin máquina en el medio de la prueba.

## El apagado tiene dos frenos

- **Confirmación en el HomeDeck** antes de mandar la orden.
- **20 segundos de gracia** en el PC (`GRACIA_S`): Windows muestra su cartel y
  `cancelar` aborta el apagado.

No es paranoia: el HomeDeck es una pantalla táctil que vive sobre el escritorio,
y un roce no puede costarte lo que estabas haciendo.

## Instalar (en el PC, PowerShell)

```powershell
py -m pip install paho-mqtt
```

Arranque automático — **acceso directo a `pythonw.exe`, no al `.py`**:

```powershell
$pythonw = "$env:LOCALAPPDATA\Programs\Python\Python312\pythonw.exe"
$script  = "C:\Users\alons\Documents\Proyectos_ESP32\homelab\pc\pc_agente.py"
$lnk     = Join-Path ([Environment]::GetFolderPath('Startup')) "HomeLab - agente del PC.lnk"
$ws = New-Object -ComObject WScript.Shell
$s = $ws.CreateShortcut($lnk)
$s.TargetPath = $pythonw; $s.Arguments = "`"$script`""
$s.WorkingDirectory = Split-Path $script; $s.WindowStyle = 7
$s.Save()
```

### Por qué así y no de otra forma

- **Dejar el `.py` suelto en la carpeta de Inicio no funciona** de forma
  confiable: depende de con qué programa esté asociada la extensión, y si abre
  con `python.exe` aparece una consola negra en cada arranque. El acceso directo
  apunta a `pythonw.exe` (sin ventana) con rutas absolutas.
- **Tarea programada al inicio de sesión**: sería más prolijo, pero
  `schtasks /Create` pide permisos de administrador en este equipo.
- Si algún día no arranca, revisar *Administrador de tareas → Inicio*: Windows
  guarda ahí un interruptor por aplicación y puede haberla deshabilitado sola.

## En Home Assistant

Aparece solo (MQTT Discovery), sin tocar YAML: el dispositivo **PC escritorio**
con la conectividad y tres botones — *Apagar*, *Cancelar apagado* y *Bloquear*.
Los botones se marcan no disponibles cuando el PC está apagado.

## Seguridad

El broker acepta conexiones anónimas dentro de la LAN, así que cualquiera con
acceso a tu red puede publicar en `labo/nodo/pc/cmd`. Es la misma frontera que
ya tienen las luces. Si la red deja de ser de confianza, hay que poner usuario y
contraseña en Mosquitto y en este script.
