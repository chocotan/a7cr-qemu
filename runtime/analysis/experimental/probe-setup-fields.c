/* Probe the original Backup fields that decide "first setup completed".
 * Read-only: prints the real datasize and up to eight bytes per id so the
 * seeding profile can be pinned to A7CR's own layout instead of A7M4's. */
#include <stdio.h>
#include <string.h>
extern int Backup_get_datasize(unsigned int);
extern int Backup_nread(unsigned int, void *, int);

static const unsigned ids[] = {
    0x02cf0014, 0x02cf0015, 0x02cf0016, 0x02cf0017,
    0x01070140, 0x01070141, 0x0107013f,
    0x02cf1701, 0x02cf1700, 0x02cf1702, 0x02cf1703,
    0x03085968, 0x03085960,
};

static int probe(void)
{
    for (unsigned i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        unsigned char raw[8];
        memset(raw, 0, sizeof raw);
        int size = Backup_get_datasize(ids[i]);
        int read = 0;
        if (size > 0) {
            int want = size < (int)sizeof raw ? size : (int)sizeof raw;
            read = Backup_nread(ids[i], raw, want);
        }
        printf("SETUP_FIELD id=%#x size=%d read=%d bytes=%02x%02x%02x%02x%02x%02x%02x%02x\n",
               ids[i], size, read, raw[0], raw[1], raw[2], raw[3],
               raw[4], raw[5], raw[6], raw[7]);
    }
    return 0;
}

extern int __libc_start_main(int (*)(int, char **), int, char **,
                             void (*)(void), void (*)(void), void (*)(void), void *);
__asm__(".global _start\n.type _start, %function\n_start:\nmov x0, sp\nbl entry\nbrk #0\n");
__attribute__((noreturn)) void entry(unsigned long *stack)
{
    __libc_start_main((int (*)(int, char **))(void *)probe, (int)stack[0],
                      (char **)(stack + 1), 0, 0, 0, stack);
    __builtin_trap();
}
