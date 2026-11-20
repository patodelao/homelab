"""Los cuerpos de las mascotas: de SVG a imagen de LVGL, dentro del firmware.

    python arte/a_lvgl.py            (desde firmware/homedeck)

Para cada arte/<nombre>.svg:
  1. Inkscape lo pasa a PNG del tamaño de la caja de la mascota (200x136), con
     transparencia y bordes suavizados -> arte/png/<nombre>.png
  2. el PNG pasa a main/mascotas/cuerpo_<nombre>.c, un lv_img_dsc_t en formato
     LV_IMG_CF_TRUE_COLOR_ALPHA: por pixel, el color RGB565 y la opacidad.

El color va con los bytes cambiados (byte alto primero) porque el proyecto
compila con LV_COLOR_16_SWAP: asi espera LVGL los colores en memoria, y asi
salen al panel. El .c generado lo verifica al compilar.

Necesita Inkscape (1.x) y Pillow. El Python que trae Inkscape tiene los dos.
"""
import os
import subprocess
import sys

from PIL import Image

AQUI = os.path.dirname(os.path.abspath(__file__))
SALIDA_C = os.path.join(AQUI, "..", "main", "mascotas")
SALIDA_PNG = os.path.join(AQUI, "png")
INKSCAPE = os.environ.get("INKSCAPE", "inkscape")   # el del PATH (/usr/bin/inkscape)
ANCHO, ALTO = 200, 136   # CARA_W x CARA_H de mascota.c


def a_png(svg, png):
    subprocess.run([INKSCAPE, svg, "--export-type=png", f"--export-filename={png}",
                    f"--export-width={ANCHO}", f"--export-height={ALTO}"],
                   check=True, capture_output=True)


def a_c(png, nombre, svg_rel):
    im = Image.open(png).convert("RGBA")
    if im.size != (ANCHO, ALTO):
        sys.exit(f"{png}: mide {im.size}, se esperaba {ANCHO}x{ALTO}")
    datos = bytearray()
    for r, g, b, a in im.getdata():
        if a == 0:
            datos += b"\x00\x00\x00"
            continue
        c = ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)
        datos += bytes((c >> 8, c & 0xFF, a))     # LV_COLOR_16_SWAP: byte alto primero

    filas = []
    for i in range(0, len(datos), 24):
        filas.append("    " + ", ".join(f"0x{v:02x}" for v in datos[i:i + 24]) + ",")
    os.makedirs(SALIDA_C, exist_ok=True)
    with open(os.path.join(SALIDA_C, f"cuerpo_{nombre}.c"), "w", encoding="utf-8", newline="\n") as f:
        f.write(f"/* Generado por arte/a_lvgl.py desde {svg_rel}: no editar a mano. */\n")
        f.write('#include "lvgl.h"\n\n')
        f.write("#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP != 1\n")
        f.write('#error "los cuerpos de las mascotas se generan para RGB565 con LV_COLOR_16_SWAP"\n')
        f.write("#endif\n\n")
        f.write("static const LV_ATTRIBUTE_MEM_ALIGN uint8_t mapa[] = {\n")
        f.write("\n".join(filas))
        f.write("\n};\n\n")
        f.write(f"const lv_img_dsc_t cuerpo_{nombre} = {{\n")
        f.write("    .header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA,\n")
        f.write("    .header.always_zero = 0,\n")
        f.write("    .header.reserved = 0,\n")
        f.write(f"    .header.w = {ANCHO},\n")
        f.write(f"    .header.h = {ALTO},\n")
        f.write("    .data_size = sizeof(mapa),\n")
        f.write("    .data = mapa,\n")
        f.write("};\n")
    return len(datos)


def main():
    os.makedirs(SALIDA_PNG, exist_ok=True)
    for archivo in sorted(os.listdir(AQUI)):
        if not archivo.endswith(".svg"):
            continue
        nombre = archivo[:-4]
        svg = os.path.join(AQUI, archivo)
        png = os.path.join(SALIDA_PNG, nombre + ".png")
        a_png(svg, png)
        n = a_c(png, nombre, "arte/" + archivo)
        print(f"{nombre}: {n // 1024} kB")


if __name__ == "__main__":
    main()
