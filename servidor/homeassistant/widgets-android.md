# Widgets de luces en Android

Las luces en el celular, sin abrir la app de Home Assistant: un bloque de
widgets en la pantalla de inicio y una página propia en la cortina. Armado el
23-11-2026 en un Redmi Note 10 5G (Android 13, MIUI 14, Launcher POCO) con la
app de HA 2026.10.1. Diseño: [`docs/superpowers/specs/2026-11-23-widgets-android-design.md`](../../docs/superpowers/specs/2026-11-23-widgets-android-design.md).

```
        Luces · 2 de 4              ← widget de plantilla (4×1)
        Living · Tira                  encendidas en ámbar

   Desactivado      Activado        ← 4 widgets de entidad (2×1)
      Pieza         Lámpara            tocar = prender / apagar
   Desactivado      Activado
      Tira           Living
```

Todo con fondo **transparente** y texto **blanco**.

## Lo que vive en Home Assistant (este repo)

- **Nombres e íconos** de las luces: `homeassistant: customize:` en
  [`configuration.yaml`](configuration.yaml). Se aplican con
  `ssh homelab homelab/recargar.sh nucleo`, sin reiniciar HA.
- **El encabezado**: el sensor `sensor.widget_luces` (bloque `template:` de
  `configuration.yaml`). Su atributo `html` es lo que muestra el widget: cuántas
  hay encendidas, cuáles (en ámbar) y cuáles están sin red. **Para cambiar cómo
  se ve, se edita ahí** y `recargar.sh plantillas`: el celular no se toca.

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

### Las luces (4 widgets de entidad)

Mismo camino → **Estado de la entidad**, uno por luz:

| Entidad | Etiqueta |
|---|---|
| Living (`light.ampolleta`) | Living |
| Pieza (`light.luz_pieza`) | Pieza |
| Lámpara (`light.lampara_escritorio`) | Lámpara |
| Tira led escritorio (`light.tira_led`) | Tira |

Sin atributos. Tamaño del texto **20**, acción al pulsar **Alternar**, tema
**Transparente**, texto **Blanco**. El estado lo escribe la app ("Activado" /
"Desactivado") y no se puede cambiar.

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
| Un widget dice "No disponible" | La luz está sin red (la tira con la tele apagada, la ampolleta con el interruptor de pared apagado) |
| El selector de entidades muestra "Tira led escritorio" | Es el nombre del registro de entidades de HA, que le gana a `customize`; la etiqueta del widget es la que se ve |
