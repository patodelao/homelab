# Widgets de luces en Android — plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** las 4 luces con nombre e ícono parejos en HA, y en el celular un widget de plantilla + 4 de entidad transparentes + 5 ajustes rápidos.

**Architecture:** nombres e íconos por `homeassistant: customize:` (versionado); los widgets se configuran en la app de HA del celular por `adb` (toques + `uiautomator dump` + capturas); la plantilla se respalda en el repo.

**Tech Stack:** Home Assistant 2026.9.3 (Docker), app de HA Android 2026.10.1, adb.

**Spec:** `docs/superpowers/specs/2026-11-23-widgets-android-design.md`

## Global Constraints

- Nombres: `light.ampolleta` → **Living**, `light.luz_pieza` → **Pieza**, `light.lampara_escritorio` → **Lámpara**, `light.tira_led` → **Tira**.
- Fondo de todos los widgets: **transparente**, texto blanco.
- El repo es público: nada de IPs nuevas, MACs ni claves en lo versionado.
- Commits en español, sin firma de Claude.
- Antes de reiniciar HA: validar con `check_config` (ver `COMANDOS.md`).

## Review Focus

- Una luz `unavailable` (la ampolleta con el interruptor de pared apagado, la tira con la tele apagada): la plantilla tiene que decir "sin conexión", no romperse ni mostrar `None`.
- La tira con color (morada en modo juego): la plantilla dice el color, no solo "encendida".
- Cambiar `friendly_name` no debe romper automatizaciones, el HomeDeck ni el panel (usan `entity_id`, no el nombre).
- El widget de entidad tiene que **alternar** al tocarlo, no solo refrescar.
- Tras formatear el celular: `widgets-android.md` alcanza para rearmar todo.

---

### Task 1: Nombres e íconos en HA

**Files:**
- Modify: `servidor/homeassistant/configuration.yaml` (bloque `homeassistant: customize:`)

- [ ] Agregar `friendly_name` e `icon` a las 4 luces (íconos `mdi:` a criterio).
- [ ] Validar con la imagen de HA (`check_config`) antes de copiar.
- [ ] `scp` + reiniciar HA (avisado: corta el panel ~1 min).
- [ ] Verificar por la API/estado que las 4 tienen el nombre nuevo.
- [ ] Entidad fantasma `light.ampolleta_a60_85w_westinghouse`: si no tiene dispositivo vivo, ocultarla (registro de entidades, no versionado).
- [ ] Commit `feat(ha): nombres e iconos parejos para las luces`.

### Task 2: Plantilla del widget

**Files:**
- Create: `servidor/homeassistant/widgets-android.md`

- [ ] Escribir la plantilla (HTML básico: `<b>`, `<font color>`, `<br>`); probarla contra HA con `POST /api/template` y los 3 estados: encendida, apagada, `unavailable`.
- [ ] Documentar en `widgets-android.md` la plantilla y la receta para rearmar widgets y ajustes rápidos.

### Task 3: El celular

- [ ] Quitar los 3 widgets de botón viejos de la página 2.
- [ ] Poner el widget de plantilla (ancho) y 4 de entidad (1×1) en fila, fondo transparente, tocar = alternar.
- [ ] Configurar 5 ajustes rápidos (las 4 luces + `script.buenas_noches`) y agregarlos a la cortina.
- [ ] Captura final; probar un toque real en un widget y ver el cambio en HA.
- [ ] Commit `docs(ha): widgets de Android y cómo rearmarlos`.
