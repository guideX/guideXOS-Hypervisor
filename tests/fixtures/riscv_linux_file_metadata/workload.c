/* Freestanding RV64 Linux userspace. All results are checked before success. */
#include "rv64_stat.h"

#define F __attribute__((section(".text.riscv35"), noinline))
#define INLINE static __attribute__((always_inline)) inline
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
#define CWD (-100L)
#define RDWR 2
#define CREATE_EXCL 194
#define MODE 0600

INLINE long sc(long n, long x, long y, long z, long w, long v) {
    register long a0 __asm__("a0") = x;
    register long a1 __asm__("a1") = y;
    register long a2 __asm__("a2") = z;
    register long a3 __asm__("a3") = w;
    register long a4 __asm__("a4") = v;
    register long a7 __asm__("a7") = n;
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a3),
                     "r"(a4), "r"(a7) : "memory");
    return a0;
}
#define S(n,a,b,c,d,e) sc(n,(long)(a),(long)(b),(long)(c),(long)(d),(long)(e))
#define OPEN(p,f) S(56,CWD,p,f,MODE,0)
#define CLOSE(fd) S(57,fd,0,0,0,0)
#define FSTAT(fd,s) S(80,fd,s,0,0,0)
#define PSTAT(p,s) S(79,CWD,p,s,0,0)
#define RENAME(a,b) S(276,CWD,a,CWD,b,0)

static const char a[] = "/etc/riscv35-a";
static const char b[] = "/etc/riscv35-b";
static const char c[] = "/etc/riscv35-c";
static const char missing[] = "/etc/riscv35-missing";
static const char bad_parent[] = "/etc/riscv35-missing/child";
static const char initial[] = "01234567";
static const char final_data[] = "01XY4567TAIL";
static const char replaced_data[] = "OLD!";
static const char marker[] = "guideXOS RISCV-35: metadata and rename ready\n";
static long source_fd, replaced_fd;
static int ready[2], release_pipe[2];
static struct rv64_stat original, replaced;

F static int same_id(const struct rv64_stat *x, const struct rv64_stat *y) {
    return x->dev == y->dev && x->ino == y->ino;
}
F static int shape(const struct rv64_stat *s, long size, unsigned links) {
    return s->ino != 0 && s->mode == (0100000 | MODE) &&
        s->nlink == links && s->size == size;
}
F static int inspect(long fd, const char *path, long size,
                     const struct rv64_stat *identity) {
    struct rv64_stat x, y;
    CHECK(FSTAT(fd, &x) == 0);
    CHECK(PSTAT(path, &y) == 0);
    CHECK(shape(&x, size, 1) && shape(&y, size, 1));
    CHECK(same_id(&x, &y));
    if (identity) CHECK(same_id(&x, identity));
    return 0;
}
F static int contents(long fd, const char *expected, long len) {
    char buf[16];
    CHECK(len > 0 && len <= (long)sizeof(buf));
    CHECK(S(67,fd,buf,len,0,0) == len); /* pread64 leaves the offset unchanged */
    for (long i = 0; i < len; ++i) CHECK(buf[i] == expected[i]);
    return 0;
}
F int riscv35_prepare(void) {
    struct rv64_stat before, after;
    CHECK(S(173,0,0,0,0,0) == 0);
    source_fd = OPEN(a, CREATE_EXCL);
    CHECK(source_fd >= 0);
    CHECK(S(64,source_fd,initial,8,0,0) == 8);
    CHECK(inspect(source_fd, a, 8, 0) == 0);
    CHECK(FSTAT(source_fd, &before) == 0);
    CHECK(S(62,source_fd,2,0,0,0) == 2);
    CHECK(S(64,source_fd,"XY",2,0,0) == 2);
    CHECK(FSTAT(source_fd, &after) == 0);
    CHECK(shape(&after, 8, 1) && same_id(&before, &after));
    CHECK(S(62,source_fd,8,0,0,0) == 8);
    CHECK(S(64,source_fd,"TAIL",4,0,0) == 4);
    CHECK(inspect(source_fd, a, 12, &before) == 0);
    CHECK(FSTAT(source_fd, &original) == 0);
    CHECK(contents(source_fd, final_data, 12) == 0);

    replaced_fd = OPEN(c, CREATE_EXCL);
    CHECK(replaced_fd >= 0);
    CHECK(S(64,replaced_fd,replaced_data,4,0,0) == 4);
    CHECK(inspect(replaced_fd, c, 4, 0) == 0);
    CHECK(FSTAT(replaced_fd, &replaced) == 0);
    CHECK(!same_id(&original, &replaced));

    CHECK(RENAME(missing, b) == -2);
    CHECK(RENAME(a, bad_parent) == -2);
    long nr = S(276,CWD,a,CWD,c,1); /* RENAME_NOREPLACE */
    CHECK(nr == -17 || nr == -38 || nr == -95);
    CHECK(inspect(source_fd, a, 12, &original) == 0);
    CHECK(inspect(replaced_fd, c, 4, &replaced) == 0);
    CHECK(contents(source_fd, final_data, 12) == 0);
    CHECK(contents(replaced_fd, replaced_data, 4) == 0);
    CHECK(S(59,ready,0,0,0,0) == 0);
    CHECK(S(59,release_pipe,0,0,0,0) == 0);
    return 0;
}
F int riscv35_child(void) {
    char token = 0;
    CHECK(S(172,0,0,0,0,0) > 1 && S(173,0,0,0,0,0) == 1);
    CHECK(CLOSE(ready[0]) == 0 && CLOSE(release_pipe[1]) == 0);
    CHECK(CLOSE(source_fd) == 0 && CLOSE(replaced_fd) == 0);
    long fd = OPEN(a, RDWR);
    CHECK(fd >= 0);
    CHECK(inspect(fd, a, 12, &original) == 0);
    CHECK(contents(fd, final_data, 12) == 0);
    CHECK(S(64,ready[1],"R",1,0,0) == 1);
    CHECK(CLOSE(ready[1]) == 0);
    CHECK(S(63,release_pipe[0],&token,1,0,0) == 1 && token == 'G');
    CHECK(CLOSE(release_pipe[0]) == 0);
    CHECK(OPEN(a, RDWR) == -2 && OPEN(b, RDWR) == -2);
    long renamed = OPEN(c, RDWR);
    CHECK(renamed >= 0);
    CHECK(inspect(renamed, c, 12, &original) == 0);
    CHECK(contents(renamed, final_data, 12) == 0);
    CHECK(contents(fd, final_data, 12) == 0);
    CHECK(CLOSE(renamed) == 0 && CLOSE(fd) == 0);
    return 0;
}
F int riscv35_rename(void) {
    char token = 0;
    CHECK(CLOSE(ready[1]) == 0 && CLOSE(release_pipe[0]) == 0);
    CHECK(S(63,ready[0],&token,1,0,0) == 1 && token == 'R');
    CHECK(CLOSE(ready[0]) == 0);
    CHECK(RENAME(a, b) == 0);
    CHECK(OPEN(a, RDWR) == -2);
    CHECK(inspect(source_fd, b, 12, &original) == 0);
    long fd = OPEN(b, RDWR);
    CHECK(fd >= 0 && contents(fd, final_data, 12) == 0);
    CHECK(CLOSE(fd) == 0);
    CHECK(contents(source_fd, final_data, 12) == 0);
    CHECK(RENAME(b, c) == 0);
    CHECK(OPEN(b, RDWR) == -2);
    CHECK(inspect(source_fd, c, 12, &original) == 0);
    struct rv64_stat removed;
    CHECK(FSTAT(replaced_fd, &removed) == 0);
    CHECK(same_id(&removed, &replaced) && shape(&removed, 4, 0));
    CHECK(contents(replaced_fd, replaced_data, 4) == 0);
    CHECK(CLOSE(replaced_fd) == 0);
    CHECK(contents(source_fd, final_data, 12) == 0);
    CHECK(S(64,release_pipe[1],"G",1,0,0) == 1);
    CHECK(CLOSE(release_pipe[1]) == 0);
    return 0;
}
F int riscv35_finish(long uart) {
    CHECK(contents(source_fd, final_data, 12) == 0);
    CHECK(CLOSE(source_fd) == 0);
    CHECK(S(35,CWD,c,0,0,0) == 0);
    CHECK(OPEN(c, RDWR) == -2);
    CHECK(S(64,uart,marker,sizeof(marker)-1,0,0) == sizeof(marker)-1);
    return 0;
}
