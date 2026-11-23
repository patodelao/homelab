# instalar-inicio.ps1 — el PC entra solo a la sesion, y el guardia decide si se queda abierta.
#
# Corre COMO ADMINISTRADOR, en el PC de escritorio, con el usuario de siempre
# (el que va a entrar solo). Hace tres cosas:
#
#   1. Guarda la contrasena como secreto LSA "DefaultPassword": cifrada, que es
#      como la guarda el propio Windows para el inicio automatico. NUNCA en el
#      registro en texto plano, y nunca pasa por la linea de comandos.
#   2. Activa el inicio automatico (Winlogon\AutoAdminLogon) para este usuario.
#   3. Registra la tarea "HomeLab - guardia de inicio", que al entrar corre
#      guardia.py: sin un permiso firmado del HomeDeck, bloquea la sesion.
#   4. Registra la tarea "HomeLab - desbloquear", que corre como SYSTEM cuando
#      el agente deja un evento (ya validada la firma) y reconecta la sesion a
#      la consola sin el PIN, igual que el autologon del arranque.
#
# Para volver atras (borra el secreto, apaga el inicio automatico y la tarea):
#   powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar-inicio.ps1 -Deshacer
#
# OJO: el secreto LSA protege contra quien mira el registro, NO contra quien se
# lleva el disco: sin BitLocker se descifra desde otro sistema. Ver pc/README.md.
#
# Va en UTF-8 CON BOM, igual que instalar.ps1: PowerShell 5.1 lee los .ps1 sin
# BOM como ANSI y las tildes rompen las cadenas.
param([switch]$Deshacer, [switch]$SoloDesbloqueo)

# --- 0. No desde la terminal de la app de Claude ---------------------------
# Esa terminal vive dentro de una app MSIX: lo que escribe en %LOCALAPPDATA% va
# a una copia privada de la app (Packages\Claude_*\LocalCache), no a la carpeta
# real. Asi nacieron las dos permiso.key distintas del 30-09 al 14-10-2026.
# Va antes de Start-Transcript, que ya escribe en %LOCALAPPDATA%. Mismo freno
# que en instalar.ps1.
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
    Write-Host "Correlo en una PowerShell COMO ADMINISTRADOR (Win+X -> Terminal (administrador)):" -ForegroundColor Yellow
    Write-Host "  cd `"$PSScriptRoot`"" -ForegroundColor Yellow
    Write-Host "  powershell -NoProfile -ExecutionPolicy Bypass -File .\instalar-inicio.ps1" -ForegroundColor Yellow
    exit 1
}

$ErrorActionPreference = 'Stop'
$dir   = Join-Path $env:LOCALAPPDATA 'homelab'
$tarea = 'HomeLab - guardia de inicio'
$tareaUnlock = 'HomeLab - desbloquear'
$wl    = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon'
Start-Transcript -Path (Join-Path $dir 'instalar-inicio.log') -Append | Out-Null

function Salir($msg, $codigo = 1) {
    Write-Host ''
    Write-Host $msg
    Stop-Transcript | Out-Null
    Read-Host 'Enter para cerrar' | Out-Null
    exit $codigo
}

function Registrar-Desbloqueo {
    # El origen de eventos y la tarea SYSTEM que reconecta la sesion a la
    # consola. El agente deja el evento (id 1000) con el id de sesion, ya
    # validada la firma; esta tarea lo dispara y hace el tscon. El XML vive en
    # desbloquear-tarea.xml, al lado de este script: una sola copia.
    if (-not [System.Diagnostics.EventLog]::SourceExists('HomeLab')) {
        New-EventLog -LogName Application -Source 'HomeLab'
        Write-Host 'Origen de eventos HomeLab registrado.'
    }
    # El .cmd que hace el tscon vive en ProgramData: lo corre SYSTEM, y ahi
    # tambien deja su log (desbloqueo.log).
    $pd = Join-Path $env:ProgramData 'HomeLab'
    New-Item -ItemType Directory -Path $pd -Force | Out-Null
    $cmd = Join-Path $PSScriptRoot 'desbloquear.cmd'
    if (-not (Test-Path $cmd)) { Salir "Falta desbloquear.cmd al lado de este script ($PSScriptRoot)." }
    Copy-Item $cmd (Join-Path $pd 'desbloquear.cmd') -Force
    $xml = Join-Path $PSScriptRoot 'desbloquear-tarea.xml'
    if (-not (Test-Path $xml)) { Salir "Falta desbloquear-tarea.xml al lado de este script ($PSScriptRoot)." }
    Register-ScheduledTask -TaskName $tareaUnlock -Xml (Get-Content $xml -Raw) -Force | Out-Null
    Write-Host "Tarea '$tareaUnlock' registrada."
}

$yo = [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not ([Security.Principal.WindowsPrincipal]$yo).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Salir 'Esto necesita correr como administrador.'
}

# Solo la tarea de desbloqueo, sin tocar la contrasena ni el inicio automatico.
# Para agregarla a una instalacion que ya tenia el guardia.
if ($SoloDesbloqueo) {
    Registrar-Desbloqueo
    Salir 'Listo: tarea de desbloqueo instalada.' 0
}

# --- LSA: guardar / borrar un secreto sin que toque disco en claro ------------
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class HomelabLsa {
    [StructLayout(LayoutKind.Sequential)]
    struct UStr { public ushort Length; public ushort MaximumLength; public IntPtr Buffer; }
    [StructLayout(LayoutKind.Sequential)]
    struct ObjAttr { public int Length; public IntPtr RootDirectory; public IntPtr ObjectName;
                     public uint Attributes; public IntPtr SecurityDescriptor; public IntPtr Qos; }
    [DllImport("advapi32.dll")] static extern uint LsaOpenPolicy(IntPtr sys, ref ObjAttr oa, uint acc, out IntPtr h);
    [DllImport("advapi32.dll")] static extern uint LsaStorePrivateData(IntPtr h, ref UStr key, IntPtr data);
    [DllImport("advapi32.dll")] static extern uint LsaClose(IntPtr h);
    [DllImport("advapi32.dll")] static extern int LsaNtStatusToWinError(uint s);

    static UStr Nombre(string s) {
        UStr u = new UStr();
        u.Buffer = Marshal.StringToHGlobalUni(s);
        u.Length = (ushort)(s.Length * 2);
        u.MaximumLength = (ushort)(s.Length * 2 + 2);
        return u;
    }

    // clave = puntero a UTF-16 (un BSTR de SecureString), bytes = su largo.
    // clave = IntPtr.Zero borra el secreto.
    public static void Guardar(string nombre, IntPtr clave, int bytes) {
        ObjAttr oa = new ObjAttr();
        IntPtr h;
        uint st = LsaOpenPolicy(IntPtr.Zero, ref oa, 0x00000020 /*POLICY_CREATE_SECRET*/, out h);
        if (st != 0) throw new System.ComponentModel.Win32Exception(LsaNtStatusToWinError(st));
        UStr k = Nombre(nombre);
        IntPtr pDato = IntPtr.Zero;
        try {
            if (clave != IntPtr.Zero) {
                UStr d = new UStr();
                d.Buffer = clave; d.Length = (ushort)bytes; d.MaximumLength = (ushort)bytes;
                pDato = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(UStr)));
                Marshal.StructureToPtr(d, pDato, false);
            }
            st = LsaStorePrivateData(h, ref k, pDato);
            if (st != 0 && !(clave == IntPtr.Zero && st == 0xC0000034 /*no existia*/))
                throw new System.ComponentModel.Win32Exception(LsaNtStatusToWinError(st));
        } finally {
            if (pDato != IntPtr.Zero) Marshal.FreeHGlobal(pDato);
            Marshal.FreeHGlobal(k.Buffer);
            LsaClose(h);
        }
    }
}
'@

# --- deshacer ------------------------------------------------------------------
if ($Deshacer) {
    [HomelabLsa]::Guardar('DefaultPassword', [IntPtr]::Zero, 0)
    Set-ItemProperty $wl -Name AutoAdminLogon -Value '0'
    Remove-ItemProperty $wl -Name DefaultPassword -ErrorAction SilentlyContinue
    Unregister-ScheduledTask -TaskName $tarea -Confirm:$false -ErrorAction SilentlyContinue
    Unregister-ScheduledTask -TaskName $tareaUnlock -Confirm:$false -ErrorAction SilentlyContinue
    Salir 'Listo: sin contraseña guardada, sin inicio automático y sin guardia ni desbloqueo.' 0
}

# --- antes de tocar nada ---------------------------------------------------------
# Misma regla que instalar.ps1: ya se corrio una vez en el equipo equivocado.
Write-Host ''
Write-Host "Equipo:  $env:COMPUTERNAME"
Write-Host "Usuario: $($yo.Name)"
Write-Host ''
Write-Host 'Esto guarda tu contraseña (cifrada) para que ESTE PC entre solo a tu sesión.'
Write-Host 'Sin un permiso del HomeDeck, el guardia la bloquea a los pocos segundos.'
if ((Read-Host '¿Es el PC de escritorio y quieres seguir? (s/N)') -notmatch '^[sS]') {
    Salir 'Cancelado, no se tocó nada.' 0
}

# Con "Requerir Windows Hello" activo, Windows ignora el inicio automático.
# El interruptor de Configuración es el de "solo cuentas Microsoft", y con una
# cuenta local no deja cambiarlo (20-11-2026, Windows 11 recien instalado). Es
# el mismo valor del registro: se cambia a mano, no lo toca este script.
$hkHello = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\PasswordLess\Device'
$hello = (Get-ItemProperty $hkHello -ErrorAction SilentlyContinue).DevicePasswordLessBuildVersion
if ($hello -eq 2) {
    Salir ('Sigue activo "Requerir el inicio de sesión con Windows Hello". Desactívalo en ' +
           'Configuración > Cuentas > Opciones de inicio de sesión. Si ahí no se puede ' +
           '(pasa con cuentas locales), en esta misma consola de administrador:' + "`n`n" +
           "    Set-ItemProperty '$hkHello' -Name DevicePasswordLessBuildVersion -Value 0" + "`n`n" +
           'y vuelve a correr esto. El PIN sigue funcionando igual.')
}

foreach ($f in 'pc_agente.py', 'mqtt.env') {
    if (-not (Test-Path (Join-Path $dir $f))) { Salir "Falta $f en $dir (correr antes instalar.ps1)." }
}

# El guardia se copia siempre desde al lado de este script: asi una version
# vieja no queda vigilando.
$origen = Join-Path $PSScriptRoot 'guardia.py'
if (-not (Test-Path $origen)) { Salir "Falta guardia.py al lado de este script ($PSScriptRoot)." }
Copy-Item $origen (Join-Path $dir 'guardia.py') -Force
Write-Host 'guardia.py copiado.'

# La clave del permiso: 32 bytes al azar, en hex. Solo se crea si no existe:
# cambiarla obliga a regrabar el HomeDeck.
$fclave = Join-Path $dir 'permiso.key'
if (-not (Test-Path $fclave)) {
    $bytes = New-Object byte[] 32
    [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($bytes)
    [IO.File]::WriteAllText($fclave, (($bytes | ForEach-Object { $_.ToString('x2') }) -join '') + "`n")
    Write-Host ''
    Write-Host 'Clave del permiso NUEVA en permiso.key. Hay que llevarla al servidor y al HomeDeck:'
    Write-Host '  scp "$env:LOCALAPPDATA\homelab\permiso.key" homelab:homelab/permiso-pc.key'
    Write-Host ''
} else {
    Write-Host 'permiso.key ya existia: se usa esa.'
}

# pythonw.exe: el mismo que usa el acceso directo del agente.
$lnk = Get-ChildItem ([Environment]::GetFolderPath('Startup')) -Filter 'HomeLab*.lnk' | Select-Object -First 1
if (-not $lnk) { Salir 'No encuentro el acceso directo del agente en Inicio (instalar.ps1).' }
$pythonw = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk.FullName).TargetPath

# --- la cuenta -----------------------------------------------------------------
# Winlogon necesita usuario y dominio tal como los espera cada tipo de cuenta:
#   Entra ID (la de la universidad): usuario = UPN,        dominio = AzureAD
#   local:                           usuario = nombre SAM, dominio = el equipo
# Hasta el 20-11-2026 el PC usaba la de Entra ID; el Windows 11 nuevo quedo con
# una cuenta local, y ahi "whoami /upn" falla y el script moria sin explicar.
# El SID dice cual es sin depender de whoami: los de Entra ID son S-1-12-1-*.
# Las cuentas Microsoft (outlook/hotmail) no estan probadas: mejor no adivinar.
$sid = $yo.User.Value
if ($sid -like 'S-1-12-1-*') {
    $usuario = "$(whoami /upn)".Trim()
    $dominio = 'AzureAD'
} else {
    $cuenta = Get-LocalUser -SID $sid -ErrorAction SilentlyContinue
    if (-not $cuenta -or "$($cuenta.PrincipalSource)" -ne 'Local') {
        Salir ("No sé configurar el inicio automático para $($yo.Name) " +
               "(tipo: $(if ($cuenta) { $cuenta.PrincipalSource } else { 'desconocido' })). " +
               'Sirve con una cuenta local o una de Entra ID. No se tocó nada.')
    }
    $usuario = $cuenta.Name
    $dominio = $env:COMPUTERNAME
}
if (-not $usuario) { Salir 'No pude averiguar el nombre de la cuenta. No se tocó nada.' }

# --- la contraseña -------------------------------------------------------------
Write-Host ''
Write-Host "Cuenta: $dominio\$usuario"
Write-Host 'Contraseña de la cuenta (NO el PIN):'
$c1 = Read-Host 'Contraseña' -AsSecureString
$c2 = Read-Host 'Repítela' -AsSecureString
$b1 = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($c1)
$b2 = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($c2)
try {
    $iguales = ($c1.Length -eq $c2.Length) -and ($c1.Length -gt 0) -and
               ([Runtime.InteropServices.Marshal]::PtrToStringBSTR($b1) -ceq
                [Runtime.InteropServices.Marshal]::PtrToStringBSTR($b2))
    if (-not $iguales) { Salir 'Las contraseñas no coinciden (o está vacía). No se tocó nada.' }
    [HomelabLsa]::Guardar('DefaultPassword', $b1, $c1.Length * 2)
} finally {
    [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($b1)
    [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($b2)
}
Write-Host 'Contraseña guardada como secreto LSA.'

# --- inicio automático ------------------------------------------------------------
Set-ItemProperty $wl -Name DefaultUserName   -Value $usuario
Set-ItemProperty $wl -Name DefaultDomainName -Value $dominio
Set-ItemProperty $wl -Name AutoAdminLogon    -Value '1'
# Nunca en texto plano, y sin contador que lo apague solo.
Remove-ItemProperty $wl -Name DefaultPassword -ErrorAction SilentlyContinue
Remove-ItemProperty $wl -Name AutoLogonCount  -ErrorAction SilentlyContinue
Write-Host 'Inicio automático activado.'

# --- el guardia ---------------------------------------------------------------
$accion  = New-ScheduledTaskAction -Execute $pythonw -Argument ('"' + (Join-Path $dir 'guardia.py') + '"') -WorkingDirectory $dir
$disparo = New-ScheduledTaskTrigger -AtLogOn -User $yo.Name
$quien   = New-ScheduledTaskPrincipal -UserId $yo.User.Value -LogonType Interactive -RunLevel Limited
# Prioridad 4 y no la 7 de siempre: tiene que ganarle al escritorio.
$ajustes = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
           -ExecutionTimeLimit (New-TimeSpan -Minutes 2) -Priority 4 -MultipleInstances IgnoreNew
Register-ScheduledTask -TaskName $tarea -Action $accion -Trigger $disparo -Principal $quien `
                       -Settings $ajustes -Force | Out-Null
Write-Host "Tarea '$tarea' registrada."

# --- el desbloqueo ---------------------------------------------------------------
# El agente corre como el usuario y no puede reconectar su propia sesion; eso
# solo lo hace SYSTEM. El agente, ya validada la firma del pedido, deja un
# evento (fuente HomeLab, id 1000) con el id de sesion, y la tarea -que dispara
# ese evento y corre como SYSTEM- la reconecta a la consola, que es lo que la
# desbloquea sin el PIN.
Registrar-Desbloqueo

Salir 'Listo. Pruébalo apagando el PC y encendiéndolo desde el HomeDeck.' 0
