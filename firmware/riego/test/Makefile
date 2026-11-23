# Pruebas de host del riego: riego_logica.cpp con el g++ de la maquina, sin
# placa ni PlatformIO. Ver prueba.cpp.
#
#     make -C firmware/riego/test
#
# Sale con != 0 si falla un caso.
SRC := ../src
B   := build
CXXFLAGS ?= -std=c++17 -O1 -g -Wall -Wextra -Werror

.PHONY: all clean
all: $(B)/prueba
	$(B)/prueba

$(B)/prueba: prueba.cpp $(SRC)/riego_logica.cpp $(SRC)/riego_logica.h
	@mkdir -p $(B)
	$(CXX) $(CXXFLAGS) -I$(SRC) -o $@ prueba.cpp $(SRC)/riego_logica.cpp

clean:
	rm -rf $(B)
