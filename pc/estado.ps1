# estado.ps1 - el agente de este PC en una pantalla. Solo mira, no cambia nada.
#
# Contesta lo que cuesta averiguar a mano, sobre todo despues de un "git pull":
#   - corre el agente? cuantas copias? (dos a la vez se echan del broker)
#   - el instalado es el del repo, o hay que reinstalar?
#   - el que corre es el instalado, o arranco antes de copiarlo?
#   - estan las tareas, el acceso directo de Inicio y las claves?
#   - que dice el log?
#
#   cd $env:USERPROFILE\repos\homelab\pc
#   powershell -ExecutionPolicy Bypass -File .\estado.ps1
#
# Lo que esta mal sale con !!, y al lado el comando que lo arregla.
# Salida: 0 si todo esta bien, 1 si algo merece mirarse.
#
# Va en ASCII a proposito (sin tildes): PowerShell 5.1 lee los .ps1 sin BOM
# como ANSI, y asi no importa con que se guarde.

param([int]$Lineas = 10)

$dir     = Join-Path $env:LOCALAPPDATA "homelab"
$hayMal  = $false
$reinst  = "powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar.ps1"
function Bien($que, $dato) { Write-Host ("   {0,-30} {1}" -f $que, $dato) }
function Mal($que, $dato)  { Write-Host ("!! {0,-30} {1}" -f $que, $dato) -ForegroundColor Yellow; $script:hayMal = $true }
function Titulo($t)        { Write-Host "== $t" -ForegroundColor Cyan }
function Version($f) {
    if (-not (Test-Path $f)) { return $null }
    $m = Select-String -Path $f -Pattern '^VERSION\s*=\s*"([^"]+)"' | Select-Object -First 1
    if ($m) { $m.Matches[0].Groups[1].Value } else { "?" }
}
function Huella($f) { (Get-FileHash $f -Algorithm SHA256).Hash.Substring(0, 12).ToLower() }

# --- Desde donde se mira --------------------------------------------------
# La terminal de la app de Claude tiene %LOCALAPPDATA% virtualizado (MSIX): lo
# que se ESCRIBE desde ahi va a una copia privada. Para mirar sirve; para
# instalar, no (ver pc/README.md).
$p = Get-CimInstance Win32_Process -Filter "ProcessId=$PID"
$enClaude = $false
for ($i = 0; $i -lt 10 -and $p; $i++) {
    if ($p.Name -like "claude*.exe") { $enClaude = $true; break }
    $p = Get-CimInstance Win32_Process -Filter "ProcessId=$($p.ParentProcessId)"
}
if ($enClaude) {
    Write-Host "(Corriendo desde la terminal de la app de Claude: para mirar sirve," -ForegroundColor DarkGray
    Write-Host " pero instalar y arrancar el agente va en una PowerShell normal.)" -ForegroundColor DarkGray
}
$privada = Get-ChildItem "$env:LOCALAPPDATA\Packages" -Directory -Filter "Claude*" -ErrorAction SilentlyContinue |
           ForEach-Object { Join-Path $_.FullName "LocalCache\Local\homelab" } | Where-Object { Test-Path $_ }

# --- El proceso -----------------------------------------------------------
Titulo "Agente"
$procs = @(Get-CimInstance Win32_Process -Filter "Name='pythonw.exe' OR Name='python.exe'" |
           Where-Object { $_.CommandLine -like "*pc_agente.py*" })
$agente = Join-Path $dir "pc_agente.py"
if ($procs.Count -eq 0) {
    Mal "proceso" "no corre  ->  $reinst  (o abrir el acceso directo de Inicio)"
} else {
    if ($procs.Count -gt 1) {
        Mal "proceso" "$($procs.Count) copias: se echan del broker  ->  $reinst  (las cierra y deja una)"
    }
    foreach ($pr in $procs) {
        Bien "PID $($pr.ProcessId)" ("desde {0:dd-MM HH:mm}  {1}" -f $pr.CreationDate, $pr.Name)
        if ($pr.CommandLine -notlike "*$dir*") { Mal "  corre desde" "otra carpeta: $($pr.CommandLine)" }
        if ((Test-Path $agente) -and $pr.CreationDate -lt (Get-Item $agente).LastWriteTime) {
            Mal "  arranco" "antes de que se copiara el archivo: sigue con el viejo  ->  $reinst"
        }
    }
}

# --- Las versiones --------------------------------------------------------
Titulo "Version (repo / instalado)"
$enRepo = Join-Path $PSScriptRoot "pc_agente.py"
if (-not (Test-Path $agente)) {
    Mal "pc_agente.py" "no esta instalado en $dir  ->  $reinst"
} elseif ((Huella $enRepo) -eq (Huella $agente)) {
    Bien "pc_agente.py" "$(Version $agente), igual al repo"
} else {
    Mal "pc_agente.py" "repo $(Version $enRepo) / instalado $(Version $agente)  ->  $reinst"
}
foreach ($par in @(@("guardia.py", "instalar-inicio.ps1 (administrador)"),
                   @("respaldo_obsidian.py", "instalar-respaldo.ps1"))) {
    $inst = Join-Path $dir $par[0]
    if (-not (Test-Path $inst)) { Bien $par[0] "no instalado"; continue }
    if ((Huella (Join-Path $PSScriptRoot $par[0])) -eq (Huella $inst)) { Bien $par[0] "igual al repo" }
    else { Mal $par[0] "distinto del repo  ->  $($par[1])" }
}

# --- Arranque, tareas y claves ---------------------------------------------
Titulo "Arranque y tareas"
$lnk = Join-Path ([Environment]::GetFolderPath('Startup')) "HomeLab - agente del PC.lnk"
if (Test-Path $lnk) {
    $k = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\StartupFolder"
    $v = (Get-ItemProperty $k -ErrorAction SilentlyContinue).PSObject.Properties |
         Where-Object { $_.Name -like "HomeLab*" } | Select-Object -First 1
    if ($v -and $v.Value[0] -ne 2) { Mal "acceso directo de Inicio" "deshabilitado en Inicio  ->  $reinst" }
    else { Bien "acceso directo de Inicio" "ok" }
} else {
    Mal "acceso directo de Inicio" "no esta: no arranca con Windows  ->  $reinst"
}
$tareas = @(Get-ScheduledTask -TaskName "HomeLab*" -ErrorAction SilentlyContinue)
foreach ($t in $tareas) { Bien $t.TaskName $t.State }
Write-Host "   (HomeLab - desbloquear corre como SYSTEM: sin administrador puede no aparecer)" -ForegroundColor DarkGray

Titulo "Claves (solo si estan; nunca su contenido)"
if (Test-Path (Join-Path $dir "mqtt.env")) { Bien "mqtt.env" "ok" }
else { Mal "mqtt.env" "falta: no obedece ordenes  ->  $reinst (las pide)" }
$pk = Join-Path $dir "permiso.key"
if (Test-Path $pk) {
    $c = (Get-Content $pk -Raw).Trim()
    $h = [Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($c))
    Bien "permiso.key" ("huella " + (-join ($h | ForEach-Object { $_.ToString('x2') })).Substring(0, 12) + "  (tiene que dar igual en el servidor)")
} else {
    Bien "permiso.key" "no esta (solo hace falta para el guardia y el desbloqueo)"
}
if ($privada) { Mal "copia privada de Claude" "$privada  ->  no es la real; borrarla y reinstalar desde PowerShell normal" }

# --- El log ---------------------------------------------------------------
Titulo "agente.log (ultimas $Lineas lineas)"
$log = Join-Path $dir "agente.log"
if (Test-Path $log) { Get-Content $log -Tail $Lineas | ForEach-Object { "   $_" } }
else { Write-Host "   (no hay log todavia)" }

Write-Host ""
if ($hayMal) { Write-Host "Hay cosas marcadas con !!" -ForegroundColor Yellow; exit 1 }
Write-Host "Todo en orden." -ForegroundColor Green
exit 0
