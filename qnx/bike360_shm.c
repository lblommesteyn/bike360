#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "bike360_shm.h"
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

double b360_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

b360_shared *b360_shm_open(int create) {
    int fd = shm_open(B360_SHM_NAME, create ? (O_RDWR | O_CREAT) : O_RDWR, 0600);
    if (fd < 0) return NULL;
    if (create) {
        struct stat st;
        if (fstat(fd, &st) == 0 && (size_t)st.st_size != sizeof(b360_shared)) {
            if (st.st_size != 0) { /* stale layout from an older build */
                close(fd);
                shm_unlink(B360_SHM_NAME);
                fd = shm_open(B360_SHM_NAME, O_RDWR | O_CREAT, 0600);
                if (fd < 0) return NULL;
            }
            if (ftruncate(fd, sizeof(b360_shared))) { close(fd); return NULL; }
        }
    }
    void *p = mmap(NULL, sizeof(b360_shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return NULL;
    b360_shared *s = p;
    if (create) {
        memset(s, 0, sizeof *s);
        s->magic = B360_MAGIC;
        s->version = 3;
    } else if (s->magic != B360_MAGIC) {
        munmap(p, sizeof *s);
        return NULL;
    }
    return s;
}

b360_safety *b360_safety_map(int mode) {
    int fd;
    if (mode == 2) {
        shm_unlink(B360_SAFETY_NAME);
        fd = shm_open(B360_SAFETY_NAME, O_RDWR | O_CREAT | O_EXCL, 0644);
        if (fd < 0) return NULL;
        fchmod(fd, 0644);   /* not affected by umask: readable by all, writable only by its root owner */
        if (ftruncate(fd, sizeof(b360_safety))) { close(fd); return NULL; }
        close(fd);
        mode = 0;
    }
    fd = shm_open(B360_SAFETY_NAME, mode == 1 ? O_RDWR : O_RDONLY, 0);
    if (fd < 0) return NULL;
    void *p = mmap(NULL, sizeof(b360_safety), mode == 1 ? PROT_READ | PROT_WRITE : PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    return p == MAP_FAILED ? NULL : p;
}

void b360_safety_unlink(void) { shm_unlink(B360_SAFETY_NAME); }

void b360_safety_begin(b360_safety *s) {
    __atomic_fetch_add(&s->seq, 1, __ATOMIC_ACQ_REL);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

void b360_safety_end(b360_safety *s) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_fetch_add(&s->seq, 1, __ATOMIC_ACQ_REL);
}

void b360_safety_read(const b360_safety *src, b360_safety *out) {
    for (int tries = 0; tries < 1000; ++tries) {
        uint64_t a = __atomic_load_n(&src->seq, __ATOMIC_ACQUIRE);
        if (a & 1) continue;
        memcpy(out, (const void *)src, sizeof *out);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (__atomic_load_n(&src->seq, __ATOMIC_ACQUIRE) == a) return;
    }
    memcpy(out, (const void *)src, sizeof *out); /* writer died mid-update; best effort */
}
