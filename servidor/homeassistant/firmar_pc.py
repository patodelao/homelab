#!/usr/bin/env python3
"""firmar_pc.py - firma el pedido para desbloquear la sesion del PC desde HA.

Lo corre Home Assistant (shell_command.firmar_desbloqueo_pc, dentro del
contenedor) y escribe en stdout "<epoch>:<hmac>": el mismo pedido que mandan
la tecla BLQ del teclado (servidor/teclado/teclado_mk16.py, firmar()) y el
HomeDeck. HA lo toma de la respuesta y lo publica en labo/nodo/pc/desbloquear,
donde pc/pc_agente.py lo valida (firma_valida()).

La clave es una copia de ~/homelab/permiso-pc.key en
/home/macmini/homelab/ha-config/permiso-pc.key (root, 600). NO va en www/,
que HA sirve sin login. Si se cambia la clave del PC, hay que copiarla aca
tambien o el desbloqueo desde HA sale "firma invalida" en el log del agente.

Firma solo "desbloquear", a proposito: el permiso de entrada al encender
("pc:entrar:...") no lo necesita HA y no tiene por que poder emitirlo.

Sale con codigo 1 y el motivo en stderr si no hay clave: la accion de HA mira
returncode y no publica nada.
"""
import hashlib
import hmac
import sys
import time
from pathlib import Path

CLAVE = Path("/config/permiso-pc.key")


def main():
    try:
        clave = CLAVE.read_text(encoding="utf-8").strip()
    except OSError as e:
        print("sin %s: %s" % (CLAVE, e.strerror), file=sys.stderr)
        return 1
    if len(clave) < 32:
        # pc_agente.py descarta claves cortas: firmar con una seria tirar el pedido.
        print("%s esta vacia o corta" % CLAVE, file=sys.stderr)
        return 1
    ts = int(time.time())
    firma = hmac.new(clave.encode(), ("pc:desbloquear:%d" % ts).encode(),
                     hashlib.sha256).hexdigest()
    print("%d:%s" % (ts, firma))
    return 0


if __name__ == "__main__":
    sys.exit(main())
