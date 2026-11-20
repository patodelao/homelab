# archivo/ — lo que ya no es parte del home-lab

Se guarda por si hay que volver a mirarlo, pero **nada de esto corre hoy**.

| | Qué era | Por qué se retiró |
|---|---|---|
| [`camara/`](camara) | Captura de fotos del nodo ESP32-CAM y una galería web para verlas (`homelab-cam`, `homelab-gallery`) | El nodo de la cámara se retiró con la etapa anterior del proyecto. Sus unidades de systemd siguen versionadas en [`servidor/systemd/`](../servidor/systemd), pero ya no están instaladas en el servidor |
| [`retropie/`](retropie/README.md) | La Raspberry Pi, que fue el servidor hasta septiembre de 2026 | Home Assistant y RetroPie no cabían juntos en sus 2 GB. El servidor se mudó al Mac mini y la Pi quedó solo como consola |
| [`RETOMAR-EN-EL-PC.md`](RETOMAR-EN-EL-PC.md) | Una nota de traspaso entre el notebook y el PC de escritorio, del 30-09-2026 | Sus tareas están hechas. Queda como registro de cómo se depuró el "cancelar que no cancela" del apagado |
