# Widgets de luces en Android

Las luces en el celular, sin abrir la app de Home Assistant: un bloque de
widgets en la pantalla de inicio y una página propia en la cortina. Armado el
23-11-2026 en un Redmi Note 10 5G (Android 13, MIUI 14, Launcher POCO) con la
app de HA 2026.10.1. Diseño: [`docs/superpowers/specs/2026-11-23-widgets-android-design.md`](../../docs/superpowers/specs/2026-11-23-widgets-android-design.md).

```
        Luces · 2 de 4                  ← widget de plantilla (4×1): el estado
        ● Living 1%   ○ Pieza             ● ámbar encendida (brillo, color)
        ○ Lámpara     ● Tira roja 33%     ○ gris apagada · ✕ sin red

        [lámpara techo]  [lámpara]      ← 4 widgets de botón (2×1): ícono y
            Pieza        Escritorio        nombre, tocar = prender / apagar
          [tira]        [ampolleta]
           Tira           Living
```

Todo con fondo **transparente** y texto **blanco**.

**Guía paso a paso con capturas, para reinstalarlo:** [`docs/guia-widgets-android.md`](../../docs/guia-widgets-android.md).

## Lo que vive en Home Assistant (este repo)

- **Nombres e íconos** de las luces: `homeassistant: customize:` en
  [`configuration.yaml`](configuration.yaml). Se aplican con
  `ssh homelab homelab/recargar.sh nucleo`, sin reiniciar HA.
- **El encabezado**: el sensor `sensor.widget_luces` (bloque `template:` de
  `configuration.yaml`). Su atributo `html` es lo que muestra el widget: cuántas
  hay encendidas y el estado de cada una. Es **el único lugar con estado**: los
  botones de debajo no lo muestran. **Para cambiar cómo se ve, se edita ahí** y
  `recargar.sh plantillas`: el celular no se toca.
- **El nombre de la tira** ("Tira") está además en el registro de entidades
  (no versionado): se cambió desde la interfaz, porque el registro le gana a
  `customize:` en los selectores de la app.

- **El widget de sistema**: `sensor.widget_sistema`, igual idea. Servidor
  (temperatura, CPU, disco), respaldo, horas de juego y el PC, cada línea con
  un ● verde / ámbar / rojo. Límites: los de `estado.sh` (respaldo 8 días,
  disco 90 %) y 70 / 80 °C para la temperatura. Va solo en la **página 10**
  del launcher, a 5×2.

## Rearmarlo en un celular nuevo

### El encabezado (widget de plantilla)

Pantalla de inicio → mantener apretado un lugar vacío → *Widgets* →
*Home Assistant* → **Widget de plantilla**:

| Campo | Valor |
|---|---|
| Plantilla | `{{ state_attr("sensor.widget_luces", "html") }}` |
| Tamaño del texto | 15 |
| Tema | Transparente |
| Color del texto | Blanco |

### Las luces (4 widgets de botón)

Mismo camino → **Botón de acción**, uno por luz:

| Acción | Entity ID | Ícono | Etiqueta |
|---|---|---|---|
| `light.toggle` | `light.luz_pieza` | `ceiling-light` | Pieza |
| `light.toggle` | `light.lampara_escritorio` | `desk-lamp` | Escritorio |
| `light.toggle` | `light.tira_led` | `led-strip-variant` | Tira |
| `light.toggle` | `light.ampolleta` | `lightbulb` (la rellena simple, no `head-lightbulb`) | Living |

Los demás campos de la acción, vacíos (el "255, 100, 100" de *Rgb Color* es
solo un ejemplo en gris). Tema **Transparente**, texto e ícono **Blanco**.

Por qué botones y no *Estado de la entidad*: ese widget escribe en grande
"Activado/Desactivado" y no se puede cambiar; se probó el 23-11-2026 y era lo
que más afeaba. El estado lo da el encabezado.

### La cortina (ajustes rápidos)

App de HA → *Configuración* → *Aplicación Companion* → *Administrar recuadros*:

| Recuadro | Etiqueta | Entidad |
|---|---|---|
| 1 | Living | `light.ampolleta` |
| 2 | Pieza | `light.luz_pieza` |
| 3 | Escritorio | `light.lampara_escritorio` |
| 4 | Tira | `light.tira_led` |
| 5 | Buenas noches | `script.buenas_noches` |

Con *Vibrar al pulsar*. Al tocar *Añadir tarjeta*, Android pregunta si
agregarla a la cortina: *Agregar*. Quedan juntos en una página propia.

## Lo que no es obvio del Launcher POCO

- **Cambiar el tamaño de un widget:** mantenerlo apretado solo muestra
  *Editar / Eliminar*. Los tiradores para agrandarlo aparecen recién **después
  de arrastrarlo** a otra celda: moverlo, soltarlo, y ahí el marco azul trae
  puntos en los bordes. Así se estiró el encabezado a 4 columnas.
- Cada widget de HA entra en **2×1** (2 de las 5 columnas).
- *Editar* vuelve a abrir la configuración del widget en la app de HA.

## Si algo se ve mal

| Qué | Por qué |
|---|---|
| El encabezado dice algo viejo | La app refresca los widgets de plantilla cuando cambia una entidad; si no, tocarlo lo refresca |
| El encabezado marca una luz con ✕ | Está sin red: la tira con la tele apagada, la ampolleta con el interruptor de pared apagado. Su botón no hace nada hasta que vuelva |
| Un nombre se lee mal sobre el fondo | Los colores están en `sensor.widget_luces`: grises claros a propósito, por el fondo oscuro |
