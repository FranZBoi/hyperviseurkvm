#ifndef SERIAL_H
#define SERIAL_H

#include "../pmio.h"

#define PORT 0x3F8  // Adresse I/O de COM1

// Initialise le port série COM1
// Retourne 0 si succès, 1 si erreur (test en loopback échoué)
int init_serial(void);

// Vérifie si un octet a été reçu sur le port série
int serial_received(void);

// Lit un octet reçu sur le port série (bloquant)
char read_serial(void);

// Vérifie si le buffer d'émission est vide (prêt à envoyer)
int is_transmit_empty(void);

// Envoie un octet sur le port série (bloquant si buffer plein)
void write_serial(char a);

void print(char* string);

#endif /* SERIAL_H */
