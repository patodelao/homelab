# instalar-respaldo.ps1 — el respaldo diario, con historia, de las bovedas de Obsidian.
#
# Correr en PowerShell, SIN administrador, en el PC de escritorio (el unico que
# tiene las carpetas con punto de las bovedas). Antes tiene que estar instalado
# el agente (instalar.ps1): usa su Python y su mqtt.env para avisar.
#
#   .\instalar-respaldo.ps1
#
# Hace:
#   1. instala restic con winget (sin admin) si no esta
#   2. copia respaldo_obsidian.py a %LOCALAPPDATA%\homelab
#   3. crea la clave SSH del respaldo y muestra como autorizarla en el servidor
#   4. crea la clave del repositorio (la del cifrado) y pide guardarla en el
#      gestor de contrasenas: SIN ELLA EL RESPALDO NO SE PUEDE LEER
#   5. crea el repositorio en el servidor (si no estaba)
#   6. registra la tarea "HomeLab - respaldo de Obsidian", una vez al dia
#   7. corre el primer respaldo, con consola, para ver que anda
#
# Es idempotente: lo que ya existe (claves, repositorio, tarea) no se pisa.
#
# Va en UTF-8 CON BOM, igual que instalar.ps1: PowerShell 5.1 lee los .ps1 sin
# BOM como ANSI y las tildes rompen las cadenas.

param([string]$Servidor = "192.168.1.104")

# --- 0. No desde la terminal de la app de Claude ---------------------------
# Esa terminal vive dentro de una app MSIX: lo que escribe en %LOCALAPPDATA% va
# a una copia privada de la app (Packages\Claude_*\LocalCache), no a la carpeta
# real. Las claves del respaldo quedarian donde la tarea no las encuentra, y la
# del repositorio, sin la cual el respaldo no se lee, en un lugar que nadie mira.
# Va primero, antes de crear la carpeta. Mismo freno que en instalar.ps1.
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
    Write-Host "  powershell -ExecutionPolicy Bypass -File .\instalar-respaldo.ps1" -ForegroundColor Yellow
    exit 1
}

# "Continue" y no "Stop", a proposito: en PowerShell 5.1, con "Stop", cualquier
# linea que un programa externo escriba en stderr (ssh-keyscan anota ahi sus
# comentarios, restic su progreso) se vuelve un error que corta el script. Los
# programas externos se juzgan por $LASTEXITCODE, y los cmdlets que importan
# llevan -ErrorAction Stop.
$ErrorActionPreference = "Continue"
$destino = Join-Path $env:LOCALAPPDATA "homelab"
$script  = Join-Path $destino "respaldo_obsidian.py"
$claveSsh  = Join-Path $destino "respaldo-obsidian_ed25519"
$claveRepo = Join-Path $destino "respaldo-obsidian.pass"
$tarea = "HomeLab - respaldo de Obsidian"

function Paso($t) { Write-Host "`n== $t" -ForegroundColor Cyan }
function Fallar($t) { Write-Host "  $t" -ForegroundColor Red; exit 1 }

New-Item -ItemType Directory -Force -Path $destino -ErrorAction Stop | Out-Null

# --- 1. restic ---------------------------------------------------------------
Paso "restic"
$restic = Get-Command restic -ErrorAction SilentlyContinue
if (-not $restic) {
    $links = Join-Path $env:LOCALAPPDATA "Microsoft\WinGet\Links\restic.exe"
    if (-not (Test-Path $links)) {
        Write-Host "  no estaba: lo instalo con winget"
        winget install --exact --id restic.restic --accept-source-agreements --accept-package-agreements
        if (-not (Test-Path $links)) { Fallar "winget no dejo restic en $links. Instalalo a mano y volve a correr esto." }
    }
    $resticExe = $links
} else {
    $resticExe = $restic.Source
}
Write-Host "  $(& $resticExe version)"

# --- 2. Python y el script ---------------------------------------------------
Paso "Script del respaldo"
$pythonw = $null
try {
    $pythonw = & py -c "import sys,os;print(os.path.join(os.path.dirname(sys.executable),'pythonw.exe'))" 2>$null
} catch { }
if (-not $pythonw -or -not (Test-Path $pythonw)) { Fallar "No encontre Python. Corre primero instalar.ps1." }
$origen = Join-Path $PSScriptRoot "respaldo_obsidian.py"
if (-not (Test-Path $origen)) { Fallar "Falta respaldo_obsidian.py al lado de este script." }
Copy-Item $origen $script -Force -ErrorAction Stop
Write-Host "  $script"

# --- 3. La clave SSH ---------------------------------------------------------
# Por cmd y no directo: PowerShell 5.1 se come el argumento vacio de -N "" y
# ssh-keygen se queda preguntando una frase de paso que nadie va a escribir.
Paso "Clave SSH del respaldo"
if (-not (Test-Path $claveSsh)) {
    cmd /c "ssh-keygen -q -t ed25519 -N `"`" -C respaldo-obsidian@$env:COMPUTERNAME -f `"$claveSsh`""
    if ($LASTEXITCODE -ne 0) { Fallar "ssh-keygen fallo" }
    Write-Host "  creada" -ForegroundColor Green
} else {
    Write-Host "  ya estaba"
}
$pub = (Get-Content "$claveSsh.pub" -Raw).Trim()

# La huella del servidor, una vez: el respaldo corre con BatchMode y no puede
# contestar "yes" a nadie. En la LAN de la casa, confiar la primera vez basta.
$kh = Join-Path $env:USERPROFILE ".ssh\known_hosts"
New-Item -ItemType Directory -Force -Path (Split-Path $kh) | Out-Null
& ssh-keygen -F $Servidor -f $kh *> $null
if ($LASTEXITCODE -ne 0) {
    & ssh-keyscan -t ed25519 $Servidor 2>$null | Add-Content -Path $kh -Encoding ascii
    Write-Host "  huella de $Servidor guardada"
}

Write-Host ""
Write-Host "  Autorizala en el servidor. Desde el notebook, en el repo:" -ForegroundColor Yellow
Write-Host "    scp servidor/obsidian/preparar-respaldo.sh servidor/ssh/20-respaldo.conf homelab:/tmp/" -ForegroundColor Yellow
Write-Host "    ssh homelab sudo bash /tmp/preparar-respaldo.sh `"$pub`"" -ForegroundColor Yellow
Write-Host ""
Read-Host "  Enter cuando este hecho" | Out-Null

# --- 4. La clave del repositorio ---------------------------------------------
Paso "Clave del repositorio"
if (-not (Test-Path $claveRepo)) {
    $bytes = New-Object byte[] 32
    [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($bytes)
    $pass = [Convert]::ToBase64String($bytes)
    # Sin BOM (WriteAllText con UTF8Encoding($false)): restic leeria el BOM como
    # parte de la clave.
    [IO.File]::WriteAllText($claveRepo, $pass, (New-Object Text.UTF8Encoding($false)))
    Write-Host ""
    Write-Host "  GUARDALA AHORA en el gestor de contrasenas, como 'restic Obsidian':" -ForegroundColor Yellow
    Write-Host ""
    Write-Host "    $pass" -ForegroundColor White
    Write-Host ""
    Write-Host "  Si este PC muere, el respaldo esta entero en el servidor pero" -ForegroundColor Yellow
    Write-Host "  cifrado con esta clave. Sin ella no se puede leer, y no hay recuperacion." -ForegroundColor Yellow
    $ok = Read-Host "  Escribi 'guardada' cuando lo este"
    if ($ok -ne "guardada") {
        Remove-Item $claveRepo
        Fallar "Cancelado: borre la clave. Volve a correr esto cuando puedas guardarla."
    }
} else {
    Write-Host "  ya estaba ($claveRepo)"
}

# --- 5. El repositorio -------------------------------------------------------
Paso "Repositorio en el servidor"
& py $script --snapshots *> $null
if ($LASTEXITCODE -eq 0) {
    Write-Host "  ya existia"
} else {
    & py $script --init
    if ($LASTEXITCODE -ne 0) {
        Fallar "No se pudo crear. Probalo a mano: py `"$script`" --init  (revisa la clave en el servidor)"
    }
    Write-Host "  creado" -ForegroundColor Green
}

# --- 6. La tarea -------------------------------------------------------------
# Una vez al dia a las 13:00. StartWhenAvailable: si a esa hora el PC estaba
# apagado, corre apenas se prende (es lo normal en un PC que no esta siempre
# encendido). Solo con red, porque sin servidor no hay a donde respaldar.
Paso "Tarea programada"
$accion   = New-ScheduledTaskAction -Execute $pythonw -Argument "`"$script`"" -WorkingDirectory $destino
$disparo  = New-ScheduledTaskTrigger -Daily -At 13:00
$ajustes  = New-ScheduledTaskSettingsSet -StartWhenAvailable -RunOnlyIfNetworkAvailable `
              -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
              -ExecutionTimeLimit (New-TimeSpan -Hours 2) -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName $tarea -Action $accion -Trigger $disparo -Settings $ajustes `
    -Description "Respaldo con historia de Documents\Obsidian al servidor (restic). Ver pc/README.md." `
    -Force -ErrorAction Stop | Out-Null
Write-Host "  '$tarea' registrada (todos los dias, 13:00, o al prender si se paso)"

# --- 7. El primer respaldo ---------------------------------------------------
Paso "Primer respaldo"
& py $script
if ($LASTEXITCODE -ne 0) { Fallar "El primer respaldo fallo: mira el log en $destino\respaldo-obsidian.log" }

Write-Host "`nListo. En Home Assistant, el dispositivo 'PC escritorio' tiene" -ForegroundColor Green
Write-Host "'Ultimo respaldo Obsidian' y 'Respaldo Obsidian'."
