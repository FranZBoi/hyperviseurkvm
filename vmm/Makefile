# Compilateur
CC = gcc

# Options de compilation
CFLAGS = -Wall -Wextra -O2

# Nom de l'exécutable
TARGET = hypervisor

# Fichiers sources et objets
SRC = hypervisor.c serial_handler.c gfx.c graphic_handler.c disk_handler.c
OBJ = $(SRC:.c=.o)

# Règle par défaut
all: $(TARGET)

# Construction de l'exécutable
$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^ -lSDL2 -lSDL2_image

# Compilation des .c en .o
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@ 

# Nettoyage
clean:
	rm -f $(OBJ) $(TARGET)

# Pour éviter les conflits avec des fichiers du même nom
.PHONY: all clean