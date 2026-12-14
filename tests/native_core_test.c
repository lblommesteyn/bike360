#include "lidar_core.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static const uint8_t reference[47]={
    0x54,0x2c,0x68,0x08,0xab,0x7e,0xe0,0x00,0xe4,0xdc,0x00,0xe2,
    0xd9,0x00,0xe5,0xd5,0x00,0xe3,0xd3,0x00,0xe4,0xd0,0x00,0xe9,
    0xcd,0x00,0xe4,0xca,0x00,0xe2,0xc7,0x00,0xe9,0xc5,0x00,0xe5,
    0xc2,0x00,0xe5,0xc0,0x00,0xe5,0xbe,0x82,0x3a,0x1a,0x50
};
int main(void) {
    static bike360_core core;
    bike360_core_init(&core,360);
    for (unsigned i=0;i<47;++i) {
        assert(!bike360_core_feed(&core,reference+i,1,i));
        assert(core.parser.used<47);
    }
    assert(core.parser.packets==1);
    assert(!strcmp(bike360_core_health(&core,47),"ok"));
    assert(!strcmp(bike360_core_health(&core,400),"missing"));
    uint64_t cursor=1,other=1,dropped=0;bike360_chunk chunk,copy;
    assert(bike360_core_next(&core,&cursor,&chunk,&dropped)==1&&dropped==0);
    assert(bike360_core_next(&core,&other,&copy,&dropped)==1&&copy.sequence==chunk.sequence);
    bike360_core_init(&core,360);
    for (unsigned i=0;i<101;++i) assert(!bike360_core_feed(&core,NULL,0,i));
    cursor=1;
    assert(bike360_core_next(&core,&cursor,&chunk,&dropped)==1);
    assert(dropped==37&&chunk.sequence==38&&core.ring_replacements==37);
    cursor=core.next_sequence;
    assert(bike360_core_next(&core,&cursor,&chunk,&dropped)==0);
    assert(bike360_core_feed(&core,NULL,1,102)==-1);
    assert(bike360_core_feed(&core,reference,513,102)==-1);
    assert(bike360_core_feed(&core,NULL,0,NAN)==-1);
    assert(bike360_core_feed(&core,NULL,0,99)==-1);
    char output[BIKE360_JSON_BYTES];
    assert(bike360_status_json(&core,101,output,sizeof output)>0);
    struct { char small[4];char guard[8]; } guarded;
    memset(&guarded,'X',sizeof guarded);
    assert(bike360_status_json(&core,101,guarded.small,sizeof guarded.small)==-1);
    assert(!memcmp(guarded.guard,"XXXXXXXX",8));
    bike360_core_init(&core,360);
    assert(!bike360_core_feed(&core,reference,20,0));
    assert(!bike360_core_feed(&core,NULL,0,300));
    assert(!bike360_core_feed(&core,reference+20,27,301));
    assert(!core.parser.packets&&core.parser.discarded_bytes>=20);
    bike360_core_init(&core,360);
    uint8_t bad[47];memcpy(bad,reference,47);bad[46]^=1;
    assert(!bike360_core_feed(&core,bad,47,0));
    assert(!bike360_core_feed(&core,reference,47,1));
    assert(core.parser.crc_errors==1&&core.parser.packets==1);
    assert(!bike360_core_event(&core,BIKE360_DISCONNECTED,2));
    assert(!strcmp(bike360_core_health(&core,3),"source_disconnected"));
    cursor=3;assert(bike360_core_next(&core,&cursor,&chunk,&dropped)==1);
    assert(bike360_chunk_json(core.epoch,&chunk,0,3,output,sizeof output)>0);
    assert(strstr(output,"source_disconnected"));
    puts("native core checks passed");
    return 0;
}
