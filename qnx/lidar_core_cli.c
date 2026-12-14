/* Host-testable binary input -> bounded raw-chunk protocol. Not a UART benchmark. */
#include "lidar_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc,char **argv) {
    size_t chunk_size=47;
    if (argc==3&&!strcmp(argv[1],"--chunk-size")) {
        char *end=NULL;unsigned long size=strtoul(argv[2],&end,10);
        if (!end||*end||size<1||size>BIKE360_CHUNK_BYTES) return 2;
        chunk_size=(size_t)size;
    } else if (argc!=1) return 2;
    static bike360_core core;
    bike360_core_init(&core,360);
    uint8_t bytes[BIKE360_CHUNK_BYTES];char json[BIKE360_JSON_BYTES];size_t size;
    uint64_t cursor=1,dropped=0;double now=0;
    while ((size=fread(bytes,1,chunk_size,stdin))!=0) {
        if (bike360_core_feed(&core,bytes,size,now)) return 3;
        bike360_chunk chunk;
        if (bike360_core_next(&core,&cursor,&chunk,&dropped)!=1) return 4;
        if (bike360_chunk_json(core.epoch,&chunk,dropped,now,json,sizeof json)<0) return 5;
        fputs(json,stdout);now+=1;
    }
    if (ferror(stdin)) return 6;
    if (bike360_status_json(&core,now,json,sizeof json)<0) return 7;
    fputs(json,stderr);
    return 0;
}
