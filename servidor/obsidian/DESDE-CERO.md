# LiveSync desde cero

> Paso a paso para dejar Obsidian sincronizando en un **PC recién formateado**
> (o uno nuevo) y, si hace falta, para rearmar el CouchDB del servidor. Cada
> paso del equipo va en dos versiones: **Windows** (el PC gamer) y **Ubuntu**
> (el notebook). Las
> direcciones y rutas son las reales y no cambian. El *por qué* de cada cosa
> está en el [`README.md`](README.md). Esto es solo el *qué hacer*.

## Los datos fijos

| | |
|---|---|
| Servidor | `homelab` (Debian 13, usuario `macmini`), `ssh homelab` |
| Carpeta en el servidor | `/home/macmini/homelab/obsidian` (`~/homelab/obsidian`) |
| URL para Obsidian | `https://homelab.<tailnet>.ts.net:6984`, sin `/` al final |
| Usuario de CouchDB | `obsidian` |
| Clave de CouchDB | `ssh homelab cat homelab/obsidian/couchdb.env` → `COUCHDB_PASSWORD` |
| Bóvedas en el PC (Windows) | `%USERPROFILE%\Documents\Obsidian\Memoria de Título` y `...\Obsidian\homelab` |
| Bóvedas en el notebook (Ubuntu) | `~/Documentos/Obsidian/Memoria de Título` y `~/Documentos/Obsidian/homelab` |
| Bases | `Memoria de Título` → `memoria` · `homelab` → `homelab` |
| Cifrado | E2EE (V2) + *Obfuscate Properties*, iguales en todos los aparatos |
| Tailnet | `homelab`, el PC, el notebook (Ubuntu) y el celular |

## Antes de empezar: qué caso es

La bóveda vive entera **en cada aparato** y cifrada **en el servidor**. Según
qué se perdió, el camino cambia:

| Situación | Camino |
|---|---|
| Se formateó el PC, el servidor está bien | **Parte 2, caso A**: el PC *baja* las bóvedas del servidor |
| Se perdió el CouchDB (servidor rearmado) | **Parte 1** y después **Parte 2, caso B**: un aparato que tenga las bóvedas las *sube* |
| Las dos cosas | Parte 1 y caso B, con las bóvedas sacadas del respaldo o de otro aparato |

Para saber si el servidor está bien, desde cualquier aparato de la tailnet:

```powershell
try { Invoke-WebRequest https://homelab.<tailnet>.ts.net:6984/_up -UseBasicParsing -TimeoutSec 10 } catch { "HTTP " + [int]$_.Exception.Response.StatusCode }
```

```bash
curl -s -o /dev/null -w 'HTTP %{http_code}\n' -m 10 https://homelab.<tailnet>.ts.net:6984/_up   # Ubuntu
```

- **`HTTP 401`**: CouchDB está vivo y pide clave. La Parte 1 no hace falta.
- **Timeout o error de nombre**: Tailscale no está conectado en ese aparato,
  o el servidor no responde. Revisar con `ssh homelab docker ps`.

**Lo que hay que tener a mano** y no está en ningún aparato nuevo:

- **La passphrase E2EE**, en el gestor de contraseñas. Sin ella, lo que
  está en el servidor no se puede descifrar. Es la misma para las dos
  bóvedas, salvo que se haya puesto una distinta en cada una.
- Acceso a `ssh homelab` desde algún lado, para sacar la clave de CouchDB.

---

## Parte 1: el servidor (solo si CouchDB no está)

Si `ssh homelab docker ps` muestra `couchdb-livesync ... (healthy)`, saltarse
esta parte.

### 1.1 Paquetes

```bash
sudo apt install docker.io docker-compose jq curl
sudo usermod -aG docker macmini    # salir y volver a entrar por ssh
```

`docker compose` sale del paquete `docker-compose` de Debian. `docker.io` no
lo trae. Tailscale tiene que estar instalado y con la sesión iniciada. Eso
está en [`../servidor/README.md`](../README.md).

### 1.2 Los archivos

En el servidor, `~/homelab` **no es un clon del repo**. Los archivos se copian
desde el PC, parado en la carpeta del repo:

```bash
scp -r obsidian homelab:homelab/
```

### 1.3 Las claves

- **Si hay respaldo:** el `couchdb.env` está en el respaldo del servidor: un
  `.tar.gz` en `/mnt/datos/respaldo-homelab` del portátil, con el archivo en la ruta
  `home/macmini/homelab/obsidian/couchdb.env`.
  Restaurarlo con la misma clave evita reconfigurar los aparatos.
- **Si no hay:** generar claves nuevas. Después hay que poner la clave nueva
  en el plugin de cada aparato.

```bash
cd ~/homelab/obsidian
cp couchdb.env.example couchdb.env && chmod 600 couchdb.env
openssl rand -base64 33 | tr -d '/+=' | cut -c1-32   # → COUCHDB_PASSWORD
openssl rand -hex 32                                  # → COUCHDB_SECRET
nano couchdb.env
```

### 1.4 Levantarlo

```bash
cd ~/homelab/obsidian
sudo install -d -o 5984 -g 5984 couchdb/data couchdb/etc
docker compose up -d
./livesync-init.sh
sudo tailscale serve --bg --https=6984 http://127.0.0.1:5984
```

`livesync-init.sh` tiene que terminar en `listo.`. El `tailscale serve` queda
guardado y sobrevive a los reinicios. Si dice que HTTPS no está activado en la
tailnet: consola de Tailscale → *DNS* → *HTTPS Certificates* → *Enable*.

### 1.5 Comprobar

```bash
sudo tailscale serve status          # https://homelab.<tailnet>.ts.net:6984 (tailnet only) → proxy 127.0.0.1:5984
docker ps --filter name=couchdb      # couchdb-livesync ... (healthy)
```

Y desde el PC, el `Invoke-WebRequest` (o el `curl`) de arriba tiene que dar `HTTP 401`.

Con el CouchDB recién creado no hay bases. Las sube la **Parte 2, caso B**.

---

## Parte 2: el PC (Windows) o el notebook (Ubuntu)

### 2.1 Tailscale

```powershell
winget install Tailscale.Tailscale
```

En **Ubuntu** (paquete `tailscale` del repo oficial de Tailscale):

```bash
sudo tailscale up                    # abre el login en el navegador
sudo tailscale set --operator=$USER  # para usar Taildrop sin sudo
```

Iniciar sesión con la cuenta de siempre. Comprobar:

```powershell
tailscale status        # tiene que aparecer homelab
```

Y el `Invoke-WebRequest` (o el `curl`) de arriba tiene que dar `HTTP 401`.

### 2.2 Obsidian

```powershell
winget install Obsidian.Obsidian
```

En **Ubuntu**, con Flatpak. Ya trae permiso sobre `~` entero, así que ve
`~/Documentos` sin tocar nada:

```bash
flatpak install flathub md.obsidian.Obsidian
```

### 2.3 Las carpetas, fuera de cualquier nube

En **Ubuntu** no hay OneDrive que revisar. Solo cuidar que la carpeta no
quede dentro de algo montado por *Cuentas en línea* (Google Drive de GNOME):

```bash
mkdir -p ~/Documentos/Obsidian/{"Memoria de Título",homelab}
```

En **Windows**, antes de crear nada, revisar que *Documentos* no esté en OneDrive:

```powershell
(Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders').Personal
```

Tiene que decir `%USERPROFILE%\Documents`. Si dice algo con
`OneDrive`, usar otra carpeta, por ejemplo `%USERPROFILE%\Obsidian`.
Tampoco Google Drive (`G:\Mi unidad`): dos sincronizadores sobre los mismos
archivos se pisan.

```powershell
New-Item -ItemType Directory -Force "$env:USERPROFILE\Documents\Obsidian\Memoria de Título", "$env:USERPROFILE\Documents\Obsidian\homelab"
```

Lo que sigue se hace **una vez por bóveda**. Primero la Memoria, después
homelab.

### 2.4 Caso A: el servidor tiene las bóvedas (lo normal)

El PC entra como **dispositivo secundario** y baja todo.

> ⚠️ **Nunca *Overwrite remote* desde un PC con la carpeta vacía.** Eso
> reemplaza la bóveda del servidor por nada, y el vacío se propaga a la
> tablet y al celular.

1. Obsidian → *Abrir carpeta como bóveda* → `Documents\Obsidian\Memoria de
   Título` (en Ubuntu, `~/Documentos/Obsidian/Memoria de Título`), **vacía**.
2. *Community plugins* → activarlos → buscar **Self-hosted LiveSync** →
   instalar y activar.
3. Configurar el remoto. Hay dos formas:

   **Con setup URI (si hay otro aparato configurado):** en ese aparato, en
   la **misma bóveda**, correr el comando *Copy settings as a new setup URI*.
   Pide una passphrase para el URI, distinta de la del E2EE. Pasarlo por
   Taildrop al PC (en Ubuntu se recibe con `tailscale file get ~/Descargas`).
   En el PC nuevo: ajustes del plugin →
   **Connect with Setup URI** → pegar el URI y su passphrase.

   **A mano (si no hay otro aparato):** asistente en modo **manual** →
   remoto **CouchDB**:
   - URI `https://homelab.<tailnet>.ts.net:6984`
   - usuario `obsidian` y la clave del servidor
   - base `memoria` (o `homelab`)

   Después, *Remote Configuration* → *E2EE Configuration* → **Configure
   E2EE**: **End-to-End Encryption** con la passphrase del gestor y
   **Obfuscate Properties** marcado. Los dos tienen que estar **iguales**
   que en el servidor. Si no, no descifra o no encuentra los archivos.

4. Si el asistente pregunta, decir que es un **dispositivo secundario** o que
   **ya hay datos en el servidor**. Nunca *primer dispositivo*.
5. Si no empezó a bajar solo: pestaña **Maintenance** (🎛️) → *Reset
   Synchronisation information* → **Reset Synchronisation on This Device** →
   *Schedule and Restart*. Obsidian se reinicia y reconstruye todo desde el
   servidor.
6. Esperar a que termine. La Memoria pesa unos 165 MB.

### 2.5 Caso B: el servidor está vacío (CouchDB rearmado)

Un aparato que **tenga las bóvedas completas** las sube. Puede ser este PC,
con las carpetas restauradas desde un respaldo, o la tablet o el notebook si
siguen teniéndolas.

1. Abrir la bóveda (con sus archivos) e instalar el plugin, como en el caso A.
2. Configurar el remoto **a mano**, como en el paso 3 del caso A, con su base
   (`memoria` o `homelab`). Si la clave de CouchDB cambió, poner la nueva.
3. **Configure E2EE**: E2EE con passphrase y **Obfuscate Properties**,
   **antes** de subir nada.
4. Pestaña **Maintenance** (🎛️) → *Rebuilding Operations (Remote Only)* →
   **Overwrite remote**. Así este aparato pasa a ser el primero.
5. Los demás aparatos quedan apuntando a un servidor distinto. En cada uno:
   *Reset Synchronisation on This Device*, o configurarlo de nuevo con un
   setup URI nuevo.

### 2.6 Sincronización continua (el asistente la deja apagada)

En cada bóveda: pestaña de sincronización → *Synchronization Method* →
**LiveSync**, y activar **Sync on Startup**. Sin esto, la bóveda baja o sube
una vez y después no se entera de nada.

### 2.7 Comprobar

Archivos en la bóveda del PC (sin contar `.obsidian` ni carpetas con punto):

```powershell
$b = "$env:USERPROFILE\Documents\Obsidian\Memoria de Título"
(Get-ChildItem $b -Recurse -File -Force | Where-Object { $_.FullName.Substring($b.Length) -notmatch '\\\.' }).Count
```

Archivos en el servidor, y si quedó alguna ruta a la vista:

```powershell
$ids = (ssh homelab 'cd ~/homelab/obsidian && . ./couchdb.env && curl -s -u "$COUCHDB_USER:$COUCHDB_PASSWORD" http://127.0.0.1:5984/memoria/_all_docs' | ConvertFrom-Json).rows.id
"archivos: " + ($ids -like 'f:*').Count
"legibles: " + (($ids | Where-Object { $_ -notmatch '^[a-z]:' -and $_ -ne 'obsydian_livesync_version' }) -join ', ')
```

Lo mismo en **Ubuntu**:

```bash
b=~/Documentos/Obsidian/"Memoria de Título"
(cd "$b" && find . -type f -not -path '*/.*' | wc -l)
ssh homelab 'cd ~/homelab/obsidian && . ./couchdb.env && curl -s -u "$COUCHDB_USER:$COUCHDB_PASSWORD" http://127.0.0.1:5984/memoria/_all_docs' \
  | jq -r '.rows[].id' | tee /tmp/ids.txt | grep -c '^f:' | sed 's/^/archivos: /'
echo "legibles: $(grep -vE '^[a-z]:|^obsydian_livesync_version$' /tmp/ids.txt | paste -sd,)"
```

- Los dos números de `archivos` tienen que coincidir (el 02-10-2026 eran
  **131** en la Memoria y **27** en homelab).
- `legibles` tiene que salir **vacío**. Si salen rutas, falta *Obfuscate
  Properties*.

Para homelab, lo mismo cambiando la carpeta y la base.

### 2.8 Lo que LiveSync no trae

- **Carpetas con punto.** En la Memoria, `.generador` (los scripts de Python
  y `respaldo_lecturas`) y `.claude`. Hay que sacarlas del respaldo de la
  bóveda.
- **`.obsidian`**: otros plugins, tema y atajos. Se reinstalan a mano, salvo
  que se active *Customization sync*.

---

## Parte 3: la tablet y el celular

Igual que el caso A, pero en Android:

1. **Tailscale** desde Play Store, con la misma cuenta. Queda prendido.
   Para que vuelva solo después de un reinicio: Ajustes → VPN → Tailscale →
   *VPN siempre activada*, **sin** *bloquear conexiones sin VPN*.
2. En el PC, en cada bóveda: *Copy settings as a new setup URI* → `.txt` →
   clic derecho → *Send with Tailscale* → el aparato. Desde Ubuntu:
   `tailscale file cp uri.txt <aparato>:`.
3. En Android: Obsidian → bóveda **vacía** por cada bóveda → instalar
   Self-hosted LiveSync → **Connect with Setup URI** → dispositivo
   secundario.
4. **LiveSync** + **Sync on Startup** + *Sync on File Open*. En Android solo
   sincroniza con la app abierta.

---

## Si algo no anda

| Síntoma | Causa probable |
|---|---|
| El plugin no conecta, timeout | Tailscale apagado en ese aparato. `tailscale status` |
| `401` en el plugin | Clave de CouchDB mal puesta, o cambió al rearmar el servidor |
| Conecta pero no descifra / pide passphrase una y otra vez | Passphrase E2EE distinta a la del servidor |
| Baja 0 archivos o la bóveda queda vacía | *Obfuscate Properties* distinto al del servidor, o base equivocada |
| Una bóveda desapareció del servidor | Dos bóvedas con la misma base, y el *Overwrite remote* de una pisó a la otra. Ver el [`README.md`](README.md) |
| Rutas legibles en el servidor | Se subió sin *Obfuscate Properties*. Activarlo y *Overwrite remote* desde el PC |
| Lo que edito no llega a los otros | *Synchronization Method* no está en **LiveSync** |
| Notas duplicadas `nota (1).md` o conflictos raros | La bóveda está dentro de OneDrive o Google Drive |
| En Android no conecta y en el PC sí | Tailscale apagado en el teléfono. Abrir la URL `/_up` en el navegador del teléfono: tiene que pedir clave |
