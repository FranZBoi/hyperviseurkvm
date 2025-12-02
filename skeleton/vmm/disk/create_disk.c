#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

int main(int argc, char *argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <filename> <size_in_bytes>\n", argv[0]);
        return 1;
    }

    char *filename = argv[1];
    long size = atol(argv[2]);
    if (size <= 0) {
        fprintf(stderr, "Invalid size\n");
        return 1;
    }

    FILE *f = fopen(filename, "wb");
    if (!f) {
        perror("fopen");
        return 1;
    }

    // On se déplace à la fin et on écrit un octet nul pour 'étendre' le fichier
    if (fseek(f, size - 1, SEEK_SET) != 0) {
        perror("fseek");
        fclose(f);
        return 1;
    }

    fputc(0, f);
    fclose(f);
    return 0;
}
