/* Compile against the pinned Linux include/uapi directory for RV64. */
#include <asm-generic/stat.h>
#define __ARCH_WANT_NEW_STAT 1
#include <asm-generic/unistd.h>
#include "rv64_stat.h"
#define MATCH(a,b) _Static_assert(__builtin_offsetof(struct rv64_stat,a) == \
                                  __builtin_offsetof(struct stat,b), "offset " #a)
_Static_assert(sizeof(struct stat) == sizeof(struct rv64_stat), "stat size");
MATCH(dev,st_dev); MATCH(ino,st_ino); MATCH(mode,st_mode); MATCH(nlink,st_nlink);
MATCH(uid,st_uid); MATCH(gid,st_gid); MATCH(rdev,st_rdev); MATCH(size,st_size);
MATCH(blksize,st_blksize); MATCH(blocks,st_blocks); MATCH(atime,st_atime);
MATCH(atime_nsec,st_atime_nsec); MATCH(mtime,st_mtime); MATCH(mtime_nsec,st_mtime_nsec);
MATCH(ctime,st_ctime); MATCH(ctime_nsec,st_ctime_nsec);
_Static_assert(__NR_openat == 56 && __NR_close == 57 && __NR_pipe2 == 59 &&
    __NR_read == 63 && __NR_write == 64 && __NR_pread64 == 67 &&
    __NR_newfstatat == 79 && __NR_fstat == 80 &&
    __NR_renameat2 == 276 && __NR_unlinkat == 35 && __NR_lseek == 62,
    "RV64 syscall numbers");
