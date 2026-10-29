#!/usr/bin/env python3
"""analizar_grabacion.py - toma un WAV y lo pasa por los dos motores.

Sirve para separar culpas cuando el asistente "no responde": muestra el nivel
de la grabacion, que entendio Whisper y si openWakeWord reconocio la palabra.
Asi se sabe si el problema es el microfono, el detector o la transcripcion.

Uso:  python3 analizar_grabacion.py grabacion.wav
"""
import array
import json
import socket
import sys
import wave

WHISPER = ("127.0.0.1", 10300)
WAKE = ("127.0.0.1", 10400)


def enviar(s, tipo, datos=None, payload=b""):
    cab = {"type": tipo, "data": datos or {}}
    if payload:
        cab["payload_length"] = len(payload)
    s.sendall(json.dumps(cab).encode() + b"\n" + payload)


def leer(f):
    linea = f.readline()
    if not linea:
        return None
    cab = json.loads(linea)
    n = cab.get("data_length") or 0
    datos = json.loads(f.read(n)) if n else (cab.get("data") or {})
    n = cab.get("payload_length") or 0
    return cab["type"], datos, (f.read(n) if n else b"")


def stream(destino, primero, audio, rate):
    s = socket.create_connection(destino, timeout=180)
    f = s.makefile("rb")
    fmt = {"rate": rate, "width": 2, "channels": 1}
    enviar(s, primero[0], primero[1])
    enviar(s, "audio-start", fmt)
    for i in range(0, len(audio), 2048):
        enviar(s, "audio-chunk", fmt, audio[i:i + 2048])
    enviar(s, "audio-stop", {})
    s.settimeout(120)
    eventos = []
    try:
        while True:
            msg = leer(f)
            if msg is None:
                break
            eventos.append(msg)
            if msg[0] in ("transcript",):
                break
    except (socket.timeout, OSError):
        pass
    s.close()
    return eventos


w = wave.open(sys.argv[1])
rate = w.getframerate()
audio = w.readframes(w.getnframes())
m = array.array("h")
m.frombytes(audio)
pico = max(max(m), -min(m))
prom = int((sum(x * x for x in m) / len(m)) ** 0.5)
saturadas = sum(1 for x in m if abs(x) > 32000)
print("  audio:     %.1f s a %d Hz" % (len(m) / rate, rate))
print("  nivel:     pico %d | promedio %d" % (pico, prom))
print("  saturacion: %d muestras al tope (%.2f%%)" % (saturadas, 100.0 * saturadas / len(m)))

print("  -- que reconocio el detector de palabra --")
det = [e for e in stream(WAKE, ("detect", {}), audio, rate) if e[0] == "detection"]
if det:
    for e in det:
        print("     DETECTO: %s" % e[1].get("name"))
else:
    print("     ninguna deteccion")

print("  -- que entendio Whisper --")
tr = [e for e in stream(WHISPER, ("transcribe", {"language": "es"}), audio, rate) if e[0] == "transcript"]
print("     %s" % (tr[0][1].get("text", "").strip() if tr else "(nada)"))
