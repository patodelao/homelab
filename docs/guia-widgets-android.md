# Guía: reinstalar mis widgets de luces en el celular

Paso a paso para dejar el celular como estaba después de formatearlo o de
reinstalar la app de Home Assistant: el bloque de luces en la pantalla de inicio
y la página de luces en la cortina. Las capturas son del Redmi Note 10 5G
(Android 13, MIUI 14, Launcher POCO) con la app de HA 2026.10.1, el
23-11-2026. En otro celular los menús pueden llamarse distinto, pero los pasos
son los mismos.

Así queda:

![El bloque terminado: el encabezado con el estado de cada luz y los cuatro botones](img/widgets/01-resultado.png)

- **Arriba**, el encabezado: cuántas luces hay encendidas y cómo está cada una
  (● ámbar encendida, con brillo y color · ○ gris apagada · ✕ sin red).
- **Abajo**, cuatro botones: tocar uno prende o apaga esa luz.

> Lo que se ve en el encabezado (colores, símbolos) **no se configura en el
> celular**: lo arma Home Assistant, en `sensor.widget_luces`. El celular solo
> lo muestra. Detalles técnicos en
> [`servidor/homeassistant/widgets-android.md`](../servidor/homeassistant/widgets-android.md).

## 0. La app de Home Assistant

1. Instalar **Home Assistant** desde Play Store (la app oficial, de *Home
   Assistant*).
2. Al abrirla, elegir el servidor de la casa. Si no lo encuentra solo, escribir
   la dirección: en casa, `http://192.168.1.104:8123`; desde afuera, por
   Tailscale (ver [`servidor/README.md`](../servidor/README.md)).
3. Entrar con el usuario de siempre y aceptar los permisos que pida.

## 1. El encabezado (widget de plantilla)

1. En la pantalla de inicio, **mantener apretado un lugar vacío**. Abajo
   aparece el botón **Widgets**:

   ![Modo edición del launcher, con el botón Widgets abajo](img/widgets/02-modo-edicion.png)

2. Tocar **Widgets** y bajar hasta el grupo **Home Assistant** (está casi al
   final de la lista, y la lista **no** va en orden alfabético):

   ![El grupo Home Assistant en la lista de widgets](img/widgets/03-lista-widgets.png)

3. Deslizar esa fila hacia la izquierda hasta **Widget de plantilla** y
   tocarlo:

   ![El widget de plantilla en la fila de Home Assistant](img/widgets/04-widget-plantilla-lista.png)

4. Se abre su configuración. Llenarla así:

   | Campo | Valor |
   |---|---|
   | Plantilla | `{{ state_attr("sensor.widget_luces", "html") }}` |
   | Tamaño del texto del widget | `15` |
   | Tema del widget | **Transparente** |
   | Color del texto del widget | **Blanco** |

   La **vista previa** ya tiene que mostrar las luces. Si dice que la plantilla
   está vacía o da error, revisar las comillas y las llaves.

   ![La configuración del widget de plantilla, ya llena](img/widgets/05-config-plantilla.png)

5. Tocar **Añadir widget**.

## 2. Los cuatro botones (widget de botón)

Repetir **una vez por luz**: mantener apretado un lugar vacío → **Widgets** →
**Home Assistant** → **Botón de acción** (el primero de la fila).

| Acción | Entity ID | Icono (buscar) | Etiqueta |
|---|---|---|---|
| `light.toggle` | `light.luz_pieza` | `ceiling-light` | Pieza |
| `light.toggle` | `light.lampara_escritorio` | `desk-lamp` | Escritorio |
| `light.toggle` | `light.tira_led` | `led-strip-variant` | Tira |
| `light.toggle` | `light.ampolleta` | `lightbulb` | Living |

1. **Acción**: escribir `light.toggle` y tocar la sugerencia. Aparecen los
   campos de esa acción.
2. **Entity ID**: escribir la entidad de la tabla y tocar la sugerencia. **Los
   demás campos quedan vacíos**: el `255, 100, 100` de *Rgb Color* es solo un
   ejemplo en gris.

   ![La acción light.toggle con su Entity ID](img/widgets/07-config-boton-entidad.png)

3. Bajar. **Icono**: tocar el botón azul, buscar el nombre de la tabla (en
   inglés) y elegir el primero, el relleno. Para Living, el de la ampolleta
   simple, **no** el de la cabeza con ampolleta (`head-lightbulb`), que sale
   primero.

   ![El buscador de iconos con ceiling-light](img/widgets/08-icono.png)

4. **Etiqueta**: el nombre de la tabla. **Tema del widget**: **Transparente**.
   **Texto del widget/color del icono**: **Blanco**. *Requerir autenticación*,
   sin marcar.

   ![El resto de la configuración del botón](img/widgets/06-config-boton-1.png)

5. Tocar **Añadir widget**.

## 3. Ordenarlos

El launcher pone cada widget en el primer lugar libre. Para moverlo:
**mantenerlo apretado y, sin soltar, arrastrarlo**.

La idea es dejar el encabezado arriba y los botones en un cuadrado de 2×2
debajo: Pieza y Escritorio en la primera fila, Tira y Living en la segunda.

### Agrandar el encabezado (lo que no es obvio)

Cada widget entra en 2×1 (2 de las 5 columnas) y el encabezado necesita 4.
**Mantenerlo apretado no muestra cómo agrandarlo**: solo aparece *Editar /
Eliminar*. Los tiradores aparecen recién **después de arrastrarlo**:

1. Arrastrar el encabezado a otro lugar y soltarlo.
2. Arrastrarlo de vuelta y soltarlo.
3. Ahora tiene un marco azul con **puntos en los bordes**. Arrastrar el punto
   de la derecha hasta alinearlo con el borde derecho de los botones:

   ![El encabezado con el marco azul y sus tiradores](img/widgets/10-tiradores.png)

4. Tocar un lugar vacío para terminar.

### Cambiar un widget ya puesto

Mantenerlo apretado → **Editar** vuelve a abrir su configuración de Home
Assistant. **Eliminar** lo saca.

![El menú Editar / Eliminar sobre un widget](img/widgets/09-editar-widget.png)

## 4. La página de luces en la cortina

Cinco recuadros en los ajustes rápidos (la cortina que se baja desde arriba),
para usar las luces desde cualquier pantalla, incluso con otra app abierta.

1. En la app de HA: menú (☰) → **Configuración** → **Aplicación Companion**:

   ![Configuración de HA, con Aplicación Companion](img/widgets/11-configuracion.png)

2. Bajar hasta **Ajustes rápidos** → **Administrar recuadros**:

   ![Ajustes rápidos y Administrar recuadros](img/widgets/12-ajustes-rapidos.png)

3. Para cada recuadro, elegirlo arriba en *Selecciona un recuadro para
   editarlo* y llenar:

   | Recuadro | Etiqueta | Entidad (buscar) |
   |---|---|---|
   | 1 | Living | Living |
   | 2 | Pieza | Pieza |
   | 3 | Escritorio | Lámpara |
   | 4 | Tira | Tira |
   | 5 | Buenas noches | Buenas noches |

   El icono lo toma de la entidad. Activar **Vibrar al pulsar**.

   ![Un recuadro configurado: Living](img/widgets/13-recuadro.png)

4. Tocar **Añadir tarjeta**. Android pregunta si agregarla a los ajustes
   rápidos: **Agregar tarjeta**.

Los cinco quedan juntos en una página propia de la cortina (deslizar hacia la
izquierda hasta encontrarla):

![La página de la cortina con las luces y Buenas noches](img/widgets/14-cortina.png)

## 5. La página de monitoreo (su propia página)

Una página aparte de la pantalla de inicio, solo para mirar cómo anda la casa:
arriba el resumen en texto y debajo cinco módulos de gráficos. Cada módulo es
**un widget separado**, pero juntos se ven como un solo tablero, igual que el
bloque de luces.

![La página de monitoreo](img/widgets/16-monitoreo.png)

| Módulo | Widget | Entidad | Tamaño |
|---|---|---|---|
| Resumen | de plantilla | `{{ state_attr("sensor.widget_sistema", "html") }}` | 4×2 |
| Temperatura 24 h | de cámara | `camera.graficos_temperatura` | 2×1 |
| CPU 24 h | de cámara | `camera.graficos_cpu` | 2×1 |
| Juego, 14 días | de cámara | `camera.graficos_juego` | 4×1 |
| Disco | de cámara | `camera.graficos_disco` | 2×1 |
| Respaldo | de cámara | `camera.graficos_respaldo` | 2×1 |

Los puntos y números de color: **verde** bien, **ámbar** aviso, **rojo**
alarma (servidor caído o a 80 °C, disco al 90 %, respaldo de más de 8 días).
Cada módulo tiene en la esquina **la hora en que se dibujó**: el servidor los
redibuja cada 10 minutos, y **tocar un módulo lo actualiza**.

1. **Crear la página:** el launcher no tiene un "+" para páginas nuevas. Se
   crea **arrastrando un widget hasta el borde derecho de la última página** y
   dejándolo ahí un par de segundos: aparece una página vacía y se suelta en
   ella.
2. **El resumen:** *Widgets* → *Home Assistant* → **Widget de plantilla**, con
   la plantilla de la tabla, tamaño de texto `15`, tema **Transparente**, texto
   **Blanco**.
3. **Cada módulo:** *Widgets* → *Home Assistant* → **Widget de cámara**
   (el segundo de la fila). En *ID de la entidad*, la de la tabla (tocar la
   sugerencia); *Acción al pulsar*: **Actualizar**. *Añadir widget*.
4. **Ordenarlos:** los de cámara entran en 2×2. Con los tiradores (ver
   *Agrandar el encabezado*, arriba: aparecen después de arrastrar el widget)
   achicarlos a una fila, y estirar el de juego a 4 columnas. El resumen,
   también a 4 columnas, para que todo quede alineado.

   Si no hay espacio para un 2×2 nuevo, el launcher lo manda a otra página:
   conviene ir achicando cada módulo apenas se agrega.

Cómo se dibujan los módulos (y cómo agregar otro): [`servidor/graficos/`](../servidor/graficos/README.md).

## 6. Comprobar

- Tocar **Escritorio**: la lámpara del escritorio tiene que prenderse, y el
  encabezado pasar a "1 de 4" con *Lámpara* en ámbar. Tocar de nuevo para
  apagarla.
- Si el encabezado no se actualiza, tocarlo: eso lo refresca.

## Si algo no anda

| Qué pasa | Qué hacer |
|---|---|
| No aparece el grupo Home Assistant en *Widgets* | La app no está instalada o no se abrió nunca: abrirla y entrar al servidor |
| La vista previa de la plantilla no muestra nada | Revisar que diga exactamente `sensor.widget_luces` y `"html"`, con las comillas dobles |
| Un botón no hace nada | Mirar en el encabezado si esa luz tiene ✕: está sin red (la tira con la tele apagada, la ampolleta con el interruptor de pared apagado) |
| El encabezado dice algo viejo | Tocarlo. Si sigue igual, revisar que la app tenga acceso en segundo plano (Aplicación Companion → *Acceso en segundo plano*) |
| No sale el aviso de *Agregar tarjeta* | Editar la cortina a mano (lápiz en la cortina) y arrastrar los recuadros de Home Assistant |
