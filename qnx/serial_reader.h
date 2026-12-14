#ifndef BIKE360_SERIAL_READER_H
#define BIKE360_SERIAL_READER_H
#include <stddef.h>
#include <stdint.h>
#include <termios.h>
typedef struct {
    int fd, saved_terminal, last_errno;
    struct termios original;
} bike360_serial;
enum { BIKE360_SERIAL_ERROR=-1, BIKE360_SERIAL_EOF=-2, BIKE360_SERIAL_RETRY=-3,
       BIKE360_SERIAL_TIMEOUT=0, BIKE360_SERIAL_DATA=1 };
int bike360_serial_open(bike360_serial *reader,const char *path,int test_pty);
int bike360_serial_read(bike360_serial *reader,uint8_t *bytes,size_t capacity,size_t *size,unsigned timeout_ms);
int bike360_serial_close(bike360_serial *reader);
double bike360_monotonic_ms(void);
#endif
