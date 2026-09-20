#!/usr/bin/env python3
"""probar_palabra.py - prueba si el detector reconoce cada palabra de activacion.

Piper dice la palabra (con acento espanol, que es como la va a decir uno) y ese
audio se le entrega a openWakeWord. Asi se ve cual de las cinco palabras es
realista en castellano, sin tener que gritarle al microfono a ciegas.

Las palabras de openWakeWord estan entrenadas con pronunciacion INGLESA: "hey
jarvis" dicho a la espanola ("jarvis" con jota) puede no disparar nunca.
"""
import json
import socket
import sys
import time

PIPER = ("127.0.0.1", 10200)
WAKE = ("127.0.0.1", 10400)
VOZ = "es_ES-davefx-medium"
PRUEBAS = [("hey jarvis", "hey_jarvis"), ("ei yarvis", "hey_jarvis"),
           ("okey nabu", "ok_nabu"), ("oquei nabu", "ok_nabu"),
           ("alexa", "alexa"), ("hey mycroft", "hey_mycroft")]


def enviar(sock, tipo, datos=None, payload=b""):
    cab = {"type": tipo, "data": datos or {}}
    if payload:
        cab["payload_length"] = len(payload)
    sock.sendall(json.dumps(cab).encode() + b"\n" + payload)


def leer(f):
    linea = f.readline()
    if not linea:
        return None
    cab = json.loads(linea)
    n = cab.get("data_length") or 0
    datos = json.loads(f.read(n)) if n else (cab.get("data") or {})
    n = cab.get("payload_length") or 0
    return cab["type"], datos, (f.read(n) if n else b"")


def hablar(texto):
    s = socket.create_connection(PIPER, timeout=60)
    f = s.makefile("rb")
    enviar(s, "synthesize", {"text": texto, "voice": {"name": VOZ}})
    audio, rate = b"", 22050
    while True:
        msg = leer(f)
        if msg is None or msg[0] == "audio-stop":
            break
        if msg[0] == "audio-start":
            rate = msg[1].get("rate", rate)
        elif msg[0] == "audio-chunk":
            audio += msg[2]
    s.close()
    return audio, rate


def a_16k(audio, rate):
    """Remuestrea a 16 kHz, que es lo unico que acepta el detector."""
    import array
    if rate == 16000:
        return audio
    m = array.array("h")
    m.frombytes(audio)
    paso = rate / 16000.0
    salida = array.array("h", [0]) * int(len(m) / paso)
    for i in range(len(salida)):
        salida[i] = m[int(i * paso)]
    return salida.tobytes()


def detectar(audio):
    """Devuelve la lista de palabras que el detector creyo escuchar."""
    s = socket.create_connection(WAKE, timeout=60)
    f = s.makefile("rb")
    fmt = {"rate": 16000, "width": 2, "channels": 1}
    enviar(s, "detect", {})
    enviar(s, "audio-start", fmt)
    # Medio segundo de silencio adelante y atras: el detector necesita
    # contexto, si la palabra arranca en el sample 0 se la pierde.
    silencio = b"\x00\x00" * 8000
    audio = silencio + audio + silencio
    paso = 2048
    for i in range(0, len(audio), paso):
        enviar(s, "audio-chunk", fmt, audio[i:i + paso])
    enviar(s, "audio-stop", {})
    s.settimeout(10)
    encontradas = []
    try:
        while True:
            msg = leer(f)
            if msg is None:
                break
            if msg[0] == "detection":
                encontradas.append(msg[1].get("name", "?"))
            elif msg[0] == "audio-stop":
                break
    except (socket.timeout, OSError):
        pass
    s.close()
    return encontradas


def main():
    print("  %-14s %-12s %s" % ("dicho", "esperado", "resultado"))
    print("  " + "-" * 52)
    for texto, esperada in PRUEBAS:
        audio, rate = hablar(texto)
        t0 = time.time()
        halladas = detectar(a_16k(audio, rate))
        ok = any(esperada in h for h in halladas)
        print("  %-14s %-12s %s" % (
            texto, esperada,
            "SI, la detecto" if ok else ("detecto otra: %s" % halladas if halladas else "no la detecto")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
