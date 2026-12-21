# firmware/ — los aparatos con microcontrolador

| Carpeta | Aparato | Plataforma |
|---|---|---|
| [`homedeck/`](homedeck/README.md) | **HomeDeck**: el control de la casa sobre el escritorio, un reloj redondo táctil de 240×240 | ESP32-S3 (Waveshare ESP32-S3-Touch-LCD-1.28), ESP-IDF 5.3, LVGL 8 |
| [`esp01_relay/`](esp01_relay/README.md) | **El relé**: un ESP-01S sobre un módulo relé. *Fuera de servicio* desde el 21-12-2026; manejaba la lámpara del escritorio | ESP8266, PlatformIO (Arduino) |
| [`riego/`](riego/README.md) | **El riego** *(en progreso: falta armar el hardware)*: aire, humedad de la tierra y una bomba, con el automático en la placa | ESP8266 (NodeMCU), PlatformIO (Arduino) |

Los dos hablan MQTT con el broker del [servidor](../servidor/README.md) y se
presentan solos ante Home Assistant (MQTT Discovery).

Los dos se actualizan **por WiFi** (OTA). El cable queda solo para el primer
flasheo o para rescatarlos.

**Lo que no está en el repo:** `secrets.h` (HomeDeck) y `secrets.ini` (relé y riego),
con la red WiFi y las claves. Cada uno tiene su `.example` al lado.

Compilar, subir y mirar cada uno: la sección *Comandos* al principio de su
README, y todo junto en [`COMANDOS.md`](../COMANDOS.md#el-homedeck).

**CI:** [`firmware.yml`](../.github/workflows/firmware.yml) compila los tres
firmwares con las plantillas `.example` (como un clon nuevo) y corre las
pruebas de host del HomeDeck y del riego en cada push que toque `firmware/`. Las pruebas
se corren también a mano, sin placa: `make -C firmware/homedeck/test` (ver
[`homedeck/test/`](homedeck/test/README.md)).

Qué nodo conviene sumar después, y cuál no: [`PROXIMOS-NODOS.md`](PROXIMOS-NODOS.md).
