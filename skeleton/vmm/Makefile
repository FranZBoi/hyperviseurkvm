# Nom du compilateur
CC = gcc

# Options de compilation
CFLAGS = -Wall -Wextra -O2

# Nom de l'exécutable
TARGET = hypervisor

# Fichiers sources et objets
SRC = hypervisor.c
OBJ = $(SRC:.c=.o)

# Règle par défaut
all: $(TARGET)

# Construction de l'exécutable
$(TARGET): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^

# Compilation des .c en .o
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Nettoyage des fichiers générés
clean:
	rm -f $(OBJ) $(TARGET)

.PHONY: all clean

