#!/bin/bash
# preparar-respaldo.sh — deja el servidor listo para recibir el respaldo de
# Obsidian del PC (restic por SFTP, ver pc/respaldo_obsidian.py).
#
#   scp servidor/obsidian/preparar-respaldo.sh servidor/ssh/20-respaldo.conf homelab:/tmp/
#   ssh homelab sudo bash /tmp/preparar-respaldo.sh "ssh-ed25519 AAAA... respaldo-obsidian@PC"
#
# La clave pública la imprime pc/instalar-respaldo.ps1. Es idempotente: correrlo
# otra vez con la misma clave no cambia nada, y con otra (PC formateado) la
# reemplaza.
#
# Hace:
#   1. el usuario de sistema "respaldo", sin consola
#   2. /srv/respaldo (de root, lo exige el chroot) y adentro obsidian/ (suya)
#   3. /etc/ssh/claves-respaldo con la clave del PC
#   4. /etc/ssh/sshd_config.d/20-respaldo.conf, validado con sshd -t ANTES de
#      recargar: un sshd_config roto con el servidor sin pantalla deja la casa
#      sin forma de entrar.
set -euo pipefail

CLAVE=${1:-}
DIR=$(cd "$(dirname "$0")" && pwd)
CONF=$DIR/20-respaldo.conf

[ "$(id -u)" = 0 ] || { echo "Correlo con sudo."; exit 1; }
[ -f "$CONF" ] || { echo "Falta 20-respaldo.conf al lado de este script."; exit 1; }
case "$CLAVE" in
    ssh-ed25519\ *) ;;
    *) echo "Uso: sudo bash $0 \"ssh-ed25519 AAAA... comentario\""; exit 1 ;;
esac

# 1. El usuario
if ! id respaldo >/dev/null 2>&1; then
    useradd --system --home-dir /srv/respaldo --no-create-home \
            --shell /usr/sbin/nologin respaldo
    echo "usuario respaldo creado"
fi
# useradd la deja con "!" (bloqueada), y sin PAM sshd rechaza hasta la entrada
# por clave de una cuenta bloqueada. "*" = no hay contraseña válida, pero no
# está bloqueada. La entrada sigue siendo solo por clave (10-solo-clave.conf).
usermod -p '*' respaldo

# 2. Las carpetas. El chroot tiene que ser de root y nadie más puede escribir
#    en él (si no, sshd rechaza la conexión con "bad ownership").
install -d -o root -g root -m 755 /srv/respaldo
install -d -o respaldo -g respaldo -m 700 /srv/respaldo/obsidian

# 3. La clave, de root y legible por sshd
umask 022
printf 'restrict %s\n' "$CLAVE" > /etc/ssh/claves-respaldo.nueva
chown root:root /etc/ssh/claves-respaldo.nueva
chmod 644 /etc/ssh/claves-respaldo.nueva
mv /etc/ssh/claves-respaldo.nueva /etc/ssh/claves-respaldo

# 4. sshd: primero se valida con la config nueva; si no pasa, se saca y no se
#    recarga nada.
install -o root -g root -m 644 "$CONF" /etc/ssh/sshd_config.d/20-respaldo.conf
if ! sshd -t; then
    rm -f /etc/ssh/sshd_config.d/20-respaldo.conf
    echo "sshd -t falló: saqué 20-respaldo.conf y no recargué nada."
    exit 1
fi
systemctl reload ssh
echo "listo: respaldo@$(hostname) acepta esa clave, solo SFTP, encerrado en /srv/respaldo"
