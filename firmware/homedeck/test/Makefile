# Pruebas de host del HomeDeck: ha_service.c y ha_texto.c compilados con el
# gcc de la máquina, sin placa ni ESP-IDF. Ver README.md.
#
#     make -C firmware/homedeck/test
#
# Sale con != 0 si falla un caso.

MAIN := ../main
B    := build

# cJSON: el de ESP-IDF si está a mano (IDF_PATH, o export.sh ya corrido), y si
# no el del sistema (apt install libcjson-dev, que es lo que usa el CI).
# Sin IDF_PATH, prueba la instalacion de siempre del notebook (~/esp/v5.3.2).
IDF_PATH  ?= $(HOME)/esp/v5.3.2/esp-idf
CJSON_DIR ?= $(IDF_PATH)/components/json/cJSON
ifneq ($(wildcard $(CJSON_DIR)/cJSON.c),)
  CJSON_CFLAGS := -I$(CJSON_DIR)
  CJSON_SRC    := $(CJSON_DIR)/cJSON.c
  CJSON_LIBS   :=
else
  CJSON_CFLAGS ?= -I/usr/include/cjson
  CJSON_SRC    :=
  CJSON_LIBS   ?= -lcjson
endif

CFLAGS ?= -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-parameter -Werror
INC    := -Ifalsos -I$(MAIN) $(CJSON_CFLAGS)

.PHONY: all clean
all: $(B)/prueba
	$(B)/prueba

# ha_service.c se copia a build/ en vez de compilarse en su lugar: incluye
# secrets.h con __has_include, y un include entre comillas busca primero en la
# carpeta del propio .c. Compilado en main/ agarraría el secrets.h real (el de
# las claves) en el notebook, y no el del CI. Copiado, encuentra el vacío de
# build/, que es lo mismo que un clon sin claves: la prueba da igual en todos
# lados.
#
# -Dtime=fake_time solo para ha_service.c: así prueba.c maneja la hora "real"
# (la del retenido de labo/nodo/pc/apagado) sin tocar el reloj del sistema.
$(B)/prueba: prueba.c $(MAIN)/ha_service.c $(MAIN)/ha_texto.c $(wildcard $(MAIN)/*.h falsos/*.h falsos/*/*.h) Makefile
	@mkdir -p $(B)
	cp $(MAIN)/ha_service.c $(B)/ha_service.c
	: > $(B)/secrets.h
	$(CC) $(CFLAGS) $(INC) -Dtime=fake_time -c $(B)/ha_service.c -o $(B)/ha_service.o
	$(CC) $(CFLAGS) $(INC) -c $(MAIN)/ha_texto.c -o $(B)/ha_texto.o
	$(CC) $(CFLAGS) $(INC) -c prueba.c -o $(B)/prueba.o
	$(CC) $(CFLAGS) $(CJSON_CFLAGS) -w $(B)/ha_service.o $(B)/ha_texto.o $(B)/prueba.o $(CJSON_SRC) -o $@ $(CJSON_LIBS) -lm

clean:
	rm -rf $(B)
