# retropie/ — la Raspberry Pi, ahora solo consola

Hasta septiembre 2026 la Raspberry Pi 4 (2 GB) era el servidor del home-lab y
además corría RetroPie. Las dos cosas juntas no entraban en su RAM: con
EmulationStation abierto, Home Assistant se quedaba sin memoria y se caía. El
servidor se mudó al [Mac mini](../../servidor/README.md) y la Pi quedó **solo para
emular**.

| | |
|---|---|
| Sistema | Debian 13 (Raspberry Pi OS) + RetroPie, en la SD de 64 GB |
| Nombre | `retropie` (antes `homelab`) |
| Entrar | `ssh retropie` (mDNS, con la clave del PC) |
| Al prender | arranca directo en EmulationStation |

## Cómo se convirtió (limpieza de un solo uso)

Windows no puede escribir la partición de Linux (ext4) de la SD, pero sí la de
arranque (FAT). La limpieza se hizo dejando ahí [`limpiar-homelab.sh`](limpiar-homelab.sh)
y agregando al final de `cmdline.txt`:

```
systemd.run=/boot/firmware/limpiar-homelab.sh systemd.run_success_action=reboot systemd.unit=kernel-command-line.target
```

Es el mismo mecanismo que usa Raspberry Pi Imager para su configuración inicial.
En el siguiente arranque la Pi ejecuta el script **una sola vez**, antes de que
arranque cualquier servicio, y se reinicia sola. El script:

1. Saca primero ese gancho de `cmdline.txt` (así corre una vez pase lo que pase).
2. **Desactiva sin borrar** los servicios del servidor viejo: los 7 `homelab-*`,
   Mosquitto, Docker/Home Assistant y Tailscale. Volver atrás es
   `sudo systemctl enable --now <servicio>`.
3. Reactiva el **autoarranque de EmulationStation** (el autologin en tty1 ya
   existía).
4. Autoriza la clave SSH del PC.
5. Deja un registro en la partición de arranque: `limpieza-retropie.log`, que se
   lee desde Windows metiendo la SD en el PC.

El nombre `retropie` **no** lo cambia el script: la Pi usa cloud-init, que
reaplica el nombre del archivo `user-data` de la partición de arranque en **cada**
arranque. Por eso se cambió ahí (`hostname: retropie`). Cambiarlo solo en
`/etc/hostname` no sirve: vuelve a `homelab` al reiniciar.

## Respaldo

Imagen completa de la SD **antes** de la conversión, bit a bit, en el PC:
`D:\migracion-macmini\pi-sd-64gb.img` (62.534.975.488 bytes, con su `.sha256`).
Restaurarla deja la Pi exactamente como era, con el servidor viejo incluido.

La configuración histórica de la etapa servidor (Samba, SSH, Mosquitto con el
puente al refri, manifiestos) sigue en el repo `esp32_mini_tool`, carpeta
`raspberry/`.
