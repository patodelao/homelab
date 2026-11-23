# Widgets de luces en Android — diseño

Fecha: 23-11-2026 · Tamaño: cambio chico · Estado: aprobado

## Para qué

Pato usa Home Assistant sobre todo desde el celular (Redmi Note 10 5G,
Android 13, MIUI 14, app de HA 2026.10.1), y casi siempre con **widgets de
Android** para mirar y controlar las luces. Los que tiene se ven feos: fondos
distintos, sin nombre, sin estado, sueltos por la pantalla.

- **Meta:** controlar las 4 luces desde la pantalla de inicio y desde los
  ajustes rápidos, con un conjunto parejo que muestre cómo está cada una.
- **No es:** una app propia ni widgets de terceros (KWGT): descartados por
  costo y mantenimiento.
- **Sería un fracaso si:** se ve mejor pero ya no deja prender y apagar de un
  toque, o depende de algo que se pierde al formatear el celular.

## Enfoques considerados

| Enfoque | A favor | En contra |
|---|---|---|
| **Widgets de la app de HA, bien armados** (elegido) | gratis, sin mantenimiento, estado al instante | diseño acotado a lo que la app permite |
| KWGT | diseño libre | pagado, estado con retraso, órdenes dudosas sin Tasker |
| App propia (Flutter/Glance) | diseño total, escucha MQTT | un proyecto entero solo para esto |

## Diseño

**En Home Assistant (versionado):**

- `homeassistant: customize:` en `configuration.yaml`: nombre e ícono parejos
  para `light.ampolleta` (Living), `light.luz_pieza` (Pieza),
  `light.lampara_escritorio` (Lámpara) y `light.tira_led` (Tira).
- Ocultar la entidad fantasma `light.ampolleta_a60_85w_westinghouse` si no
  tiene dispositivo detrás.

**En el celular (página 2 del launcher):**

- Arriba, un **widget de plantilla** ancho: el estado de las 4 luces, lo
  encendido en ámbar y lo apagado en gris.
- Debajo, en fila, **4 widgets de entidad** 1×1: tocar alterna la luz, y
  muestran su estado.
- **Fondo transparente**, texto blanco, en todos (elegido por Pato: deja ver
  el fondo de pantalla).
- Se quitan los 3 widgets de botón de antes.
- **Ajustes rápidos:** Living, Pieza, Lámpara, Tira y Buenas noches.

**Respaldo:** el texto de la plantilla se guarda en
`servidor/homeassistant/widgets-android.md`, con cómo rearmar todo tras
formatear el celular.

## Cambio durante la construcción

El Launcher POCO deja cada widget de HA en 2×1 y no ofrece cambiarle el
tamaño al mantenerlo apretado (aparece recién después de arrastrarlo). Pato
eligió entonces un **bloque 2×2** de widgets de entidad, con la plantilla como
encabezado de dos líneas (cuántas encendidas y cuáles) estirada a 4 columnas.
La plantilla vive en HA (`sensor.widget_luces`, atributo `html`), no en el
celular. Detalle y receta: `servidor/homeassistant/widgets-android.md`.

Después, por estética (pedido de Pato): los widgets de entidad se cambiaron
por **widgets de botón** (ícono y nombre), porque el "Activado/Desactivado" en
grande era lo que más afeaba; el estado de cada luz pasó al encabezado (● ámbar
encendida con brillo y color, ○ gris apagada, ✕ sin red), con grises claros
para el fondo oscuro.

## Quién hace qué

Claude hace todo, incluido el celular por `adb` (toques y capturas), aunque
tarde más: lo pidió Pato.

## Queda al criterio de quien lo construye

Los íconos exactos (`mdi:`), el tamaño del texto y el orden de las luces en la
fila (por defecto: Living, Pieza, Lámpara, Tira).
