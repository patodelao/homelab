#!/usr/bin/env python3
"""probar_voz.py - prueba el asistente local de punta a punta, sin microfono.

Piper dice una frase -> ese audio se le da a Whisper -> se compara lo que
entendio. De paso cronometra las dos etapas, que es lo que define si el
asistente se siente instantaneo o lento.

El protocolo Wyoming es simple: una linea JSON por mensaje y, si el mensaje
trae audio, los bytes crudos van pegados despues de la linea.
"""
import json
import socket
import sys
import time

PIPER = ("127.0.0.1", 10200)
WHISPER = ("127.0.0.1", 10300)
FRASES = ["enciende la luz de la pieza",
          "apaga la ampolleta del living",
          "que temperatura hace en el servidor"]


def enviar(sock, tipo, datos=None, payload=b""):
    cab = {"type": tipo, "data": datos or {}}
    if payload:
        cab["payload_length"] = len(payload)
    sock.sendall(json.dumps(cab).encode() + b"\n" + payload)


def leer(f):
    """Devuelve (tipo, datos, payload) o None si se corto.

    Ojo con el formato: la cabecera es una linea JSON, pero los datos NO van
    adentro, van en un bloque aparte de 'data_length' bytes pegado despues (y
    sin salto de linea). Si no se lee ese bloque, la siguiente lectura mezcla
    basura con la cabecera siguiente.
    """
    linea = f.readline()
    if not linea:
        return None
    cab = json.loads(linea)
    n = cab.get("data_length") or 0
    datos = json.loads(f.read(n)) if n else (cab.get("data") or {})
    n = cab.get("payload_length") or 0
    payload = f.read(n) if n else b""
    return cab["type"], datos, payload


def hablar(texto):
    """Piper: texto -> (audio PCM, rate, segundos que tardo)."""
    t0 = time.time()
    s = socket.create_connection(PIPER, timeout=60)
    f = s.makefile("rb")
    enviar(s, "synthesize", {"text": texto,
                             "voice": {"name": "es_ES-davefx-medium"}})
    audio, rate, width, canales = b"", 22050, 2, 1
    while True:
        msg = leer(f)
        if msg is None or msg[0] == "audio-stop":
            break
        tipo, datos, payload = msg
        if tipo == "audio-start":
            rate = datos.get("rate", rate)
            width = datos.get("width", width)
            canales = datos.get("channels", canales)
        elif tipo == "audio-chunk":
            audio += payload
    s.close()
    return audio, rate, width, canales, time.time() - t0


def escuchar(audio, rate, width, canales):
    """Whisper: audio -> (texto, segundos que tardo)."""
    t0 = time.time()
    s = socket.create_connection(WHISPER, timeout=120)
    f = s.makefile("rb")
    fmt = {"rate": rate, "width": width, "channels": canales}
    enviar(s, "transcribe", {"language": "es"})
    enviar(s, "audio-start", fmt)
    # Trozos de ~0,25 s, PERO alineados a muestras completas: cada muestra
    # ocupa width*canales bytes y el servidor rechaza un trozo partido al medio
    # ("not a whole number of frames").
    marco = width * canales
    paso = (rate * marco // 4) // marco * marco
    for i in range(0, len(audio), paso):
        enviar(s, "audio-chunk", fmt, audio[i:i + paso])
    enviar(s, "audio-stop", {})
    texto = ""
    while True:
        msg = leer(f)
        if msg is None:
            break
        if msg[0] == "transcript":
            texto = (msg[1].get("text") or "").strip()
            break
    s.close()
    return texto, time.time() - t0


def main():
    ok = 0
    for frase in FRASES:
        audio, rate, width, canales, t_voz = hablar(frase)
        segs = len(audio) / (rate * width * canales)
        texto, t_oido = escuchar(audio, rate, width, canales)
        limpio = texto.lower().strip(" .,¿?¡!")
        acierto = limpio == frase
        ok += acierto
        print("  dije:     %s" % frase)
        print("  entendio: %s   %s" % (texto or "(nada)", "OK" if acierto else "<- distinto"))
        print("  tiempos:  hablar %.1fs | audio %.1fs | entender %.1fs%s" % (
            t_voz, segs, t_oido,
            "  (%.1fx tiempo real)" % (t_oido / segs) if segs else ""))
        print()
    print("  %d de %d frases exactas" % (ok, len(FRASES)))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
