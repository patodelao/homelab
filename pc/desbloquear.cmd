@echo off
REM Desbloquea la sesion reconectandola a la consola. La corre, como SYSTEM, la
REM tarea "HomeLab - desbloquear" cuando el agente deja el evento 1000 (ya
REM validada la firma del pedido). Averigua sola el id de la sesion de consola:
REM depender del dato del evento dejaba el id vacio y reconectaba la sesion 0
REM (la de SYSTEM), no la del usuario. Visto el 14-10-2026.
setlocal
set "S="
for /f "tokens=3" %%a in ('query session ^| findstr /i /c:"console"') do set "S=%%a"
set "LOG=%ProgramData%\HomeLab\desbloqueo.log"
REM Ojo al escribir el log: "%S%>>" con S=1 hace que cmd lea "1>>" como una
REM redireccion y se coma el numero. Por eso va un espacio antes del >>.
if not defined S (
  echo %DATE% %TIME% sin sesion de consola >>"%LOG%"
  exit /b 1
)
echo %DATE% %TIME% desbloqueando sesion %S% >>"%LOG%"
REM Desconectar y, tras unos segundos, reconectar a la consola: reconectar
REM apenas se desconecta choca con la pantalla de login que Windows levanta.
tsdiscon %S%
ping -n 9 127.0.0.1 >nul
tscon %S% /dest:console
set "RC=%ERRORLEVEL%"
echo %DATE% %TIME% tscon sesion %S% rc %RC% >>"%LOG%"
endlocal
