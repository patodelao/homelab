#!/usr/bin/env python3
"""
graficos_widget.py — Dibuja los módulos de gráficos del celular y los publica
como cámaras MQTT de Home Assistant.

Los widgets de Android no dibujan gráficos; el *widget de cámara* de la app de
HA sí muestra una imagen. Así que cada módulo (temperatura, CPU, juego, disco,
respaldo) es un PNG que este script dibuja y publica retenido en
labo/grafico/<módulo>; HA crea sola la cámara por discovery (camera.grafico_*),
sin YAML ni reinicio, y en el celular cada una va en su propio widget de
cámara. Juntos, en la página de monitoreo, se ven como un solo tablero.

Lee los datos de la base de HA (home-assistant_v2.db) en modo SOLO LECTURA: las
estadísticas de 5 minutos para las curvas de 24 h, las horarias para el juego
de 14 días, y el último estado de cada sensor para los números grandes. No
toca HA ni le pide nada.

Lo corre homelab-graficos.timer cada 10 minutos. A mano:
  ~/venv/bin/python graficos_widget.py            dibuja y publica
  ~/venv/bin/python graficos_widget.py --png DIR  solo dibuja, en DIR (pruebas)

Config por entorno: BROKER (127.0.0.1), HA_DB (la de ha-config).
"""
import json
import os
import sqlite3
import sys
import time
from datetime import datetime, timedelta

from PIL import Image, ImageDraw, ImageFont

BROKER = os.environ.get("BROKER", "127.0.0.1")
HA_DB = os.environ.get("HA_DB", os.path.expanduser("~/homelab/ha-config/home-assistant_v2.db"))

# --- Estilo: el del tema homelab y los widgets de luces/sistema ---------------
ESCALA = 2                                   # se dibuja al doble y se achica: bordes suaves
FONDO = (11, 16, 32, 185)                    # azul noche, translúcido sobre el fondo de pantalla
BORDE = (255, 255, 255, 28)
TEXTO = (238, 241, 245, 255)
GRIS = (208, 212, 218, 255)
TENUE = (140, 146, 154, 255)
AMBAR = (255, 200, 87, 255)
VERDE = (123, 216, 143, 255)
ROJO = (255, 107, 107, 255)
GRILLA = (255, 255, 255, 22)

FUENTES = "/usr/share/fonts/truetype/dejavu/"


def fuente(tam, negrita=False):
    nombre = "DejaVuSans-Bold.ttf" if negrita else "DejaVuSans.ttf"
    return ImageFont.truetype(FUENTES + nombre, tam * ESCALA)


# Tamaños en píxeles finales. Una celda del Launcher POCO mide ~216 x 320 px
# (1080 / 5 columnas); los módulos 2x1 son casi cuadrados y el de juego, 4x1.
CHICO = (432, 300)
ANCHO = (880, 300)


# --- Datos ---------------------------------------------------------------------
class Datos:
    def __init__(self, ruta):
        self.c = sqlite3.connect(f"file:{ruta}?mode=ro", uri=True, timeout=10)

    def _meta(self, sid):
        r = self.c.execute("select id from statistics_meta where statistic_id=?", (sid,)).fetchone()
        return r[0] if r else None

    def corto(self, sid, horas=24, tramo_min=15):
        """Las últimas `horas`, promediadas de a `tramo_min` minutos: [(ts, valor)].

        Las estadísticas de 5 minutos dibujadas tal cual son un serrucho en un
        widget de 400 px; de a 15 minutos (96 puntos en 24 h) se lee la forma."""
        m = self._meta(sid)
        if m is None:
            return []
        desde = time.time() - horas * 3600
        tramos = {}
        for t, v in self.c.execute(
                "select start_ts, mean from statistics_short_term where metadata_id=? and start_ts>=? "
                "order by start_ts", (m, desde)):
            if v is not None:
                tramos.setdefault(int(t // (tramo_min * 60)), []).append(v)
        return [(k * tramo_min * 60, sum(vs) / len(vs)) for k, vs in sorted(tramos.items())]

    def maximo_por_dia(self, sid, dias=14):
        """Máximo de cada día local de los últimos `dias` (el de hoy, de los 5 minutos)."""
        m = self._meta(sid)
        hoy = datetime.now().date()
        res = {hoy - timedelta(days=i): 0.0 for i in range(dias)}
        if m is None:
            return sorted(res.items())
        desde = time.time() - (dias + 1) * 86400
        for tabla in ("statistics", "statistics_short_term"):
            for t, v in self.c.execute(
                    f"select start_ts, max from {tabla} where metadata_id=? and start_ts>=?", (m, desde)):
                d = datetime.fromtimestamp(t).date()
                if d in res and v is not None:
                    res[d] = max(res[d], v)
        return sorted(res.items())

    def estado(self, eid):
        r = self.c.execute(
            "select s.state from states s join states_meta m on s.metadata_id=m.metadata_id "
            "where m.entity_id=? order by s.last_updated_ts desc limit 1", (eid,)).fetchone()
        return r[0] if r else None

    def numero(self, eid):
        try:
            return float(self.estado(eid))
        except (TypeError, ValueError):
            return None


# --- Dibujo --------------------------------------------------------------------
def lienzo(tam):
    w, h = tam[0] * ESCALA, tam[1] * ESCALA
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    m = 6 * ESCALA
    d.rounded_rectangle((m, m, w - m, h - m), radius=26 * ESCALA, fill=FONDO, outline=BORDE, width=ESCALA)
    return im, d


def terminar(im, tam):
    # La hora en que se dibujó, chica en la esquina: dice si el widget del
    # celular está al día (se refresca solo, o tocándolo).
    d = ImageDraw.Draw(im)
    d.text((im.size[0] - 26 * ESCALA, 22 * ESCALA), datetime.now().strftime("%H:%M"),
           font=fuente(12), fill=TENUE, anchor="rt")
    return im.resize(tam, Image.LANCZOS)


def encabezado(d, titulo, valor, color_valor, sub=""):
    x = 26 * ESCALA
    d.text((x, 22 * ESCALA), titulo.upper(), font=fuente(15), fill=TENUE)
    d.text((x, 44 * ESCALA), valor, font=fuente(38, True), fill=color_valor)
    if sub:
        d.text((x, 92 * ESCALA), sub, font=fuente(15), fill=GRIS)


def curva(im, d, puntos, caja, color, vmin=None, vmax=None):
    """Curva con un relleno degradado bajo la línea. caja = (x0, y0, x1, y1) en px finales."""
    x0, y0, x1, y1 = (v * ESCALA for v in caja)
    if len(puntos) < 2:
        d.text((x0, (y0 + y1) // 2), "juntando datos…", font=fuente(14), fill=TENUE)
        return
    vs = [v for _, v in puntos]
    lo = min(vs) if vmin is None else vmin
    hi = max(vs) if vmax is None else vmax
    if hi - lo < 1e-6:
        hi = lo + 1
    t0, t1 = puntos[0][0], puntos[-1][0]
    xy = [(x0 + (t - t0) / (t1 - t0 or 1) * (x1 - x0), y1 - (v - lo) / (hi - lo) * (y1 - y0))
          for t, v in puntos]
    for i in range(1, 4):                                    # grilla suave
        y = y0 + (y1 - y0) * i / 4
        d.line((x0, y, x1, y), fill=GRILLA, width=ESCALA)
    # Relleno: el área bajo la curva, con un degradado que se apaga hacia abajo.
    mascara = Image.new("L", im.size, 0)
    ImageDraw.Draw(mascara).polygon(xy + [(xy[-1][0], y1), (xy[0][0], y1)], fill=255)
    alto = int(y1 - y0) or 1
    degradado = Image.new("L", (1, alto))
    degradado.putdata([int(80 * (1 - i / alto)) for i in range(alto)])
    capa = Image.new("RGBA", im.size, (0, 0, 0, 0))
    tinta = Image.new("RGBA", (im.size[0], alto), color[:3] + (255,))
    tinta.putalpha(degradado.resize((im.size[0], alto)))
    capa.paste(tinta, (0, int(y0)))
    vacio = Image.new("RGBA", im.size, (0, 0, 0, 0))
    im.alpha_composite(Image.composite(capa, vacio, mascara))
    d.line(xy, fill=color, width=3 * ESCALA, joint="curve")
    r = 5 * ESCALA
    d.ellipse((xy[-1][0] - r, xy[-1][1] - r, xy[-1][0] + r, xy[-1][1] + r), fill=color)


def color_por(valor, aviso, alarma):
    if valor is None:
        return TENUE
    return ROJO if valor >= alarma else AMBAR if valor >= aviso else VERDE


def horas_txt(h):
    m = round((h or 0) * 60)
    return f"{m // 60} h {m % 60:02d}" if m >= 60 else f"{m} min"


def modulo_serie(datos, sid, eid, titulo, unidad, aviso, alarma, vmin=None, vmax=None):
    im, d = lienzo(CHICO)
    actual = datos.numero(eid)
    puntos = datos.corto(sid)
    color = color_por(actual, aviso, alarma)
    vs = [v for _, v in puntos]
    sub = f"24 h · mín {min(vs):.0f} · máx {max(vs):.0f}" if vs else "24 h"
    encabezado(d, titulo, "—" if actual is None else f"{actual:.0f}{unidad}", color, sub)
    curva(im, d, puntos, (26, 130, CHICO[0] - 26, CHICO[1] - 28), AMBAR, vmin, vmax)
    return terminar(im, CHICO)


def modulo_juego(datos):
    im, d = lienzo(ANCHO)
    dias = datos.maximo_por_dia("sensor.jugado_hoy")
    semana = datos.numero("sensor.jugado_esta_semana")
    hoy_h = dias[-1][1] if dias else 0
    encabezado(d, "Juego · 14 días", f"hoy {horas_txt(hoy_h)}", AMBAR if hoy_h else GRIS,
               f"esta semana {horas_txt(semana)}")
    x0, y0, x1, y1 = (v * ESCALA for v in (300, 34, ANCHO[0] - 30, ANCHO[1] - 52))
    tope = max([h for _, h in dias] + [1.0])
    paso = (x1 - x0) / len(dias)
    for i, (dia, h) in enumerate(dias):
        cx = x0 + paso * i + paso * 0.18
        alto = (y1 - y0) * h / tope
        es_hoy = i == len(dias) - 1
        relleno = AMBAR if es_hoy else (208, 212, 218, 150)
        if alto < 3 * ESCALA:
            d.rounded_rectangle((cx, y1 - 3 * ESCALA, cx + paso * 0.64, y1), radius=2 * ESCALA, fill=(255, 255, 255, 40))
        else:
            d.rounded_rectangle((cx, y1 - alto, cx + paso * 0.64, y1), radius=6 * ESCALA, fill=relleno)
        if i % 7 == 6 or es_hoy or i == 0:
            etiqueta = "hoy" if es_hoy else dia.strftime("%d/%m")
            d.text((cx + paso * 0.32, y1 + 8 * ESCALA), etiqueta, font=fuente(12),
                   fill=AMBAR if es_hoy else TENUE, anchor="mt")
    d.line((x0, y0, x1, y0), fill=GRILLA, width=ESCALA)        # la línea del máximo
    d.text((x0, y0 - 4 * ESCALA), f"máx {horas_txt(tope)}", font=fuente(12), fill=TENUE, anchor="lb")
    return terminar(im, ANCHO)


def modulo_disco(datos):
    im, d = lienzo(CHICO)
    uso = datos.numero("sensor.servidor_disco")
    color = color_por(uso, 80, 90)
    encabezado(d, "Disco del servidor", "—" if uso is None else f"{uso:.0f} %", color, "usado del disco interno")
    x0, y0, x1, y1 = (v * ESCALA for v in (26, 190, CHICO[0] - 26, 222))
    d.rounded_rectangle((x0, y0, x1, y1), radius=16 * ESCALA, fill=(255, 255, 255, 30))
    if uso:
        ancho = max((x1 - x0) * min(uso, 100) / 100, y1 - y0)
        d.rounded_rectangle((x0, y0, x0 + ancho, y1), radius=16 * ESCALA, fill=color)
    for lim, txt in ((80, "80"), (90, "90")):
        x = x0 + (x1 - x0) * lim / 100
        d.line((x, y0 - 6 * ESCALA, x, y1 + 6 * ESCALA), fill=TENUE, width=ESCALA)
        d.text((x, y1 + 10 * ESCALA), txt, font=fuente(11), fill=TENUE, anchor="mt")
    return terminar(im, CHICO)


def modulo_respaldo(datos):
    im, d = lienzo(CHICO)
    crudo = datos.estado("sensor.servidor_ultimo_respaldo")
    try:
        cuando = datetime.fromisoformat(crudo).astimezone()
        dias = (datetime.now().astimezone().date() - cuando.date()).days
    except (TypeError, ValueError):
        cuando, dias = None, None
    color = ROJO if dias is None or dias > 8 else AMBAR if dias > 6 else VERDE
    valor = "sin dato" if dias is None else "de hoy" if dias == 0 else "ayer" if dias == 1 else f"hace {dias} d"
    encabezado(d, "Respaldo", valor, color, cuando.strftime("%d/%m %H:%M") if cuando else "")
    # el próximo: los domingos a las 04:00 (cron)
    ahora = datetime.now()
    prox = (ahora + timedelta(days=(6 - ahora.weekday()) % 7)).replace(hour=4, minute=0, second=0, microsecond=0)
    if prox <= ahora:
        prox += timedelta(days=7)
    cx, cy, r = 26 * ESCALA + 14 * ESCALA, 205 * ESCALA, 14 * ESCALA
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=color)
    d.text((cx + r + 12 * ESCALA, cy), f"próximo: dom {prox.strftime('%d/%m')} 04:00",
           font=fuente(14), fill=GRIS, anchor="lm")
    return terminar(im, CHICO)


def modulo_resumen(datos):
    """El resumen de la casa, en el mismo panel que los gráficos (antes era texto
    suelto sobre el fondo: sensor.widget_sistema). Una línea por cosa, con su ●."""
    im, d = lienzo(ANCHO)
    t = datos.numero("sensor.servidor_temperatura")
    cpu = datos.numero("sensor.servidor_cpu")
    disco = datos.numero("sensor.servidor_disco")
    vivo = datos.estado("binary_sensor.servidor") == "on"
    crudo = datos.estado("sensor.servidor_ultimo_respaldo")
    try:
        dias = (datetime.now().astimezone().date() - datetime.fromisoformat(crudo).astimezone().date()).days
    except (TypeError, ValueError):
        dias = None
    c_srv = ROJO if not vivo or (t or 0) >= 80 or (disco or 0) >= 90 else \
        AMBAR if (t or 0) >= 70 or (disco or 0) >= 80 else VERDE
    c_resp = ROJO if dias is None or dias > 8 else AMBAR if dias > 6 else VERDE
    peor = "alarma" if ROJO in (c_srv, c_resp) else "aviso" if AMBAR in (c_srv, c_resp) else "todo bien"
    c_peor = ROJO if peor == "alarma" else AMBAR if peor == "aviso" else VERDE
    jugando = datos.estado("binary_sensor.pc_escritorio_jugando") == "on"
    pc = datos.estado("binary_sensor.pc_escritorio") == "on"
    x = 26 * ESCALA
    d.text((x, 22 * ESCALA), "SISTEMA", font=fuente(15), fill=TENUE)
    d.text((x, 42 * ESCALA), peor, font=fuente(30, True), fill=c_peor)
    filas = [
        (c_srv, "Servidor", "sin conexión" if not vivo else
         f"{t or 0:.0f} °C · CPU {cpu or 0:.0f} % · disco {disco or 0:.0f} %"),
        (c_resp, "Respaldo", "sin dato" if dias is None else "de hoy" if dias == 0 else
         "ayer" if dias == 1 else f"hace {dias} días"),
        (GRIS, "Juego", f"hoy {horas_txt(datos.numero('sensor.jugado_hoy'))} · "
                        f"semana {horas_txt(datos.numero('sensor.jugado_esta_semana'))}"),
        (AMBAR if jugando else VERDE if pc else TENUE, "PC", "jugando" if jugando else "prendido" if pc else "apagado"),
    ]
    y = 92 * ESCALA
    for color, nombre, valor in filas:
        r = 6 * ESCALA
        d.ellipse((x, y + 9 * ESCALA - r, x + 2 * r, y + 9 * ESCALA + r), fill=color)
        d.text((x + 26 * ESCALA, y), nombre, font=fuente(17, True), fill=TEXTO)
        d.text((x + 150 * ESCALA, y), valor, font=fuente(17), fill=GRIS)
        y += 44 * ESCALA
    return terminar(im, ANCHO)


def dibujar_todo():
    datos = Datos(HA_DB)
    return {
        "resumen": ("Resumen", modulo_resumen(datos)),
        "temp": ("Temperatura", modulo_serie(datos, "sensor.servidor_temperatura", "sensor.servidor_temperatura",
                                             "Servidor · temp", " °C", 70, 80)),
        "cpu": ("CPU", modulo_serie(datos, "sensor.servidor_cpu", "sensor.servidor_cpu",
                                    "Servidor · CPU", " %", 70, 90, vmin=0)),
        "juego": ("Juego", modulo_juego(datos)),
        "disco": ("Disco", modulo_disco(datos)),
        "respaldo": ("Respaldo", modulo_respaldo(datos)),
    }


# --- Publicar ------------------------------------------------------------------
def publicar(modulos):
    import io

    import paho.mqtt.client as mqtt

    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="homelab-graficos")
    c.connect(BROKER, 1883, 30)
    c.loop_start()
    dispositivo = {"identifiers": ["labo_graficos"], "name": "Gráficos", "manufacturer": "homelab",
                   "model": "graficos_widget.py"}
    pendientes = []
    for clave, (nombre, im) in modulos.items():
        cfg = {"name": nombre, "object_id": f"grafico_{clave}", "unique_id": f"labo_grafico_{clave}",
               "topic": f"labo/grafico/{clave}", "device": dispositivo}
        pendientes.append(c.publish(f"homeassistant/camera/labo_grafico_{clave}/config",
                                    json.dumps(cfg, ensure_ascii=False), qos=1, retain=True))
        buf = io.BytesIO()
        im.save(buf, "PNG", optimize=True)
        pendientes.append(c.publish(f"labo/grafico/{clave}", buf.getvalue(), qos=1, retain=True))
    for p in pendientes:
        p.wait_for_publish(10)
    c.loop_stop()
    c.disconnect()


def main():
    modulos = dibujar_todo()
    if len(sys.argv) == 3 and sys.argv[1] == "--png":
        os.makedirs(sys.argv[2], exist_ok=True)
        for clave, (_, im) in modulos.items():
            im.save(os.path.join(sys.argv[2], f"{clave}.png"))
        print("dibujados en", sys.argv[2])
        return
    publicar(modulos)
    print("publicados:", ", ".join(modulos))


if __name__ == "__main__":
    main()
