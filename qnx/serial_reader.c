#define _POSIX_C_SOURCE 200809L
#include "serial_reader.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

double bike360_monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) return -1;
    return ts.tv_sec*1000.0+ts.tv_nsec/1000000.0;
}

int bike360_serial_close(bike360_serial *reader) {
    if (!reader) { errno=EINVAL;return -1; }
    int error=0;
    if (reader->fd>=0) {
        if (reader->saved_terminal&&tcsetattr(reader->fd,TCSANOW,&reader->original)) error=errno;
        if (close(reader->fd)&&!error) error=errno;
        reader->fd=-1;reader->saved_terminal=0;
    }
    if (error) { reader->last_errno=error;errno=error;return -1; }
    return 0;
}

int bike360_serial_open(bike360_serial *reader,const char *path,int test_pty) {
    if (!reader||!path) { errno=EINVAL;return -1; }
    memset(reader,0,sizeof *reader);reader->fd=-1;
    reader->fd=open(path,O_RDONLY|O_NOCTTY|O_NONBLOCK);
    if (reader->fd<0) return -1;
    int error=0;
    if (reader->fd>=FD_SETSIZE) { error=EMFILE;goto failed; }
    if (test_pty) {
        const char *name=ttyname(reader->fd);
        if (!name||strlen(name)<=9||
                (strncmp(name,"/dev/pts/",9)&&strncmp(name,"/dev/ttys",9))||
                strspn(name+9,"0123456789")!=strlen(name+9)) { error=EINVAL;goto failed; }
    }
    if (tcgetattr(reader->fd,&reader->original)) { error=errno;goto failed; }
    reader->saved_terminal=1;
    struct termios settings=reader->original;
    settings.c_iflag=0;settings.c_oflag=0;settings.c_lflag=0;
    settings.c_cflag=CLOCAL|CREAD|CS8;settings.c_cc[VMIN]=0;settings.c_cc[VTIME]=0;
    if (!test_pty) {
#ifdef B230400
        if (cfsetispeed(&settings,B230400)||cfsetospeed(&settings,B230400)) { error=errno;goto failed; }
#else
        error=ENOTSUP;goto failed;
#endif
    }
    if (tcsetattr(reader->fd,TCSANOW,&settings)) { error=errno;goto failed; }
    return 0;
failed:
    bike360_serial_close(reader);reader->last_errno=error;errno=error;return -1;
}

int bike360_serial_read(bike360_serial *reader,uint8_t *bytes,size_t capacity,size_t *size,unsigned timeout_ms) {
    if (!reader||reader->fd<0||!bytes||!size||!capacity||timeout_ms>1000) { errno=EINVAL;return BIKE360_SERIAL_ERROR; }
    *size=0;
    fd_set reads;FD_ZERO(&reads);FD_SET(reader->fd,&reads);
    struct timeval timeout={(time_t)(timeout_ms/1000),(suseconds_t)((timeout_ms%1000)*1000)};
    int ready=select(reader->fd+1,&reads,NULL,NULL,&timeout);
    if (!ready) return BIKE360_SERIAL_TIMEOUT;
    if (ready<0) {
        reader->last_errno=errno;
        return errno==EINTR?BIKE360_SERIAL_RETRY:BIKE360_SERIAL_ERROR;
    }
    ssize_t count=read(reader->fd,bytes,capacity);
    if (count>0) { *size=(size_t)count;return BIKE360_SERIAL_DATA; }
    if (!count) return BIKE360_SERIAL_EOF;
    reader->last_errno=errno;
    if (errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR) return BIKE360_SERIAL_RETRY;
    return errno==EIO||errno==ENXIO?BIKE360_SERIAL_EOF:BIKE360_SERIAL_ERROR;
}
