/*
 * ha_texto.c — Ver ha_texto.h.
 */
#include "ha_texto.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Las de HA (las de weather.*), cada una en la palabra que se diría al mirar
 * por la ventana. "partlycloudy" queda en "Nuboso" y no en "Nubosidad
 * parcial": en el aviso va pegada a la temperatura y tiene que ser corta. */
static const struct { const char *ha, *es; } CONDICIONES[] = {
    { "sunny",           "Soleado"   },
    { "clear-night",     "Despejado" },
    { "partlycloudy",    "Nuboso"    },
    { "cloudy",          "Nublado"   },
    { "fog",             "Neblina"   },
    { "rainy",           "Lluvia"    },
    { "pouring",         "Aguacero"  },
    { "snowy",           "Nieve"     },
    { "snowy-rainy",     "Aguanieve" },
    { "hail",            "Granizo"   },
    { "lightning",       "Tormenta"  },
    { "lightning-rainy", "Tormenta"  },
    { "windy",           "Viento"    },
    { "windy-variant",   "Viento"    },
    { "exceptional",     "Extremo"   },
};

const char *ha_texto_condicion(const char *cond)
{
    if (!cond) return NULL;
    for (size_t i = 0; i < sizeof(CONDICIONES) / sizeof(CONDICIONES[0]); i++) {
        if (strcmp(cond, CONDICIONES[i].ha) == 0) return CONDICIONES[i].es;
    }
    return NULL;
}

void ha_texto_buenos_dias(char *out, size_t n, const ha_clima_t *c)
{
    if (!out || !n) return;
    out[0] = '\0';
    if (!c) return;

    /* Se arma por partes con un largo que se va corriendo: cada snprintf
     * recorta solo, y si no entra se pierde la cola, nunca el comienzo. */
    size_t p = 0;
    const char *cond = ha_texto_condicion(c->cond);
    /* (int)lroundf y no "%.0f": así un -0,3 sale "0°" y no "-0°". */
    int t = (int)lroundf(c->t);
    if (cond) p += snprintf(out + p, n - p, "%s, %d°", cond, t);
    else      p += snprintf(out + p, n - p, "%d°", t);
    if (p < n && c->max != HA_CLIMA_NS) p += snprintf(out + p, n - p, ". Máx %d°", c->max);
    if (p < n && c->lluvia[0])          p += snprintf(out + p, n - p, ". Lluvia %s", c->lluvia);
}

void ha_texto_duracion(char *out, size_t n, int min)
{
    if (!out || !n) return;
    if (min < 0) min = 0;
    /* "2 h 05" y no "2 h 5": se lee como una hora del reloj. */
    if (min < 60)           snprintf(out, n, "%d min", min);
    else if (min % 60 == 0) snprintf(out, n, "%d h", min / 60);
    else                    snprintf(out, n, "%d h %02d", min / 60, min % 60);
}

void ha_texto_juego(char *out, size_t n, int hoy_min, int semana_min)
{
    if (!out || !n) return;
    char hoy[16], sem[16];
    ha_texto_duracion(hoy, sizeof(hoy), hoy_min);
    if (semana_min < 0) semana_min = 0;
    /* La semana redondeada a horas: el detalle es de hoy; de la semana importa
     * el orden de magnitud. */
    if (semana_min < 60) snprintf(sem, sizeof(sem), "%d min", semana_min);
    else                 snprintf(sem, sizeof(sem), "%d h", (semana_min + 30) / 60);
    snprintf(out, n, "Hoy %s \xE2\x80\xA2 sem. %s", hoy, sem);
}
