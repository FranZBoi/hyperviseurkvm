# Hyperviseur KVM et guest OS bare-metal

Un hyperviseur (VMM) écrit en C sur l'API **KVM** de Linux, qui fait tourner un petit **système d'exploitation
x86 32 bits** maison. Le VMM émule plusieurs périphériques (port série, disque IDE, carte graphique) et propose
des services **paravirtualisés** (disque, timer, clavier, moteur de sprites), avec un affichage SDL2.

## Points clés

- **VMM sur l'API KVM** (`/dev/kvm`) : création de la VM, allocation de la RAM, chargement du guest, exécution du
  vCPU et traitement des VM-exits.
- **Guest OS bare-metal** 32 bits : point d'entrée en assembleur, IDT, interruptions timer (IRQ 0) et clavier
  (IRQ 1), pilotes.
- **Périphériques émulés** en PMIO grâce à des **machines à états génériques** : port série COM1, disque IDE (LBA)
  et carte graphique (choix de la résolution, framebuffer MMIO 24 bpp accessible sans VM-exit).
- **Paravirtualisation par hypercalls** : lecture de secteurs disque, attente précise en microsecondes, moteur de
  256 sprites et clavier par mémoire partagée.
- **VMM multi-thread** : un thread pour le vCPU, un pour le timer et le thread principal pour l'affichage SDL2.

## Architecture

```mermaid
flowchart LR
    subgraph Guest["Guest OS (x86 32 bits)"]
        G1["Pilotes : série, disque,<br/>GPU, hypercalls"]
        G2["IDT + IRQ<br/>timer / clavier"]
    end
    subgraph VMM["VMM (Linux, C)"]
        V1["Thread vCPU<br/>KVM_RUN + VM-exits"]
        V2["Machines à états PMIO<br/>série, IDE, GPU"]
        V3["Hypercalls<br/>disque, timer, sprites"]
        V4["Thread timer<br/>IRQ 0 à 30 fps"]
        V5["Thread principal<br/>affichage SDL2 + clavier"]
    end
    G1 -- "I/O ports (VM-exit)" --> V1
    V1 --> V2
    V1 --> V3
    G1 -- "framebuffer MMIO<br/>(sans VM-exit)" --> V5
    V4 -- "IRQ 0" --> G2
    V5 -- "IRQ 1" --> G2
```

## Compilation et exécution

Il faut une machine **Linux x86-64 avec KVM** (`/dev/kvm`), ainsi que `gcc` avec le support 32 bits
(`gcc-multilib`), `nasm`, `libsdl2-dev` et `libsdl2-image-dev`.

```bash
make        # compile le guest, le VMM et les outils disque
make run    # lance la VM (16 Mo de RAM, disque IDE + disque paravirtualisé)
make clean
```

L'image disque `vmm/disk.img` est fournie avec les images de démo déjà insérées. Pour la recréer, utiliser
`make disk`, puis `make insert-images IMAGE_SPECS="fichier@offset ..."`.

**Contrôles** : `ESC` quitte la VM. Les autres touches sont transmises au guest par l'IRQ 1.

## Structure

| Dossier | Contenu |
|---|---|
| `vmm/` | Hyperviseur : `hypervisor.c` (VM, threads, hypercalls), handlers série, disque et graphique, wrapper SDL2 |
| `vmm/disk/` | Outils hôte pour créer l'image disque et y insérer des fichiers |
| `guest/` | Guest OS : démarrage, IDT, démos d'affichage |
| `guest/drivers/` | Pilotes du guest : port série, disque, GPU, hypercalls |
| `docs/` | Schéma de la machine à états de la carte graphique |

---

## Détails techniques

### Architecture du VMM

Le VMM initialise la VM KVM, alloue la RAM, charge le binaire du guest et configure les buffers partagés
(hypercalls, clavier, framebuffer). Il lance ensuite les threads vCPU et timer.

| Thread | Responsabilité | Fonction principale |
|--------|---------------|---------------------|
| **Main** | Affichage SDL2 | Détection clavier, rafraîchissement écran |
| **vCPU** | Exécution guest | Boucle `ioctl(KVM_RUN)`, gestion VM-exits |
| **Timer** | Interruptions | Injection IRQ 0 à 30 fps |

**Contrainte SDL2** : toutes les fonctions SDL2 doivent être appelées depuis le thread principal. C'est pourquoi le
vCPU s'exécute dans un thread secondaire et l'affichage reste dans le thread principal.

**Synchronisation** :
- une variable volatile `done` pour arrêter les threads de façon coordonnée ;
- de la mémoire partagée pour le framebuffer (MMIO), le buffer des hypercalls et le clavier ;
- un système de « pending sprites » : les sprites créés par hypercall sont mis en attente, puis le thread principal crée les textures SDL2.

Fichiers principaux :
- `hypervisor.c` : point d'entrée, création de la VM, gestion des threads, hypercalls ;
- `graphic_handler.c/h` : émulation de la carte graphique ;
- `serial_handler.c/h` : émulation du port série COM1 ;
- `disk_handler.c/h` : émulation du disque IDE ;
- `state_machine.h` : définition générique des machines à états ;
- `gfx.c/h` : wrapper SDL2 (fourni par le cours).

### Machines à états

Le VMM utilise une structure générique pour décrire les séquences d'I/O attendues. Chaque état précise :
- le type d'opération : `OP_WRITE` (stocker la valeur), `OP_WRITE_EQUAL` (vérifier la valeur), `OP_READ_INJECT` (injecter une valeur), `OP_EMUL_END` (fin) ;
- le port PMIO concerné ;
- la valeur attendue ou à injecter ;
- la taille (1, 2 ou 4 octets).

**Trois machines à états sont implémentées** :
1. **Port série COM1** (11 états) : séquence d'initialisation standard 8N1.
2. **Disque IDE** (11 états) : configuration LBA, lecture d'un secteur de 512 octets.
3. **Carte graphique** (6 états) : voir ci-dessous.

Le handler générique parcourt les états dans l'ordre et valide chaque I/O selon le type d'opération attendu.

### Carte graphique

#### Registres PMIO

| Registre | Port | Accès | Description |
|----------|------|-------|-------------|
| `GPU_CMD_REG` | 0xA | W | Commande (1 = init mode graphique) |
| `GPU_STATUS_REG` | 0xA | R | Statut (bit 0 = READY) |
| `GPU_DATA_REG` | 0xB | W | Données (width, height, refresh_rate) |

#### Framebuffer MMIO

- **Adresse physique** : 0xE0000000
- **Format** : 24 bits par pixel (RGB, 3 octets)
- **Accès** : MMIO sans VM-exit (lecture et écriture directes par le guest)
- **Ordre** : R, G, B (offset+0, offset+1, offset+2)

#### Résolutions supportées

640×400@60Hz, 640×480@60Hz, 800×600@60Hz, 800×600@75Hz,
1024×768@60Hz, 1024×768@75Hz, 1280×800@60Hz, 1600×1200@60Hz, 1920×1080@60Hz

#### Protocole d'initialisation

1. Le **guest** écrit `0x01` sur `GPU_CMD_REG` (port 0xA, 8 bits).
2. Le **guest** écrit `width` sur `GPU_DATA_REG` (port 0xB, **16 bits little-endian**).
3. Le **guest** écrit `height` sur `GPU_DATA_REG` (port 0xB, **16 bits little-endian**).
4. Le **guest** écrit `refresh_rate` sur `GPU_DATA_REG` (port 0xB, **16 bits little-endian**).
5. Le **guest** lit `GPU_STATUS_REG` (port 0xA, 8 bits) en boucle jusqu'à lire `0x01`.
6. Le **guest** peut alors écrire dans le framebuffer à l'adresse 0xE0000000.

Si le mode demandé n'est pas supporté, le VMM configure automatiquement 640×480@60Hz. Le bit READY (0x01) est
toujours renvoyé après l'étape 4.

```c
void init_gpu(uint16_t w, uint16_t h, uint16_t hz) {
    outb(GPU_CMD_REG, 0x01);     // Commande init
    outw(GPU_DATA_REG, w);       // Width (16-bit)
    outw(GPU_DATA_REG, h);       // Height (16-bit)
    outw(GPU_DATA_REG, hz);      // Refresh rate (16-bit)
    while (inb(GPU_STATUS_REG) != 0x01); // Attendre READY
}

void draw_pixel(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b) {
    volatile uint8_t *fb = (volatile uint8_t *)0xE0000000;
    uint32_t offset = (y * width + x) * 3;
    fb[offset + 0] = r;
    fb[offset + 1] = g;
    fb[offset + 2] = b;
}
```

#### Machine à états côté VMM

![Machine à états de la carte graphique](docs/schema_gpu.png)

- **State 0** : attente de la commande d'initialisation (0x01)
- **State 1** : réception de la largeur (16 bits)
- **State 2** : réception de la hauteur (16 bits)
- **State 3** : réception du taux de rafraîchissement (16 bits) et validation du mode
- **State 4** : injection du bit READY (0x01) à la lecture
- **State 5** : mode initialisé, affichage actif

Le framebuffer est accessible en MMIO **sans passer par la machine à états** (pas de VM-exit).

### Hypercalls

Les hypercalls permettent au guest de demander des services au VMM par un **buffer partagé de 4 Ko**, mappé en fin de RAM.

1. Le **guest** écrit les paramètres dans le buffer partagé.
2. Le **guest** déclenche l'hypercall : `outw(0x500, HC_ID)`.
3. Le **VMM** reçoit un VM-exit sur le port 0x500.
4. Le **VMM** lit les paramètres, exécute le service et écrit la valeur de retour dans les 8 derniers octets du buffer.
5. Le **guest** lit la valeur de retour.

| ID | Nom | Fonction |
|----|-----|----------|
| 2 | HC_READ_SECTOR_ID | Lire un secteur du disque paravirtualisé |
| 3 | HC_TIMER_ID | Attendre un nombre de microsecondes |
| 4 | HC_SPRITE_DEF_ID | Définir le contenu d'un sprite (pixels RGBA) |
| 5 | HC_SPRITE_VIS_ID | Afficher ou masquer un sprite |
| 6 | HC_SPRITE_POS_ID | Définir la position d'un sprite (x, y) |

### Périphériques paravirtualisés

- **Timer** : le guest peut attendre précisément (en microsecondes) sans émulation de PIT ou de HPET. Le VMM appelle `usleep()` avec la durée demandée.
- **Disque** : lecture de secteurs de 512 octets sur un second disque virtuel. Le guest donne le numéro de secteur et l'adresse du buffer de destination, et le VMM fait un `pread()` direct.
- **Moteur de sprites** : jusqu'à 256 sprites simultanés, avec trois opérations (définition des pixels RGBA, visibilité, position). Les sprites sont dessinés par-dessus le framebuffer à chaque rafraîchissement SDL2.
- **Clavier** : une mémoire partagée contient un compteur de séquence, incrémenté par le VMM à chaque touche, et le code de la touche SDL (32 bits). Le VMM publie la touche et injecte une IRQ 1. Le guest compare le compteur pour détecter les nouvelles touches.

### Limite connue : blocage à la fermeture avec ESC

Si la démo `demo_bouncing_images_4x()` est retirée du guest, la fenêtre s'affiche correctement, mais un appui sur
ESC ne ferme pas le VMM. Le message « ESC key pressed: Leaving VM... » s'affiche et la boucle principale se termine,
mais la fenêtre SDL2 reste ouverte. Les messages des interruptions n'apparaissent alors qu'une fois la démo fermée.

**Contournement** : garder au moins une animation avant `halt()` dans le guest.

---

## Auteurs

Projet du cours **Virtualisation avancée des systèmes**, HEPIA (HES-SO Genève), 2025.
Le cours fournissait le squelette de démarrage du guest et le wrapper SDL2.

| Auteur | Partie principale |
|---|---|
| **Benno Reinhard** | Cœur du VMM (création de la VM, threads, hypercalls), émulation du disque IDE, interruptions timer et clavier, outils disque |
| **Francesco Corvaglia** | Allocation mémoire et chargement du guest, port série COM1, carte graphique (framebuffer 24 bpp, résolutions multiples), disque paravirtualisé, moteur de sprites et démos d'affichage |
