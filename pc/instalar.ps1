# instalar.ps1 — deja este PC dentro del home-lab, en un solo paso.
#
# Instala el agente (presencia + apagado por MQTT), lo deja arrancando solo con
# Windows y lo pone en marcha. Correr en PowerShell, SIN administrador.
#
#   .\instalar.ps1                                  -> el PC de escritorio
#   .\instalar.ps1 -Nodo note -Nombre "Note"        -> otra maquina
#
# Es idempotente: correrlo dos veces no duplica nada.
#
# OJO al editarlo: este archivo va en UTF-8 CON BOM. PowerShell 5.1 (el que
# trae Windows 10) lee los .ps1 sin BOM como ANSI, y ahi los acentos y el guion
# largo se decodifican mal; peor todavia, el ultimo byte del guion largo cae en
# el codigo de una comilla y parte las cadenas ("falta el terminador").

param(
    [string]$Nodo   = "pc",
    [string]$Nombre = "",
    [string]$Broker = "192.168.1.104"
)

$ErrorActionPreference = "Stop"
$destino = Join-Path $env:LOCALAPPDATA "homelab"
$agente  = Join-Path $destino "pc_agente.py"
$lnk     = Join-Path ([Environment]::GetFolderPath('Startup')) "HomeLab - agente del PC.lnk"

function Paso($t) { Write-Host "`n== $t" -ForegroundColor Cyan }

# --- 0. No desde la terminal de la app de Claude ---------------------------
# Esa terminal vive dentro de una app MSIX: lo que escribe en %LOCALAPPDATA% y
# %APPDATA% va a una copia privada de la app (Packages\Claude_*\LocalCache), no
# a la carpeta que usa Windows al iniciar sesion, y lo que arranca muere con la
# app. Instalar desde ahi parece funcionar y no instala nada: paso del 09 al
# 13-10-2026 y se volvio a comprobar el 23-11-2026. Se busca claude*.exe entre
# los procesos padre. Va primero, antes de escribir nada.
function Get-AncestroClaude([int]$Desde = $PID) {
    $p = Get-CimInstance Win32_Process -Filter "ProcessId=$Desde"
    for ($i = 0; $i -lt 15 -and $p; $i++) {
        if ($p.Name -like "claude*.exe") { return $p }
        if ($p.ParentProcessId -le 4) { return $null }
        $padre = Get-CimInstance Win32_Process -Filter "ProcessId=$($p.ParentProcessId)"
        # Un "padre" mas nuevo que el hijo es un PID reciclado: la cadena se corto.
        if (-not $padre -or $padre.CreationDate -gt $p.CreationDate) { return $null }
        $p = $padre
    }
    return $null
}
if (Get-AncestroClaude) {
    Write-Host "Esto corre dentro de la app de Claude, y desde ahi no se instala nada:" -ForegroundColor Red
    Write-Host "lo que escribe va a una copia privada de la app, no a la carpeta real." -ForegroundColor Red
    Write-Host "Correlo en una PowerShell normal (Win+X -> Terminal), sin administrador:" -ForegroundColor Yellow
    Write-Host "  cd `"$PSScriptRoot`"" -ForegroundColor Yellow
    Write-Host "  powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1" -ForegroundColor Yellow
    exit 1
}

# --- 1. La maquina correcta ------------------------------------------------
# Esto se instala pocas veces y en la maquina equivocada sale caro: dos equipos
# con el mismo --nodo comparten el topic de ordenes, asi que el boton "Apagar
# PC" apaga los dos. Ya paso dos veces, la segunda porque el comando de
# instalacion venia en un bloque con boton de ejecutar y se corrio en el
# equipo desde el que se estaba escribiendo, no en el de destino.
#
# La confirmacion es a prueba de distraidos a proposito: si no hay nadie que
# conteste (corrido desde un script), Read-Host devuelve vacio y se cancela.
Paso "Maquina"
Write-Host "  Vas a instalar el nodo '$Nodo' en: $env:COMPUTERNAME" -ForegroundColor Yellow
if ($Nodo -eq "pc") {
    Write-Host "  Ese es el nodo del PC DE ESCRITORIO: es el que apaga el boton." -ForegroundColor Yellow
}
$respuesta = Read-Host "  Es esta la maquina correcta? (s/N)"
if ($respuesta -notmatch '^[sSyY]') {
    Write-Host "  Cancelado. Corre esto EN la maquina que corresponda." -ForegroundColor Red
    Write-Host "  Para otra maquina:  .\instalar.ps1 -Nodo note -Nombre `"Note`"" -ForegroundColor Yellow
    exit 1
}

# --- 2. Python -------------------------------------------------------------
Paso "Python"
$pythonw = $null
try {
    $pythonw = & py -c "import sys,os;print(os.path.join(os.path.dirname(sys.executable),'pythonw.exe'))" 2>$null
} catch { }
if (-not $pythonw -or -not (Test-Path $pythonw)) {
    Write-Host "  No encontre Python. Instalalo y volve a correr esto:" -ForegroundColor Yellow
    Write-Host "    winget install Python.Python.3.14 Python.Launcher" -ForegroundColor Yellow
    Write-Host "  (o desde python.org, marcando 'Add Python to PATH')" -ForegroundColor Yellow
    exit 1
}
Write-Host "  $pythonw"

# --- 3. paho-mqtt ----------------------------------------------------------
Paso "Biblioteca MQTT"
# Sin --upgrade a proposito: si ya hay una version que funciona, no se toca.
& py -m pip install --quiet paho-mqtt
if ($LASTEXITCODE -ne 0) { Write-Host "  fallo pip" -ForegroundColor Red; exit 1 }
$v = & py -c "import paho.mqtt as p; print(getattr(p,'__version__','instalada'))"
Write-Host "  paho-mqtt $v"

# --- 4. El agente, en una ruta estable -------------------------------------
# Deliberadamente NO se deja en Descargas ni en el escritorio: si el archivo se
# mueve o se borra, el arranque automatico queda apuntando al vacio y el PC
# desaparece del home-lab sin avisar.
Paso "Copiando el agente"
New-Item -ItemType Directory -Force -Path $destino | Out-Null
$origen = Join-Path $PSScriptRoot "pc_agente.py"
if (-not (Test-Path $origen)) {
    Write-Host "  Falta pc_agente.py al lado de este script." -ForegroundColor Red
    Write-Host "  Bajalo con:  irm http://$Broker`:8123/local/homelab/pc_agente.py -OutFile pc_agente.py" -ForegroundColor Yellow
    exit 1
}
Copy-Item $origen $agente -Force
Write-Host "  $agente"

# --- 5. Credenciales del broker --------------------------------------------
# El ACL de Mosquitto le niega a los clientes anonimos el topic de ordenes, asi
# que sin usuario y clave este PC se anuncia igual pero NO se puede apagar desde
# el HomeDeck ni desde Home Assistant. Se guardan aca y no en la linea de
# comandos, que se ve entera en el Administrador de tareas.
Paso "Credenciales del broker"
$envFile = Join-Path $destino "mqtt.env"
if (Test-Path $envFile) {
    Write-Host "  ya estaban cargadas ($envFile)"
    Write-Host "  (para cambiarlas, borra ese archivo y volve a correr esto)"
} else {
    Write-Host "  El usuario se crea en el servidor con:"
    Write-Host "    sudo mosquitto_passwd /etc/mosquitto/passwd fleet" -ForegroundColor Yellow
    $usuario = Read-Host "  Usuario MQTT (Enter para seguir sin credenciales)"
    if ($usuario) {
        $sec = Read-Host "  Clave de $usuario" -AsSecureString
        $bstr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec)
        try {
            $clave = [Runtime.InteropServices.Marshal]::PtrToStringAuto($bstr)
        } finally {
            [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($bstr)
        }
        # WriteAllLines escribe UTF-8 SIN BOM a proposito: Set-Content -Encoding
        # utf8 en PowerShell 5.1 lo escribe CON BOM, y entonces la primera clave
        # del archivo le llega a Python con el BOM pegado a la clave y no matchea.
        [IO.File]::WriteAllLines($envFile, @("usuario=$usuario", "clave=$clave"))
        Write-Host "  guardadas en $envFile" -ForegroundColor Green
    } else {
        Write-Host "  sin credenciales: el PC se vera encendido/apagado," -ForegroundColor Yellow
        Write-Host "  pero no va a obedecer el boton de apagar." -ForegroundColor Yellow
    }
}

# --- 6. Arranque automatico ------------------------------------------------
# Acceso directo a pythonw.exe (sin ventana), NO el .py suelto: dejar el .py en
# la carpeta de Inicio depende de con que programa este asociada la extension, y
# si abre con python.exe aparece una consola negra en cada arranque.
Paso "Arranque con Windows"
$argumentos = "`"$agente`" --nodo $Nodo"
if ($Nombre) { $argumentos += " --nombre `"$Nombre`"" }

$ws = New-Object -ComObject WScript.Shell
$s = $ws.CreateShortcut($lnk)
$s.TargetPath       = $pythonw
$s.Arguments        = $argumentos
$s.WorkingDirectory = $destino
$s.WindowStyle      = 7
$s.Description      = "Presencia y apagado remoto del home-lab"
$s.Save()
Write-Host "  $lnk"

# Windows guarda un interruptor por aplicacion y a veces la deshabilita solo.
$k = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\StartupFolder"
if (Test-Path $k) {
    $p = Get-ItemProperty $k
    $p.PSObject.Properties | Where-Object { $_.Name -like "HomeLab*" -and $_.Value[0] -ne 2 } | ForEach-Object {
        Set-ItemProperty -Path $k -Name $_.Name -Value ([byte[]](2,0,0,0,0,0,0,0,0,0,0,0))
        Write-Host "  (estaba deshabilitado en Inicio: lo habilite)"
    }
}

# --- 7. Arrancarlo ahora ---------------------------------------------------
Paso "Poniendolo en marcha"
# Tambien python.exe, no solo pythonw: una corrida de prueba desde la consola
# ("py pc_agente.py", para ver los mensajes) queda viva con ese nombre. Dos
# agentes a la vez comparten client_id y el broker echa a uno cada vez que el
# otro entra; el estado retenido sigue diciendo "online", pero la suscripcion a
# cmd se cae a cada rato y el PC deja de obedecer. Se ve igual que un agente
# que no arranco, y verificar.py falla en el tercer paso.
Get-CimInstance Win32_Process -Filter "Name='pythonw.exe' OR Name='python.exe'" |
    Where-Object { $_.CommandLine -like "*pc_agente.py*" } |
    ForEach-Object { Write-Host "  (ya corria: lo reinicio)"; Stop-Process -Id $_.ProcessId -Force }
Start-Process -FilePath $pythonw -ArgumentList $argumentos -WindowStyle Hidden
Start-Sleep -Seconds 3

$proc = Get-CimInstance Win32_Process -Filter "Name='pythonw.exe'" |
        Where-Object { $_.CommandLine -like "*pc_agente.py*" }
if ($proc) {
    Write-Host "  corriendo (PID $($proc.ProcessId))" -ForegroundColor Green
} else {
    Write-Host "  NO quedo corriendo. Probalo con consola para ver el error:" -ForegroundColor Red
    Write-Host "    py `"$agente`" --nodo $Nodo" -ForegroundColor Yellow
    exit 1
}

# --- 8. Comprobacion -------------------------------------------------------
Paso "Comprobando el broker"
$t = Test-NetConnection -ComputerName $Broker -Port 1883 -WarningAction SilentlyContinue
if ($t.TcpTestSucceeded) {
    Write-Host "  $Broker`:1883 alcanzable" -ForegroundColor Green
} else {
    Write-Host "  NO se alcanza $Broker`:1883 — revisa la red" -ForegroundColor Red
}

Write-Host "`nListo. En Home Assistant aparece el dispositivo '$(if($Nombre){$Nombre}else{'PC escritorio'})'" -ForegroundColor Green
Write-Host "con su conectividad y los botones Apagar / Cancelar / Bloquear."
