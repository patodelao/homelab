#!/bin/bash
# instalar.sh - levanta el asistente de voz local (sin nube, sin mensualidades).
#
# Dos contenedores que hablan el protocolo Wyoming; Home Assistant los descubre
# como un "oido" (stt.faster_whisper) y una "voz" (tts.piper), y con eso arma el
# asistente Assist. Todo corre en el Mac mini: la voz nunca sale de la casa.
#
# Los modelos se bajan solos la primera vez a ~/homelab/voz (unos 600 MB).
set -eu
VOZ=/home/macmini/homelab/voz
mkdir -p "$VOZ/whisper" "$VOZ/piper"

# Oido. Notas de ajuste, medidas en este Mac (i5-4278U, 4 hilos, sin GPU):
#   --compute-type int8  la CPU no hace float16; en int8 va 2-3 veces mas rapido
#   --model base --beam-size 5  ~1,3 s por orden  <- lo que usamos
#   --model small --beam-size 1 ~3,7 s por orden, entiende mejor
docker run -d --name whisper --restart unless-stopped \
  -p 10300:10300 -v "$VOZ/whisper":/data \
  rhasspy/wyoming-whisper --model base --language es --beam-size 5 \
  --compute-type int8 --cpu-threads 4

# Voz. Sintetiza 2 s de audio en 0,2 s, no hace falta ajustar nada.
docker run -d --name piper --restart unless-stopped \
  -p 10200:10200 -v "$VOZ/piper":/data \
  rhasspy/wyoming-piper --voice es_ES-davefx-medium

echo "Listo. En HA: Ajustes -> Dispositivos -> Anadir integracion -> Wyoming"
echo "  127.0.0.1:10300 (oido)  y  127.0.0.1:10200 (voz)"
echo "Despues, Ajustes -> Voz: crear el asistente en espanol con esas dos piezas."
