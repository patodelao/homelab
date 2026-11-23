# graficos/ — los módulos de gráficos del celular

La página de monitoreo del celular (la 10 del launcher) es un tablero hecho de
**widgets sueltos que juntos se ven como uno solo**, igual que el bloque de
luces. Los widgets de Android no dibujan gráficos, pero el *widget de cámara*
de la app de Home Assistant muestra una imagen: este script dibuja cada módulo
como PNG y lo publica como una **cámara MQTT**.

```
  Sistema · todo bien                    ← widget de plantilla (sensor.widget_sistema)
  [ Temp 24 h  ][  CPU 24 h  ]           ← camera.graficos_temperatura / _cpu
  [ Juego, 14 días           ]           ← camera.graficos_juego
  [   Disco    ][  Respaldo  ]           ← camera.graficos_disco / _respaldo
```

| Qué | Dónde |
|---|---|
| El script | [`graficos_widget.py`](graficos_widget.py) → `~/homelab/graficos_widget.py` |
| Cada 10 minutos | [`homelab-graficos.timer`](../systemd/homelab-graficos.timer) + `.service` |
| Las imágenes | retenidas en `labo/grafico/<módulo>` (PNG) |
| Las cámaras | `camera.graficos_*`, por discovery (`homeassistant/camera/labo_grafico_*/config`) |
| Los datos | la base de HA (`home-assistant_v2.db`), **solo lectura** |
| Depende de | `pillow` (en `requirements.txt`) y `paho-mqtt` |

## Cómo funciona

1. Lee la base de HA en modo solo lectura: las estadísticas de 5 minutos
   (promediadas de a 15) para las curvas de 24 h, las horarias para el máximo
   diario de `sensor.jugado_hoy` (= horas jugadas por día), y el último estado
   de cada sensor para los números grandes.
2. Dibuja cada módulo al doble de tamaño y lo achica (bordes suaves). Fondo azul
   noche translúcido con esquinas redondeadas (el PNG es transparente afuera),
   curvas en ámbar, el número grande en verde / ámbar / rojo con los mismos
   límites que `sensor.widget_sistema` y `estado.sh`. En la esquina, la **hora
   en que se dibujó**.
3. Publica, retenido, la config de discovery y la imagen de cada módulo. HA crea
   las cámaras solo: no hay YAML ni reinicio.

## Comandos

```bash
ssh homelab sudo systemctl start homelab-graficos        # redibujar ahora
ssh homelab journalctl -u homelab-graficos -n 5 -o cat    # "publicados: temp, cpu, ..."
ssh homelab systemctl list-timers homelab-graficos.timer  # cuándo es el próximo
# Probar un cambio sin publicar: dibuja los PNG en una carpeta
ssh homelab '~/venv/bin/python ~/homelab/graficos_widget.py --png /tmp/graf'
```

Desplegar un cambio: `scp servidor/graficos/graficos_widget.py homelab:~/homelab/`
(el próximo disparo del timer ya lo usa).

## En el celular

Widget de cámara de la app de HA, uno por módulo, con **Acción al pulsar:
Actualizar** (tocarlo trae la imagen nueva). Entran en 2×2; se achican a 2×1
(y el de juego se estira a 4×1) con los tiradores, que en el Launcher POCO
aparecen después de arrastrar el widget. Paso a paso:
[`docs/guia-widgets-android.md`](../../docs/guia-widgets-android.md).

## Agregar un módulo

Una función `modulo_<algo>(datos) -> Image` en `graficos_widget.py` (con
`lienzo()` y `terminar()` para que tenga el mismo marco), y una entrada en
`dibujar_todo()`. La cámara aparece sola en HA en el siguiente disparo.
