# README - Hyperviseur KVM

## État de l'hyperviseur et du Guest OS

### Fonctionnalités implémentées

Toutes les fonctionnalités demandées dans les 5 laboratoires on été implémentées

### Bugs connus

#### Blocage à la fermeture avec ESC (guest minimal)

**Symptômes** :
- Quand la ligne `demo_bouncing_images_4x();` du guest est commentée
- La fenêtre SDL2 s'ouvre et affiche correctement le contenu
- En pressant ESC, le message "ESC key pressed: Leaving VM..." s'affiche dans le terminal
- Le programme n'est plus dans la boucle principale
- Mais la fenêtre ne se ferme jamais et le VMM reste bloqué quelque part
- Les print d'interruptions ne s'affichent d'ailleurs qu'une fois la demo_bouncing_images_4x fermée

**Comment reproduire** :

```c
void guest_main() {
    idt_init();
    sti();
    init_serial();
    print("Demarrage Guest Paravirtualise\n");

    gpu_init_mode(1920, 1080, 60);

    draw_image_paravirt(IMAGE_SIZE_X, IMAGE_SIZE_Y);

    // Ligne à commenter pour reproduire le bug :
    //demo_bouncing_images_4x();

    halt();
}
```

**Workaround** : Inclure au moins une animation avant `halt()` dans le guest.

---

## Description de la carte graphique (guest)

### Registres PMIO

| Registre | Port | Accès | Description |
|----------|------|-------|-------------|
| `GPU_CMD_REG` | 0xA | W | Commande (1 = init mode graphique) |
| `GPU_STATUS_REG` | 0xA | R | Statut (bit 0 = READY) |
| `GPU_DATA_REG` | 0xB | W | Données (width, height, refresh_rate) |

### Framebuffer MMIO

- **Adresse physique** : 0xE0000000
- **Format** : 24 bits par pixel (RGB, 3 bytes)
- **Accès** : MMIO sans VM-exit (lecture/écriture directe par le guest)
- **Ordre** : R, G, B (offset+0, offset+1, offset+2)

### Résolutions supportées

640×400@60Hz, 640×480@60Hz, 800×600@60Hz, 800×600@75Hz,
1024×768@60Hz, 1024×768@75Hz, 1280×800@60Hz, 1600×1200@60Hz, 1920×1080@60Hz


### Protocole d'initialisation

**Séquence complète** :

1. **Guest** écrit `0x01` sur `GPU_CMD_REG` (port 0xA, 8-bit)
2. **Guest** écrit `width` sur `GPU_DATA_REG` (port 0xB, **16-bit little-endian**)
3. **Guest** écrit `height` sur `GPU_DATA_REG` (port 0xB, **16-bit little-endian**)
4. **Guest** écrit `refresh_rate` sur `GPU_DATA_REG` (port 0xB, **16-bit little-endian**)
5. **Guest** lit `GPU_STATUS_REG` (port 0xA, 8-bit) en boucle jusqu'à lire `0x01`
6. **Guest** peut maintenant écrire dans le framebuffer @ 0xE0000000

**Validation** :
- Si le mode n'est pas supporté, le VMM configure automatiquement 640×480@60Hz
- Le bit READY (0x01) est toujours retourné après l'étape 4
---

**Exemple d'initialisation** :
```c
void init_gpu(uint16_t w, uint16_t h, uint16_t hz) {
    outb(GPU_CMD_REG, 0x01);     // Commande init
    outw(GPU_DATA_REG, w);       // Width (16-bit)
    outw(GPU_DATA_REG, h);       // Height (16-bit)
    outw(GPU_DATA_REG, hz);      // Refresh rate (16-bit)
    while (inb(GPU_STATUS_REG) != 0x01); // Attendre READY
}
```

**Dessin dans le framebuffer** :
```c
void draw_pixel(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
    volatile uint8_t *fb = (volatile uint8_t *)0xE0000000;
    uint32_t offset = (y * width + x) * 3;
    fb[offset + 0] = r;
    fb[offset + 1] = g;
    fb[offset + 2] = b;
}
```

## Schéma de la machine d'état de la carte graphique (VMM)

![schema](schema.png)

- **State 0** : Attente commande d'initialisation (0x01)
- **State 1** : Réception largeur (16-bit)
- **State 2** : Réception hauteur (16-bit)
- **State 3** : Réception taux de rafraîchissement (16-bit) + validation du mode
- **State 4** : Injection du bit READY (0x01) lors de la lecture
- **State 5** : Mode initialisé, affichage actif

**Ports** :
- `GRAPHIC_CMD_REG` = 0xA (write)
- `GRAPHIC_STATUS_REG` = 0xA (read)
- `GRAPHIC_DATA_BASE_REG` = 0xB (write)

**Note** : Le framebuffer est accessible en MMIO **sans passer par la machine à états** (pas de VM-exit).

---
## Architecture du VMM

### Synchronisation vCPU et affichage

Le VMM utilise **3 threads** pour gérer la VM :

| Thread | Responsabilité | Fonction principale |
|--------|---------------|---------------------|
| **Main** | Affichage SDL2 | Détection clavier, rafraîchissement écran |
| **vCPU** | Exécution guest | Boucle `ioctl(KVM_RUN)`, gestion VM-exits |
| **Timer** | Interruptions | Injection IRQ 0 à 30 fps |

**Contrainte SDL2** : Toutes les fonctions SDL2 doivent être appelées depuis le thread principal. C'est pourquoi le vCPU s'exécute dans un thread secondaire et que l'affichage reste dans le thread main.

**Mécanisme de synchronisation** :
- Variable volatile `done` pour l'arrêt coordonné des threads
- Mémoire partagée pour : framebuffer (MMIO), buffer hypercalls, clavier
- Système de "pending sprites" : les sprites créés par hypercall sont mis en attente puis les textures SDL2 sont créées dans le thread main

### Structure générale

Fichiers principaux :
- `hypervisor.c` : Point d'entrée, création VM, gestion threads, hypercalls
- `graphic_handler.c/h` : Émulation carte graphique
- `serial_handler.c/h` : Émulation port série COM1
- `state_machine.h` : Définition générique machine à états
- `gfx.c/h` : Wrapper SDL2 (fourni)

Le VMM initialise la VM KVM, alloue la RAM, charge le binaire guest, configure les buffers partagés (hypercalls, clavier, framebuffer), puis lance les threads vCPU et timer. Le thread principal gère la boucle d'affichage SDL2.

---

## Machines d'états

Le VMM utilise une structure générique pour définir des séquences d'I/O attendues. Chaque état spécifie :
- Type d'opération : `OP_WRITE` (stocker valeur), `OP_WRITE_EQUAL` (vérifier valeur), `OP_READ_INJECT` (injecter valeur), `OP_EMUL_END` (fin)
- Port PMIO concerné
- Valeur attendue/à injecter
- Taille (1, 2 ou 4 bytes)

**Trois machines d'états sont implémentées** :
1. **Port série COM1** (11 états) : séquence d'initialisation standard 8N1
2. **Disque IDE** (11 états) : configuration LBA, lecture secteur 512 bytes
3. **Carte graphique** (6 états) : voir schéma ci-dessus

Le handler générique parcourt les états séquentiellement et valide chaque I/O selon le type d'opération attendu.

---

## Hypercalls

Les hypercalls permettent au guest de demander des services au VMM via un **buffer partagé de 4KB** mappé en fin de RAM.

### Flux d'exécution

1. **Guest** écrit les paramètres dans le buffer partagé
2. **Guest** déclenche l'hypercall : `outw(0x500, HC_ID)`
3. **VMM** reçoit un VM-exit sur le port 0x500
4. **VMM** lit les paramètres, exécute le service, écrit le retour dans le buffer (8 derniers bytes)
5. **Guest** lit la valeur de retour

### Hypercalls implémentés

| ID | Nom | Fonction |
|----|-----|----------|
| 2 | HC_READ_SECTOR_ID | Lire un secteur du disque paravirtualisé |
| 3 | HC_TIMER_ID | Attendre un nombre de microsecondes |
| 4 | HC_SPRITE_DEF_ID | Définir contenu d'un sprite (pixels RGBA) |
| 5 | HC_SPRITE_VIS_ID | Contrôler visibilité d'un sprite |
| 6 | HC_SPRITE_POS_ID | Définir position d'un sprite (x, y) |

---

## Périphériques paravirtualisés

### Timer
Permet au guest d'attendre précisément (en microsecondes) sans émuler de PIT/HPET. Le VMM appelle `usleep()` avec la durée spécifiée.

### Disque paravirtualisé
Lecture de secteurs (512 bytes) depuis un second disque virtuel. Le guest spécifie le numéro de secteur et l'adresse du buffer destination. Le VMM effectue un `pread()` direct.

### Moteur de sprites
Gère jusqu'à 256 sprites simultanés avec trois opérations :
- **Définition** : le guest fournit largeur, hauteur et pixels RGBA
- **Visibilité** : afficher/masquer un sprite
- **Position** : déplacer un sprite (coordonnées x, y)

Les sprites sont composés par-dessus le framebuffer lors du rafraîchissement SDL2.

### Clavier paravirtualisé
Communication via mémoire partagée contenant :
- Compteur de séquence (incrémenté par le VMM à chaque touche)
- Code de touche SDL (32-bit)

Le VMM publie les touches et injecte une IRQ 1. Le guest compare le compteur pour détecter les nouvelles touches.

---

## Compilation et exécution

```bash
# Compilation complète
make

# Exécution (16 MB RAM, disque IDE + disque PV)
make run

# Nettoyage
make clean
```

### Contrôles
- **ESC** : Quitter la VM
- **Touches clavier** : Détectées et transmises au guest via IRQ 1

---

## Auteurs

Benno Reinhard

Francesco Corvaglia

Projet réalisé dans le cadre du cours **Virtualisation Avancée des Systèmes**