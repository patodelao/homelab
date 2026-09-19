#!/bin/bash
# restaurar.sh - arma el servidor del home-lab en el Mac mini a partir del
# paquete migrado de la Pi (2026-09). Se corre con sudo. Se puede repetir:
# las unidades se regeneran desde las de la Pi en cada corrida.
set -e
R=/home/macmini/restore
PI=$R/home/pi
H=/home/macmini/homelab
U=macmini

echo "== 1. archivos del home-lab =="
install -d -o $U -g $U $H
rsync -a --exclude=homelab_panel.py --exclude=homelab-panel.service --exclude=homelab-led.service --exclude=tuya.env.save --exclude=backup.log $PI/homelab/ $H/
cp $R/tuya_bulb.py $R/pi_monitor.py $H/
rm -f $H/ha-config/.ha_run.lock
for j in devices.json tinytuya.json tuya-raw.json snapshot.json; do
    install -o $U -g $U -m 600 $PI/$j /home/macmini/$j
done
chown -R $U:$U $H
chmod 600 $H/push.env $H/tuya.env
echo "  $(du -sh $H | cut -f1) en $H"

echo "== 2. mosquitto: config, usuarios y retenidos (SIN el puente al refri) =="
systemctl stop mosquitto
cp $R/etc/mosquitto/conf.d/auth.conf $R/etc/mosquitto/conf.d/lan.conf /etc/mosquitto/conf.d/
install -o mosquitto -g mosquitto -m 600 $R/etc/mosquitto/passwd /etc/mosquitto/passwd
install -o mosquitto -g mosquitto -m 600 $R/var/lib/mosquitto/mosquitto.db /var/lib/mosquitto/mosquitto.db
systemctl start mosquitto
sleep 2
echo "  mosquitto: $(systemctl is-active mosquitto)"

echo "== 3. servicios systemd adaptados de la Pi =="
for f in $R/etc/systemd/system/homelab-*.service; do
    n=$(basename $f)
    sed -e 's|/home/pi/led-venv/bin/python|/home/macmini/venv/bin/python|' -e 's|/usr/bin/python3|/home/macmini/venv/bin/python|' -e 's|/home/pi|/home/macmini|g' -e 's|^User=pi$|User=macmini|' $f > /etc/systemd/system/$n
done
# el logger no traia broker configurado: su default era el refri (.108)
sed -i '/^ExecStart=/i Environment=BROKER=127.0.0.1' /etc/systemd/system/homelab-logger.service
# el monitor publica como el nodo "macmini", no como "pi"
sed -i '/^ExecStart=/i Environment=NODE=macmini' /etc/systemd/system/homelab-monitor.service
systemctl daemon-reload
usermod -aG docker $U

echo "== 4. arrancar servicios =="
for s in homelab-push homelab-tuya homelab-logger homelab-monitor homelab-gallery homelab-cam homelab-led; do
    systemctl enable --now $s.service >/dev/null 2>&1 || echo "  (fallo al activar $s)"
done
sleep 8
for s in mosquitto homelab-push homelab-tuya homelab-logger homelab-monitor homelab-gallery homelab-cam homelab-led; do
    printf "  %-18s %s\n" $s "$(systemctl is-active $s)"
done
