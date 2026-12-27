# wireguard/ — entrar a Home Assistant desde afuera, sin Tailscale

Desde el 27-12-2026 el Mac mini tiene un túnel **WireGuard** propio
(`wg-quick@wg0`), sin cuentas ni servidores de terceros: el celular se conecta
directo a la casa. Tailscale sigue instalado aparte (sirve CouchDB).

| | |
|---|---|
| Servicio | `wg-quick@wg0` (arranca solo), UDP **51820** |
| Red del túnel | `10.77.0.0/24`: el servidor es `.1`, el celular `.2` |
| Qué alcanza el celular | **toda la LAN** (`192.168.1.0/24`) y el servidor por `10.77.0.1`. El resto de su tráfico sale normal |
| Router | regla en *Puertos*: `WireGuard`, `192.168.1.104`, **UDP**, externo e interno `51820` |
| Claves | `/etc/wireguard/` (root, 600): `wg0.conf`, `servidor.key/.pub`, `celular-pato.*` |

Desde el 27-12-2026 el túnel llega a toda la casa (el HomeDeck, el router, el
PC): `wg0.conf` agrega al levantarse, y quita al bajarse, tres reglas: aceptar
`wg0 → enp3s0f0` hacia la LAN, la vuelta, y un MASQUERADE de `10.77.0.0/24`
(así los aparatos de la casa contestan al servidor y no necesitan ruta de
vuelta). Van al principio de FORWARD y POSTROUTING, antes de las de Tailscale y
Docker, que no se tocan. `net.ipv4.ip_forward = 1` queda fijo en
`/etc/sysctl.d/99-homelab-wireguard.conf` (Docker ya lo prendía). Home Assistant
no queda expuesto: lo único abierto hacia internet es el UDP 51820, que no
contesta sin la clave. La app de HA usa `http://192.168.1.104:8123`, como en
casa.

CouchDB (Obsidian) escucha solo en `127.0.0.1`: por el túnel no se ve, y sigue
yendo por Tailscale.

En casa, el túnel se apaga: con el WiFi de la casa no hace falta, y el router
puede no hacer *hairpin* hacia su propia IP pública.

## Comandos

```powershell
ssh homelab sudo wg show                                  # ¿conectó? (latest handshake)
ssh homelab systemctl status wg-quick@wg0 --no-pager
ssh homelab sudo /home/macmini/homelab/ip_publica.sh      # ¿cambió la IP pública?
```

## Si cambia la IP pública

Movistar puede cambiar la IP pública de la casa. Por eso, desde el 27-12-2026,
el archivo del celular no apunta a la IP sino a un nombre de **DuckDNS**
(`<nombre>.duckdns.org:51820`; el nombre está en `privado/`, no en el repo).
[`ip_publica.sh`](ip_publica.sh), con `homelab-ip-publica.timer` cada 10 min,
le dice a DuckDNS la IP actual, así que el túnel sigue andando solo. El nombre
y el token viven en `/etc/wireguard/duckdns.env` (root 600, `DOMINIO=` y
`TOKEN=`); el token sale de la página de DuckDNS, con la cuenta de pato.

Si la IP cambia, igual llega un aviso al celular (por `labo/alerta/homelab`,
sin la IP en el texto: el aviso pasa por ntfy). Sin `duckdns.env`, el guion
vuelve a lo de antes: reescribe el `Endpoint` numérico del `.conf`, rehace el
QR y avisa que hay que importar el archivo nuevo.

```bash
ssh homelab sudo cat /etc/wireguard/celular-pato.conf     # el archivo nuevo
```

## Sumar otro aparato

```bash
ssh homelab
sudo -i; cd /etc/wireguard; umask 077
wg genkey | tee notebook.key | wg pubkey > notebook.pub; wg genpsk > notebook.psk
# en wg0.conf, un [Peer] más con AllowedIPs = 10.77.0.3/32 (copiar el del celular)
systemctl restart wg-quick@wg0
```

y armar su `notebook.conf` como el del celular, con `Address = 10.77.0.3/32`.
Los `.conf` de los clientes llevan su clave privada: no van al repo (la copia
local va en `privado/`, que git ignora).
