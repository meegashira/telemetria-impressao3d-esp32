# Simulador do processamento de borda (roda no PC).
# Compila os MESMOS arquivos de src/core/ usados no firmware.
#   make          compila ./simulador
#   make teste    roda o simulador sobre dados sintéticos e confere o resultado

CORE := ../../src/core
SRCS := simulador.cpp $(CORE)/deadband.cpp $(CORE)/swinging_door.cpp \
        $(CORE)/edge_modes.cpp $(CORE)/payload.cpp
CXXFLAGS := -std=gnu++17 -O2 -Wall -Wextra -I../../src

simulador: $(SRCS) $(wildcard $(CORE)/*.h)
	$(CXX) $(CXXFLAGS) -o $@ $(SRCS)

teste: simulador
	./teste.sh

clean:
	rm -f simulador

.PHONY: teste clean
