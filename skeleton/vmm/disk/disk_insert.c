#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>

static int64_t file_size(FILE *f) {
    if (fseek(f, 0, SEEK_END) != 0) return -1;
    long s = ftell(f);
    if (s < 0) return -1;
    if (fseek(f, 0, SEEK_SET) != 0) return -1;
    return (int64_t)s;
}

int main(int argc, char *argv[]) {
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <disk.img> <payload.bin> <offset_bytes>\n", argv[0]);
        fprintf(stderr, "Example: %s disk.img img.raw 1048576\n", argv[0]);
        fprintf(stderr, "Example: %s disk.img img.raw 0x200 (hex ok)\n", argv[0]);
        return 1;
    }

    const char *disk_path = argv[1];
    const char *payload_path = argv[2];

    errno = 0;
    uint64_t offset = strtoull(argv[3], NULL, 0);
    if (errno != 0) {
        fprintf(stderr, "Invalid offset: %s (%s)\n", argv[3], strerror(errno));
        return 1;
    }

    FILE *disk = fopen(disk_path, "r+b");  
    if (!disk) {
        perror("fopen(disk)");
        return 1;
    }

    FILE *payload = fopen(payload_path, "rb");
    if (!payload) {
        perror("fopen(payload)");
        fclose(disk);
        return 1;
    }

    int64_t disk_sz = file_size(disk);
    int64_t payload_sz = file_size(payload);
    if (disk_sz < 0 || payload_sz < 0) {
        perror("file_size");
        fclose(payload);
        fclose(disk);
        return 1;
    }

    if (offset > (uint64_t)disk_sz) {
        fprintf(stderr, "Error: offset (%llu) is beyond disk size (%lld)\n",
                (unsigned long long)offset, (long long)disk_sz);
        fclose(payload);
        fclose(disk);
        return 1;
    }

    if ((uint64_t)payload_sz > (uint64_t)disk_sz - offset) {
        fprintf(stderr, "Error: payload (%lld bytes) doesn't fit at offset %llu (disk size %lld)\n",
                (long long)payload_sz, (unsigned long long)offset, (long long)disk_sz);
        fclose(payload);
        fclose(disk);
        return 1;
    }

    if (fseek(disk, (long)offset, SEEK_SET) != 0) {
        perror("fseek(disk)");
        fclose(payload);
        fclose(disk);
        return 1;
    }

    unsigned char buf[64 * 1024];
    while (1) {
        size_t r = fread(buf, 1, sizeof(buf), payload);
        if (r > 0) {
            size_t w = fwrite(buf, 1, r, disk);
            if (w != r) {
                perror("fwrite(disk)");
                fclose(payload);
                fclose(disk);
                return 1;
            }
        }
        if (r < sizeof(buf)) {
            if (ferror(payload)) {
                perror("fread(payload)");
                fclose(payload);
                fclose(disk);
                return 1;
            }
            break; 
        }
    }

    fclose(payload);
    fclose(disk);
    return 0;
}
