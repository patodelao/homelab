# mosquitto/ — el broker, y hasta dónde llega su llave

Mosquitto es el centro del home-lab: por él pasan las luces, las escenas, la
presencia, el estado del servidor y las órdenes a los PC. Corre en el Mac mini
y escucha en `192.168.1.104:1883`.

| Archivo | Va en | Qué hace |
|---|---|---|
| [`lan.conf`](lan.conf) | `/etc/mosquitto/conf.d/` | lo pone a escuchar en toda la LAN, no solo en localhost |
| [`auth.conf`](auth.conf) | `/etc/mosquitto/conf.d/` | permite anónimos, y enchufa el archivo de usuarios y el ACL |
| [`acl`](acl) | `/etc/mosquitto/` | **quién puede publicar qué** |

El archivo de contraseñas (`/etc/mosquitto/passwd`) **no está acá y no puede
estarlo**: lo crea `mosquitto_passwd` en el servidor y nunca se versiona.

**Mirar el bus**, desde cualquier terminal (el `#` sin comillas funciona
también en PowerShell):

| Para | Comando |
|---|---|
| Todo, en vivo (Ctrl+C) | `ssh homelab mosquitto_sub -h 127.0.0.1 -v -t labo/#` |
| Lo retenido de un nodo | `ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 2 -t labo/nodo/pc/#` |
| Qué versión corre cada nodo | `ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 2 -t labo/nodo/+/version` |
| ¿Está vivo el broker? | `ssh homelab systemctl status mosquitto` |
| Desplegar `acl` o `*.conf` | `servidor/desplegar.sh -q` da el `scp`; después `ssh homelab sudo systemctl restart mosquitto` (corta a todos unos segundos) |

## El modelo de amenaza, dicho en voz alta

La frontera de seguridad de este home-lab es **la clave del WiFi**. El broker
acepta conexiones anónimas de cualquiera en la LAN, y eso fue una decisión, no
un olvido: nueve clientes distintos —Home Assistant, los tres puentes de luces,
el push, el monitor, el logger, el HomeDeck y los agentes de los PC— hablan con
él, y ponerles credenciales a todos significa reflashear nodos.

Mientras lo único que había del otro lado eran luces, el cálculo cerraba: el
peor caso de un vecino con paciencia era dejarte a oscuras.

**Eso cambió el 20-09-2026**, cuando [`pc/pc_agente.py`](../../pc/pc_agente.py)
sumó `labo/nodo/<id>/cmd`. Desde ahí, un mensaje de cuatro letras publicado por
cualquiera conectado al WiFi apaga un PC y se lleva lo que esa persona estuviera
haciendo. Ya no es una travesura.

## Qué hace el ACL

Una sola puerta con llave, sobre lo único que hace daño de verdad:

```
topic readwrite #            <- anónimos: la casa entera, como siempre
topic deny labo/nodo/+/cmd   <- ...menos las órdenes a las máquinas
topic deny labo/nodo/+/permiso  <- ...y el permiso para entrar a su sesión

user fleet
topic readwrite #            <- con credenciales, sin límites
```

No es una lista blanca completa a propósito. Una lista blanca daría la
sensación de estar cerrado sin estarlo: el broker sigue escuchando en toda la
LAN y sigue aceptando anónimos. Esto es honesto sobre lo que protege.

Consecuencia práctica: **quien quiera mandar `apagar` necesita credenciales**,
incluido el propio `pc_agente.py`, que sin ellas ni siquiera puede suscribirse
a su topic de órdenes (`deny` tapa también la lectura).

## Estado

**Activo desde el 20-09-2026.** El usuario `fleet` ya existía —viene de la
época de la Raspberry— y el HomeDeck ya se autenticaba con él sin que nadie se
acordara, así que activarlo no rompió nada: el único aparato que manda `apagar`
hoy sigue pudiendo hacerlo.

> ⚠️ **Nunca corras `mosquitto_passwd -c`** sobre `/etc/mosquitto/passwd`. El
> `-c` **crea el archivo desde cero** y se lleva puesto a `fleet`, y con él la
> clave que el HomeDeck tiene grabada en su `secrets.h`. Para cambiarla va sin
> `-c`, y hay que actualizar a todos los que la usen. Para agregar un usuario,
> también sin `-c`.

Lo que todavía conecta anónimo y **solo por eso** no puede mandar órdenes:

| Cliente | Qué pierde | Cómo se arregla |
|---|---|---|
| **Home Assistant** | sus tres botones del PC (*Apagar*, *Cancelar*, *Bloquear*) no hacen efecto | Ajustes → Dispositivos → MQTT → Configurar, y cargar `fleet` con su clave |
| **`pc_agente.py`** | no recibe órdenes: se ve encendido, pero el botón de apagar no hace nada | `instalar.ps1` pregunta usuario y clave y las deja en `mqtt.env`. En el PC de escritorio ya están (`pc/estado.ps1` lo confirma) |

La clave de `fleet` es la misma que ya está en
`firmware/homedeck/main/secrets.h` de este repo local (gitignoreado, nunca subido).

Los demás clientes —los puentes Tuya, el LED, el push, el monitor, el logger—
no mandan órdenes a ninguna máquina, así que siguen anónimos y andan igual.

### Si hubiera que rehacerlo desde cero

```bash
sudo mosquitto_passwd -c /etc/mosquitto/passwd fleet   # SOLO si el archivo no existe
sudo cp ~/homelab/mosquitto/acl /etc/mosquitto/acl
sudo cp ~/homelab/mosquitto/auth.conf /etc/mosquitto/conf.d/auth.conf
sudo systemctl restart mosquitto && systemctl is-active mosquitto
```

Para ver si el ACL está haciendo algo (por defecto las denegaciones **no se
loguean**):

```bash
echo 'log_type all' | sudo tee /etc/mosquitto/conf.d/zz-debug.conf
sudo systemctl restart mosquitto
mosquitto_pub -h 127.0.0.1 -t labo/nodo/prueba/cmd -m probar    # debe salir "Denied"
sudo grep -a Denied /var/log/mosquitto/mosquitto.log | tail
sudo rm /etc/mosquitto/conf.d/zz-debug.conf && sudo systemctl restart mosquitto
```

Ojo: un `mosquitto_pub` denegado **devuelve 0 igual**. El broker descarta el
mensaje sin avisarle a nadie, así que el único lugar donde se ve es el log.

## Si algún día la LAN deja de ser de confianza

El camino está abierto y es el que ya describe `auth.conf`: pasar los nueve
clientes a credenciales de a uno (el broker acepta anónimos y autenticados a la
vez, así que se puede hacer sin downtime) y recién ahí poner
`allow_anonymous false`. El ACL de hoy no estorba ese camino: lo empieza.
