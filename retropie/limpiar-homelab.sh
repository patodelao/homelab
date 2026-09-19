#!/bin/bash
# limpiar-homelab.sh - se ejecuta UNA SOLA VEZ al arrancar la Pi (lo invoca
# cmdline.txt) y la deja como consola RetroPie pura. El servidor del home-lab
# se mudo al Mac mini (septiembre 2026).
#
# Solo DESACTIVA servicios, no borra nada: para volver atras alcanza con
# "sudo systemctl enable --now <servicio>". Respaldo completo de la SD en
# D:/migracion-macmini/pi-sd-64gb.img (en el PC).
#
# Deja un registro en /boot/firmware/limpieza-retropie.log, que se puede leer
# desde Windows metiendo la SD en el PC.

BOOT=/boot/firmware
exec >> "$BOOT/limpieza-retropie.log" 2>&1
echo "=== inicio: $(date) ==="

# 1) PRIMERO sacar el gancho de cmdline.txt, asi corre una sola vez pase lo que pase.
sed -i 's| systemd.run=[^ ]*||; s| systemd.run_success_action=[^ ]*||; s| systemd.unit=kernel-command-line.target||' "$BOOT/cmdline.txt"
echo "cmdline.txt restaurado: $(cat "$BOOT/cmdline.txt")"

# 2) Apagar el servidor del home-lab (ahora vive en el Mac mini).
for u in homelab-cam homelab-gallery homelab-led homelab-logger homelab-monitor homelab-push homelab-tuya mosquitto docker containerd tailscaled; do
    systemctl disable "$u.service" && echo "desactivado: $u"
done
systemctl disable docker.socket && echo "desactivado: docker.socket"

# 3) Volver a lanzar EmulationStation solo al prender (el autologin en tty1 ya existe).
cat > /home/pi/.bash_profile << 'PERFIL'
[ -f ~/.profile ] && . ~/.profile
# Autoarranque de EmulationStation (consola RetroPie), solo en la tty1 local:
# si entras por SSH no se lanza.
if [ "$(tty)" = "/dev/tty1" ] && [ -z "$SSH_CONNECTION" ]; then
    bash /opt/retropie/configs/all/autostart.sh
fi
PERFIL
chown pi:pi /home/pi/.bash_profile
echo "autoarranque de EmulationStation: activado"

# 4) Autorizar la clave SSH del PC (para administrar ROMs sin contrasena).
if [ -f "$BOOT/clave-pc.pub" ]; then
    install -d -m 700 -o pi -g pi /home/pi/.ssh
    cat "$BOOT/clave-pc.pub" >> /home/pi/.ssh/authorized_keys
    chown pi:pi /home/pi/.ssh/authorized_keys
    chmod 600 /home/pi/.ssh/authorized_keys
    rm -f "$BOOT/clave-pc.pub"
    echo "clave SSH del PC autorizada"
fi

echo "=== fin: $(date) - reinicia en modo normal ==="
rm -f "$BOOT/limpiar-homelab.sh"
exit 0
