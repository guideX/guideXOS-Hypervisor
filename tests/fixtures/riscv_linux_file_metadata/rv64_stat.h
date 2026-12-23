#ifndef RISCV35_STAT_H
#define RISCV35_STAT_H
/* RV64 Linux asm-generic/stat.h, struct stat (LP64). */
struct rv64_stat {
    unsigned long dev, ino;
    unsigned int mode, nlink, uid, gid;
    unsigned long rdev, pad1;
    long size;
    int blksize, pad2;
    long blocks, atime;
    unsigned long atime_nsec;
    long mtime;
    unsigned long mtime_nsec;
    long ctime;
    unsigned long ctime_nsec;
    unsigned int unused4, unused5;
};
#define RV_OFF(field) __builtin_offsetof(struct rv64_stat, field)
_Static_assert(sizeof(unsigned long) == 8, "RV64 LP64 required");
_Static_assert(sizeof(struct rv64_stat) == 128, "stat size");
_Static_assert(RV_OFF(dev) == 0 && RV_OFF(ino) == 8 &&
    RV_OFF(mode) == 16 && RV_OFF(nlink) == 20 && RV_OFF(size) == 48 &&
    RV_OFF(blocks) == 64 && RV_OFF(ctime_nsec) == 112, "stat offsets");
#endif
