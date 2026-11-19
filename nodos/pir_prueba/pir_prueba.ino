// Banco de prueba para sensores PIR (HC-SR501, AM312 y parecidos) en un Arduino Uno.
//
// Conexion de cada sensor:  VCC -> 5V   GND -> GND   OUT -> uno de los pines de PINES[]
// Monitor serie a 115200: cada flanco sale con la hora desde el arranque, cuanto duro
// el pulso en alto y cuanto paso desde el pulso anterior. El LED 13 se prende mientras
// cualquier sensor este activo.
//
// Deja en PINES[] solo los pines que tengan un sensor conectado: un pin al aire flota
// y dispara detecciones fantasma.

const uint8_t PINES[] = {2};
const uint8_t N = sizeof(PINES) / sizeof(PINES[0]);
const uint8_t LED = LED_BUILTIN;

bool estado[N];
unsigned long subida[N];      // millis() del ultimo flanco de subida
unsigned long bajada[N];      // millis() del ultimo flanco de bajada
unsigned long pulsos[N];

void hora(unsigned long ms) {
  char buf[16];
  snprintf(buf, sizeof(buf), "[%4lu.%03lu] ", ms / 1000, ms % 1000);
  Serial.print(buf);
}

void setup() {
  Serial.begin(115200);
  pinMode(LED, OUTPUT);
  for (uint8_t i = 0; i < N; i++) {
    pinMode(PINES[i], INPUT);
    estado[i] = digitalRead(PINES[i]);
    subida[i] = bajada[i] = 0;
    pulsos[i] = 0;
  }
  Serial.println(F("\nPrueba de PIR. El HC-SR501 tarda ~30-60 s en estabilizarse;"));
  Serial.println(F("lo que salga antes de eso no cuenta."));
  for (uint8_t i = 0; i < N; i++) {
    Serial.print(F("  PIR en D"));
    Serial.print(PINES[i]);
    Serial.println(estado[i] ? F(": ALTO al arrancar") : F(": bajo"));
  }
}

void loop() {
  unsigned long ahora = millis();
  bool alguno = false;

  for (uint8_t i = 0; i < N; i++) {
    bool v = digitalRead(PINES[i]);
    if (v != estado[i]) {
      estado[i] = v;
      hora(ahora);
      Serial.print(F("D"));
      Serial.print(PINES[i]);
      if (v) {
        pulsos[i]++;
        Serial.print(F(" MOVIMIENTO  #"));
        Serial.print(pulsos[i]);
        if (bajada[i]) {
          Serial.print(F("  (en reposo "));
          Serial.print((ahora - bajada[i]) / 1000.0, 1);
          Serial.print(F(" s)"));
        }
        subida[i] = ahora;
      } else {
        Serial.print(F(" reposo      pulso de "));
        Serial.print((ahora - subida[i]) / 1000.0, 1);
        Serial.print(F(" s"));
        bajada[i] = ahora;
      }
      Serial.println();
    }
    alguno |= v;
  }

  digitalWrite(LED, alguno);
}
