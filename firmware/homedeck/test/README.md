# Pruebas de host del HomeDeck

```bash
make -C firmware/homedeck/test      # desde la raíz del repo
```

Compilan `main/ha_service.c` y `main/ha_texto.c` con el gcc de la máquina, sin placa ni
ESP-IDF, y le hacen llegar mensajes MQTT de mentira. Prueban el parseo de lo
que más se rompió:

- **`labo/nodo/pc/ack` y `labo/nodo/pc/apagado`**: la cuenta regresiva del
  apagado del PC. Con el agente viejo (solo ack) y con el nuevo (el retenido
  `fin:gracia`): la gracia real, un retenido viejo que ya pasó, un reloj
  atrasado, payloads rotos, cancelar que falla, y el reloj sin hora todavía.
- **`labo/estado/sol`**: `arriba`, `abajo`, vacío o basura, y que cada cambio
  pida redibujar.
- **`labo/estado/clima`** (el "Buenos días"): el payload completo, sin
  `lluvia`, sin `max`, sin `t`/`cond`/`ts` (se ignora), basura, una condición
  desconocida, una lluvia que no es hora, el aviso más largo contra los 48
  caracteres, el retenido borrado, cuándo deja de estar vigente, y que no pida
  redibujar.
- **`labo/estado/juego`** (las horas de juego): válido, repetido (no
  redibuja), campos que faltan, negativos o texto, ceros, retenido borrado.
- **`ha_texto.c`**: el aviso del clima y el formato de las horas (*45 min*,
  *2 h*, *2 h 05*, la semana redondeada).
- **`lvgl_espera.h`**: cuánto duerme la tarea de LVGL entre vueltas. Que
  nunca dé 0 ticks (con el tick de 10 ms, esperas de 1 a 9 ms daban
  `vTaskDelay(0)` y LVGL no soltaba la CPU 0), que 30 ms sean 3
  ticks y que lo largo se recorte a 500 ms. El FreeRTOS de `falsos/` tiene el
  tick del reloj (`CONFIG_FREERTOS_HZ=100`).

Cada caso imprime `OK` o `FALLA`; al final, si hubo alguna falla, sale con 1 y
`make` falla. El CI ([`firmware.yml`](../../../.github/workflows/firmware.yml))
lo corre en cada push que toque el firmware.

## Cómo está armado

- `prueba.c`: los casos, y el mundo falso que necesita `ha_service.c`: el
  reloj (`esp_timer_get_time` y `time`, que se cambia por `fake_time` con
  `-Dtime=fake_time`), el broker (`mqtt_hub_*`) y el camino directo
  (`rele_directo_*`).
- `falsos/`: encabezados de ESP-IDF reducidos a lo que usa `ha_service.c`
  (`esp_log.h`, `esp_timer.h`, FreeRTOS y mbedtls).
- `Makefile`: copia `ha_service.c` a `build/` y lo compila ahí, junto a un
  `secrets.h` vacío, para que no agarre el de las claves en el notebook (ver el
  comentario adentro).

cJSON sale de ESP-IDF si `IDF_PATH` está definido (después de `export.sh`), o
del sistema si no (`sudo apt install libcjson-dev`).

Si un cambio en `ha_service.c` usa una función nueva de ESP-IDF o de otro
módulo, el link falla con *undefined reference*: hay que sumarla falsa en
`prueba.c` o en `falsos/`.
