/* Host/target serial harness. stdout is a test sink and can block; the QNX
 * resource-manager uses a separate bounded ring instead of stdout writes. */
#include "lidar_core.h"
#include "serial_reader.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc,char **argv) {
    const char *device=NULL;int test_pty=0;double seconds=1;
    for (int i=1;i<argc;++i) {
        if (!strcmp(argv[i],"--device")&&i+1<argc) device=argv[++i];
        else if (!strcmp(argv[i],"--test-pty")) test_pty=1;
        else if (!strcmp(argv[i],"--seconds")&&i+1<argc) {
            char *end=NULL;seconds=strtod(argv[++i],&end);
            if (!end||*end) return 2;
        } else return 2;
    }
    if (!device||!isfinite(seconds)||seconds<=0||seconds>3600) return 2;
    bike360_serial serial;
    if (bike360_serial_open(&serial,device,test_pty)) { perror("serial open");return 3; }
    double start=bike360_monotonic_ms();
    if (start<0) { bike360_serial_close(&serial);return 4; }
    static bike360_core core;
    bike360_core_init(&core,((uint64_t)(start*1000000))^((uint64_t)getpid()<<32));
    uint64_t cursor=1,dropped=0;uint8_t bytes[BIKE360_CHUNK_BYTES];char output[BIKE360_JSON_BYTES];
    while (bike360_monotonic_ms()-start<seconds*1000) {
        size_t size=0;int result=bike360_serial_read(&serial,bytes,sizeof bytes,&size,20);
        if (result==BIKE360_SERIAL_RETRY) continue;
        double now=bike360_monotonic_ms();
        if (now<0) { bike360_serial_close(&serial);return 4; }
        if (result==BIKE360_SERIAL_EOF||result==BIKE360_SERIAL_ERROR)
            bike360_core_event(&core,result==BIKE360_SERIAL_EOF?BIKE360_DISCONNECTED:BIKE360_SOURCE_ERROR,now);
        else bike360_core_feed(&core,bytes,size,now);
        bike360_chunk chunk;
        if (bike360_core_next(&core,&cursor,&chunk,&dropped)!=1||
                bike360_chunk_json(core.epoch,&chunk,dropped,bike360_monotonic_ms(),output,sizeof output)<0) return 5;
        fputs(output,stdout);fflush(stdout);
        if (result<0) break;
    }
    if (bike360_status_json(&core,bike360_monotonic_ms(),output,sizeof output)<0) return 6;
    fputs(output,stderr);
    int result=bike360_serial_close(&serial);
    if (result) { perror("restore serial");return 7; }
    return 0;
}
