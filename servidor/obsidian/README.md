# obsidian/ — la bóveda sincronizada (Self-hosted LiveSync)

Las bóvedas de Obsidian se sincronizan en tiempo real entre el PC, el
notebook, el celular y la tablet con el plugin **Self-hosted LiveSync**, contra un **CouchDB
propio** en el servidor. El plugin cifra todo antes de subirlo, así que el
servidor guarda bloques que no puede leer.

| | |
|---|---|
| Servidor | CouchDB 3.5 en Docker Compose, en `~/homelab/obsidian` |
| URL para Obsidian | **`https://homelab.<tailnet>.ts.net:6984`**, solo dentro de la tailnet |
| Usuario | `obsidian`. La clave vive solo en el servidor: `ssh homelab cat homelab/obsidian/couchdb.env` |
| Bóvedas → bases | `Memoria de Título` → **`memoria`** · `homelab` → **`homelab`**. Una base por bóveda |
| En el PC (Windows) | `%USERPROFILE%\Documents\Obsidian\<bóveda>`. Fuera de Google Drive y OneDrive |
| En el notebook (Ubuntu) | `~/Documentos/Obsidian/<bóveda>`. Obsidian por Flatpak, dispositivo secundario |
| Plugin | 1.0.33 (02-10-2026) |
| Cifrado | E2EE + nombres de archivo ofuscados, en el plugin |

**Para dejarlo andando en un PC nuevo o rearmar el servidor:**
[`DESDE-CERO.md`](DESDE-CERO.md), paso a paso y con las rutas reales. Si algo
no sincroniza, su tabla [*Si algo no anda*](DESDE-CERO.md#si-algo-no-anda).

**Comandos**, desde cualquier terminal:

| Para | Comando |
|---|---|
| ¿Está corriendo CouchDB? | `ssh homelab homelab/estado.sh` (sección *Contenedores*) |
| Qué dice | `ssh homelab docker logs --tail 30 couchdb-livesync` |
| ¿Sigue publicado el 6984? | `ssh homelab sudo tailscale serve status` |
| ¿Este equipo llega? | `tailscale status` |
| El respaldo diario (en el PC) | ver [`pc/README.md`](../../pc/README.md#el-respaldo-de-obsidian) |

**Una base por bóveda.** Si dos bóvedas apuntan a la misma base, se mezclan:
el *Overwrite remote* de la segunda borra lo que subió la primera. Pasó el
02-10-2026. Las dos usaban `obsidian` y el rebuild de homelab dejó a la Memoria
fuera del servidor (seguía entera en el PC).

## Cómo se llega

```
Obsidian ──HTTPS──▶ tailscale serve :6984 ──HTTP──▶ 127.0.0.1:5984 CouchDB
         (tailnet)   (cert. Let's Encrypt)          (ni la LAN lo ve)
```

Va por el **nombre MagicDNS + HTTPS**, y no por `http://100.x.x.x:5984`,
por tres razones:

1. **Android necesita HTTPS con un certificado válido.** LiveSync lo pide
   para el móvil, y el certificado que emite Tailscale está a nombre de
   `homelab.<tailnet>.ts.net`, no de la IP.
2. **La IP de Tailscale cambia al re-autenticar.** Pasó el 20-09-2026
   (ver [`servidor/`](../README.md#entrar-desde-afuera-de-la-casa-tailscale)).
   Si cambia, todas las bóvedas configuradas con la IP dejan de sincronizar.
3. **Publicar el puerto de Docker en la `100.x` rompe el arranque.** Docker
   suele subir antes de que `tailscaled` tenga la IP. El bind falla y el
   contenedor no arranca. Atado a `127.0.0.1` no depende de nada.

Es `tailscale serve` y **no `funnel`**: no hay nada publicado a internet.
Se activó con `--bg`, así que sobrevive a los reinicios.
`sudo tailscale serve status` muestra cómo está.

Para usarlo hubo que activar HTTPS en la tailnet (01-10-2026). Eso deja el
nombre `homelab.<tailnet>.ts.net` en los logs públicos de Certificate
Transparency: el nombre queda a la vista, el servicio no.

## Levantarlo (o rearmarlo de cero)

```bash
cd ~/homelab/obsidian
cp couchdb.env.example couchdb.env && chmod 600 couchdb.env   # poner claves
sudo install -d -o 5984 -g 5984 couchdb/data couchdb/etc
docker compose up -d
./livesync-init.sh
sudo tailscale serve --bg --https=6984 http://127.0.0.1:5984
```

- **`docker compose` sale del paquete `docker-compose` de Debian** (2.26).
  El `docker.io` de Debian no lo trae.
- **El contenedor corre sin root** (`user: 5984`). Si los directorios no
  tienen ese dueño, no arranca.
- **La clave del admin se fija en el primer arranque.** Cambiarla después en
  `couchdb.env` no hace nada. Hay que cambiarla en CouchDB y *después* en el
  `.env`, porque el healthcheck y el script la leen de ahí:
  ```bash
  curl -u obsidian:VIEJA -X PUT http://127.0.0.1:5984/_node/_local/_config/admins/obsidian -d '"NUEVA"'
  ```
  Y en cada Obsidian, cambiarla en el plugin.
- **Lo que se cambia por `/_config` se guarda en `couchdb/etc/docker.ini`**,
  y por eso esa carpeta es un volumen. Ese archivo y el `.env` entran al
  respaldo semanal. La base (`couchdb/data`) **no entra**: es una réplica
  cifrada de lo que ya está entero en cada dispositivo, y con PDFs, guardada
  24 veces, llenaría el disco de respaldos.

## Qué deja configurado `livesync-init.sh`

Todo por `curl` contra `/_node/_local/_config`, sin pasar por Fauxton. Se
puede correr las veces que haga falta.

| Sección | Clave | Valor | Para qué |
|---|---|---|---|
| `couchdb` | `single_node` | `true` | Nodo único. El script también crea `_users` y `_replicator`. Sin ellas, el log repite `database_does_not_exist` cada 5 s |
| `chttpd` · `chttpd_auth` | `require_valid_user` | `true` | Nada anónimo, ni siquiera `/_up` |
| `httpd` | `WWW-Authenticate` | `Basic realm="couchdb"` | Lo que espera el plugin |
| `chttpd` · `httpd` | `enable_cors` | `true` | En 3.x manda el de `chttpd`. El de `httpd` es para que el chequeo del plugin salga verde |
| `cors` | `origins` | `app://obsidian.md,capacitor://localhost,http://localhost` | Escritorio, iOS y Android |
| `cors` | `credentials` | `true` | Que el navegador mande la autenticación |
| `cors` | `headers` · `methods` · `max_age` | ver script | |
| `chttpd` | `max_http_request_size` | `4294967296` | Ver abajo |
| `couchdb` | `max_document_size` | `50000000` | Ver abajo |

No se usa `_cluster_setup enable_single_node`, que es lo que trae la guía del
plugin. Con esta imagen, CouchDB arranca en `cluster_enabled` y no en
`cluster_disabled` (`bind_address = any`). Un script que solo lo corre en
`cluster_disabled` se lo salta sin avisar. Pasó en la primera prueba.

## Archivos grandes (PDFs, imágenes)

LiveSync no sube un archivo como un solo documento. Lo **parte en chunks**,
guarda cada chunk como un documento y los manda **por lotes** a
`_bulk_docs`. Los límites que importan son estos:

| Parámetro | Por defecto (3.5) | Acá | Qué limita |
|---|---|---|---|
| `[couchdb] max_document_size` | 8 MB | **50 MB** | Cada documento (un chunk o los metadatos de una nota) |
| `[chttpd] max_http_request_size` | 4 GB | 4 GB, explícito | Cada request, o sea un lote completo de `_bulk_docs` |
| `[couchdb] max_attachment_size` | 1 GiB | sin tocar | LiveSync no usa adjuntos |
| `[fabric] request_timeout` | 60 s | sin tocar | Escritura en disco por request. Un lote de 98 MB tardó 18 s |

Como bloque de `local.ini`, por si se prefiere a fuego en vez de por API
(montado en `couchdb/etc/` como `10-livesync.ini`):

```ini
[couchdb]
single_node = true
max_document_size = 50000000

[chttpd]
max_http_request_size = 4294967296
```

**El proxy no es un cuello de botella.** Se probó el 01-10-2026 desde el PC,
pasando por `tailscale serve`. Pasaron un documento de 30 MB (5,8 s) y un
`_bulk_docs` de 98 MB (17,9 s). Un long-poll de `_changes` (lo que usa el modo
LiveSync) estuvo **272 s abierto** y entregó el cambio. No hay nada parecido al
`client_max_body_size` de nginx, ni timeouts de lectura que corten la conexión.

Lo que más pesa está **del lado del plugin**:

- **Maximum file size:** sobre ese tamaño el archivo no se sincroniza. Sirve
  para dejar fuera los PDFs enormes.
- **Batch size / batch limit:** si el celular se queda sin memoria con lotes
  grandes, se bajan *solo en el celular*.

La base crece, porque CouchDB guarda revisiones. La compactación automática
viene activa en 3.x. Los chunks que quedan sin uso los limpia el panel de
mantenimiento del plugin.

## Configurar el plugin

Los nombres de los botones son los de la **1.0.33**. Cambian entre versiones,
pero los pasos son los mismos. Todo se hace **por bóveda**: cada una tiene su
plugin, sus ajustes, su base y su setup URI.

### PC (el primer dispositivo, el que sube la bóveda)

1. *Community plugins* → **Self-hosted LiveSync** → instalar y activar.
2. En sus ajustes, usar el asistente en modo **manual**. La opción del setup
   URI todavía no sirve: no hay ninguno.
3. Remoto **CouchDB**:
   - URI: `https://homelab.<tailnet>.ts.net:6984`, sin `/` al final
   - usuario `obsidian` y su clave
   - base: **la de esa bóveda** (`memoria`, `homelab`), en minúsculas.
     **Nunca la misma de otra bóveda.** La crea el plugin.
4. **Test**, y después **Check database configuration**. Tiene que salir
   todo bien, porque el script ya lo dejó así. Si ofrece *Fix*, no hace falta.
5. **Cifrado, antes de la primera sincronización.** Está en *Remote
   Configuration* → *E2EE Configuration* → botón **Configure E2EE**:
   - **End-to-End Encryption** con una passphrase larga. Va al gestor de
     contraseñas: si se pierde, no hay cómo recuperarla.
   - **Obfuscate Properties**, para que el servidor tampoco vea rutas,
     tamaños ni fechas. Es lo que antes se llamaba *Path Obfuscation*, y en
     la descripción de los ajustes aparece como *Property Encryption*. El
     asistente no lo trae marcado: hay que entrar a activarlo.

   Si algo sube sin cifrar, activar el cifrado después obliga a reconstruir
   el remoto.
6. Modo de sincronización: **LiveSync**, más *sync on startup*. El asistente
   lo deja apagado, y entonces nada se sube solo.
7. Subir la bóveda: pestaña **Maintenance** (🎛️) → *Rebuilding Operations
   (Remote Only)* → **Overwrite remote**. Eso la marca como el primer
   dispositivo. Los 165 MB de la Memoria tardan un par de minutos: no se
   revisa el servidor hasta que termine.

Las carpetas que empiezan con punto **no viajan** (en la Memoria,
`.generador` y `.claude`). Solo existen en el PC.

Para revisar desde el servidor que una base quedó completa y cifrada:

```bash
ssh homelab 'cd ~/homelab/obsidian && . ./couchdb.env && curl -s -u "$COUCHDB_USER:$COUCHDB_PASSWORD" http://127.0.0.1:5984/memoria/_all_docs?include_docs=true' \
  | python -c "import json,sys,collections; r=[x['doc'] for x in json.load(sys.stdin)['rows']]; print(collections.Counter(d.get('type') for d in r)); print('ids legibles:', [d['_id'] for d in r if d['_id'][1:2]!=':' and d.get('type')!='versioninfo'][:3])"
```

`plain` + `newnote` es la cantidad de archivos, y tiene que coincidir con los
archivos visibles de la bóveda. `ids legibles` tiene que salir vacío. Si
salen rutas, quedó sin *Obfuscate Properties*.

### Al celular o la tablet, con el setup URI

Un URI por bóveda. Se genera **desde esa bóveda** en el PC, y en el aparato
cada bóveda va en una bóveda vacía propia.

1. **En el PC**, correr el comando *Copy settings as a new setup URI*.
   - Pide una **passphrase para el URI**. Tiene que ser **otra**, no la del
     E2EE.
   - El URI lleva todo: URL, usuario, clave de CouchDB y passphrase E2EE,
     cifrados con esa passphrase nueva.
2. Pasarlo por **Taildrop**: guardarlo en un `.txt` → clic derecho →
   *Send with Tailscale* → el celular. También sirve
   `tailscale file cp uri.txt <celular>:`. Viaja por la tailnet, sin pasar
   por ninguna nube.
3. **En el celular o la tablet:**
   - Tailscale instalado, con la misma cuenta y conectado. Puede quedar
     prendido siempre: casi no gasta batería. Para que vuelva solo después de
     reiniciar: Ajustes de Android → VPN → Tailscale → *VPN siempre
     activada*, **sin** *bloquear conexiones sin VPN*. Android admite una
     sola VPN a la vez.
   - Obsidian → crear una bóveda **vacía** → instalar el plugin
   - comando *Use the copied setup URI* → pegar el URI y su passphrase
   - elegir que es un **dispositivo secundario**: baja todo
4. En Android, el modo LiveSync funciona **solo con la app abierta**. Conviene
   sumar *sync on startup* y *sync on file open*, para que al abrirla se ponga
   al día antes de editar.

### Otro PC

Con el plugin se hace igual que en el celular: setup URI y **dispositivo
secundario**. Primer dispositivo hay uno solo: el que tiene la bóveda de
verdad. Los demás la bajan del servidor.

- **Tailscale va primero.** Se instala y se entra con la misma cuenta. Para
  probarlo, abrir `https://homelab.<tailnet>.ts.net:6984/_up` en el
  navegador: tiene que pedir usuario y clave.
- **La carpeta tiene que estar vacía**, aunque ese PC ya tenga una copia de
  la bóveda (de un pendrive o de OneDrive). Si se apunta el plugin a esa
  copia, mezcla las dos y aparecen conflictos y duplicados. La copia vieja se
  borra una vez que la nueva esté completa.
- **La carpeta no puede estar en OneDrive ni en Google Drive** (`G:\Mi
  unidad`), ni en nada que la sincronice por su cuenta. Dos sincronizadores
  sobre los mismos archivos se pisan. Las bóvedas vivían en Google Drive y
  se movieron el 02-10-2026. En este PC, *Documentos* no está en OneDrive.
  En otro PC, revisarlo.
- **`.obsidian` no viaja** (plugins, temas, atajos). Cada PC instala lo suyo,
  salvo que se active *Customization sync*.
- El setup URI es el mismo del celular y no vence. En escritorio, el modo
  LiveSync funciona todo el rato mientras Obsidian esté abierto.
- **En Ubuntu** (el notebook): Obsidian va por Flatpak (`md.obsidian.Obsidian`),
  que ya puede leer `~`, y las bóvedas en `~/Documentos/Obsidian`. El URI
  llega por Taildrop con `tailscale file get ~/Descargas`. Hace falta
  `sudo tailscale set --operator=$USER` una vez para no tener que usar sudo.

## Pendiente

- ~~**Sincronizar no es respaldar.**~~ Resuelto el 22-11-2026 con restic,
  una vez al día desde el PC y con las carpetas con punto incluidas: ver
  [`pc/README.md`](../../pc/README.md#el-respaldo-de-obsidian).
- Borrar las copias viejas en `G:\Mi unidad\Obsidian`. La base `obsidian`,
  la de antes de separar las bóvedas, ya se borró el 02-10-2026.
- Hoy cualquier equipo de la tailnet llega al 6984. Como todos son tuyos, es
  lo mismo. Si un día entra alguien más, conviene una ACL de Tailscale que
  limite `tcp:6984` a tus dispositivos.
