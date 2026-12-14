/* QNX SDP 8 resource manager: bounded raw acquisition + status snapshots.
 * Host tests cover lidar_core; this QNX wrapper still needs an SDK/target build.
 * Usage: lidar-resource-manager --device /dev/ser1
 */
struct device;
struct client_ocb;
#define IOFUNC_ATTR_T struct device
#define IOFUNC_OCB_T struct client_ocb
#define RESMGR_OCB_T struct client_ocb
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/resmgr.h>
#include <sys/select.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "lidar_core.h"
#include "serial_reader.h"

struct device { iofunc_attr_t attr; int is_status; };
struct client_ocb {
    iofunc_ocb_t hdr;
    uint64_t cursor;
    char snapshot[BIKE360_JSON_BYTES];
    size_t position, length;
    int captured_status;
};
static bike360_core core;
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
static volatile sig_atomic_t stopping;
static bike360_serial serial;
static unsigned open_clients;

static double monotonic_ms(void) { return bike360_monotonic_ms(); }
static void stop_signal(int number) { (void)number;stopping=1; }

static void *acquisition_main(void *unused) {
    (void)unused;
    sigset_t signals;
    sigemptyset(&signals);sigaddset(&signals,SIGINT);sigaddset(&signals,SIGTERM);
    pthread_sigmask(SIG_BLOCK,&signals,NULL);
    uint8_t bytes[BIKE360_CHUNK_BYTES];
    while (!stopping) {
        size_t size=0;
        int result=bike360_serial_read(&serial,bytes,sizeof bytes,&size,50);
        if (result==BIKE360_SERIAL_RETRY) continue;
        double now=monotonic_ms();
        pthread_mutex_lock(&mutex);
        if (now<0) {
            core.source=BIKE360_SOURCE_ERROR;
            pthread_mutex_unlock(&mutex);break;
        }
        if (result==BIKE360_SERIAL_ERROR||result==BIKE360_SERIAL_EOF) {
            bike360_core_event(&core,result==BIKE360_SERIAL_EOF?BIKE360_DISCONNECTED:BIKE360_SOURCE_ERROR,now);
            pthread_mutex_unlock(&mutex);break;
        }
        bike360_core_feed(&core,size?bytes:NULL,size,now);
        pthread_mutex_unlock(&mutex);
    }
    return NULL;
}

static struct client_ocb *allocate_ocb(resmgr_context_t *ctp,struct device *device) {
    (void)ctp;(void)device;
    pthread_mutex_lock(&mutex);
    if (open_clients>=128) { pthread_mutex_unlock(&mutex);errno=ENFILE;return NULL; }
    ++open_clients;
    pthread_mutex_unlock(&mutex);
    struct client_ocb *ocb=calloc(1,sizeof *ocb);
    if (!ocb) {
        pthread_mutex_lock(&mutex);--open_clients;pthread_mutex_unlock(&mutex);
        return NULL;
    }
    ocb->cursor=1;
    return ocb;
}
static void free_ocb(struct client_ocb *ocb) {
    pthread_mutex_lock(&mutex);--open_clients;pthread_mutex_unlock(&mutex);
    free(ocb);
}

static int read_device(resmgr_context_t *ctp,io_read_t *msg,struct client_ocb *ocb) {
    int result=iofunc_read_verify(ctp,msg,ocb,NULL);
    if (result!=EOK) return result;
    if ((msg->i.xtype&_IO_XTYPE_MASK)!=_IO_XTYPE_NONE) return ENOSYS;
    _IO_SET_READ_NBYTES(ctp,0);
    if (!msg->i.nbytes) return _RESMGR_NPARTS(0);
    struct device *device=(struct device *)ocb->hdr.attr;
    if (ocb->position==ocb->length) {
        int length;
        if (device->is_status) {
            if (ocb->captured_status) return _RESMGR_NPARTS(0);
            pthread_mutex_lock(&mutex);
            length=bike360_status_json(&core,monotonic_ms(),ocb->snapshot,sizeof ocb->snapshot);
            pthread_mutex_unlock(&mutex);
            ocb->captured_status=1;
        } else {
            bike360_chunk chunk;uint64_t dropped=0,epoch;
            pthread_mutex_lock(&mutex);
            result=bike360_core_next(&core,&ocb->cursor,&chunk,&dropped);
            epoch=core.epoch;
            pthread_mutex_unlock(&mutex);
            if (result==0) return EAGAIN;
            if (result<0) return EIO;
            /* Formatting never holds the acquisition lock. Only epoch is used. */
            length=bike360_chunk_json(epoch,&chunk,dropped,monotonic_ms(),ocb->snapshot,sizeof ocb->snapshot);
        }
        if (length<0) return EOVERFLOW;
        ocb->position=0;ocb->length=(size_t)length;
    }
    size_t count=ocb->length-ocb->position;
    if (count>msg->i.nbytes) count=msg->i.nbytes;
    SETIOV(ctp->iov,ocb->snapshot+ocb->position,count);
    ocb->position+=count;
    _IO_SET_READ_NBYTES(ctp,count);
    return _RESMGR_NPARTS(1);
}

static void close_source(void) {
    if (bike360_serial_close(&serial)) perror("restore serial attributes");
}

int main(int argc,char **argv) {
    if (argc!=3||strcmp(argv[1],"--device")) {
        fprintf(stderr,"Usage: %s --device /dev/ser1\n",argv[0]);return EXIT_FAILURE;
    }
    if (bike360_serial_open(&serial,argv[2],0)) { perror("configure serial");close_source();return EXIT_FAILURE; }
    double now=monotonic_ms();
    if (now<0) { perror("CLOCK_MONOTONIC");close_source();return EXIT_FAILURE; }
    bike360_core_init(&core,((uint64_t)(now*1000000))^((uint64_t)getpid()<<32));
    dispatch_t *dispatch=dispatch_create();
    if (!dispatch) { perror("dispatch_create");close_source();return EXIT_FAILURE; }
    resmgr_connect_funcs_t connect;
    resmgr_io_funcs_t io;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS,&connect,_RESMGR_IO_NFUNCS,&io);
    io.read=read_device;
    iofunc_funcs_t ocb_functions={.nfuncs=_IOFUNC_NFUNCS,.ocb_calloc=allocate_ocb,.ocb_free=free_ocb};
    iofunc_mount_t mount;
    iofunc_mount_init(&mount,sizeof mount);mount.funcs=&ocb_functions;
    struct device raw_device,status_device;
    memset(&raw_device,0,sizeof raw_device);memset(&status_device,0,sizeof status_device);
    iofunc_attr_init(&raw_device.attr,S_IFCHR|0444,NULL,NULL);raw_device.attr.mount=&mount;
    iofunc_attr_init(&status_device.attr,S_IFCHR|0444,NULL,NULL);status_device.attr.mount=&mount;status_device.is_status=1;
    int raw_id=resmgr_attach(dispatch,NULL,"/dev/lidar0",_FTYPE_ANY,0,&connect,&io,&raw_device);
    int status_id=resmgr_attach(dispatch,NULL,"/dev/bike360-lidar-status",_FTYPE_ANY,0,&connect,&io,&status_device);
    if (raw_id<0||status_id<0) { perror("resmgr_attach");dispatch_destroy(dispatch);close_source();return EXIT_FAILURE; }
    struct sigaction action;memset(&action,0,sizeof action);action.sa_handler=stop_signal;sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT,&action,NULL)||sigaction(SIGTERM,&action,NULL)) { perror("sigaction");dispatch_destroy(dispatch);close_source();return EXIT_FAILURE; }
    pthread_t reader;
    sigset_t blocked,previous_mask;sigemptyset(&blocked);sigaddset(&blocked,SIGINT);sigaddset(&blocked,SIGTERM);
    pthread_sigmask(SIG_BLOCK,&blocked,&previous_mask);
    int error=pthread_create(&reader,NULL,acquisition_main,NULL);
    pthread_sigmask(SIG_SETMASK,&previous_mask,NULL);
    if (error) { fprintf(stderr,"pthread_create: %s\n",strerror(error));dispatch_destroy(dispatch);close_source();return EXIT_FAILURE; }
    dispatch_context_t *context=dispatch_context_alloc(dispatch);
    if (!context) { perror("dispatch_context_alloc");stopping=1;pthread_join(reader,NULL);dispatch_destroy(dispatch);close_source();return EXIT_FAILURE; }
    int exit_status=EXIT_SUCCESS;
    while (!stopping) {
        dispatch_context_t *next=dispatch_block(context);
        if (!next) {
            if (errno==EINTR) continue;
            perror("dispatch_block");exit_status=EXIT_FAILURE;break;
        }
        context=next;dispatch_handler(context);
    }
    stopping=1;pthread_join(reader,NULL);
    resmgr_detach(dispatch,raw_id,_RESMGR_DETACH_ALL);
    resmgr_detach(dispatch,status_id,_RESMGR_DETACH_ALL);
    dispatch_context_free(context);dispatch_destroy(dispatch);close_source();
    return exit_status;
}
