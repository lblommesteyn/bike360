#include "lidar_core.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void discard_first(bike360_stream *stream) {
    if (stream->used) {
        --stream->used;
        memmove(stream->bytes,stream->bytes+1,stream->used);
        ++stream->discarded_bytes;
    }
}

void bike360_core_init(bike360_core *core,uint64_t epoch) {
    memset(core,0,sizeof *core);
    core->epoch=epoch;
    core->next_sequence=1;
}

static int store(bike360_core *core,const uint8_t *bytes,size_t size,double now,bike360_source_state event) {
    if (!core || size>BIKE360_CHUNK_BYTES || (size&&!bytes) || !isfinite(now) || now<0
            || (core->received_any&&now<core->last_received_ms) || core->next_sequence==UINT64_MAX) return -1;
    bike360_chunk *chunk=&core->ring[(core->next_sequence-1)%BIKE360_RING_CAPACITY];
    if (core->next_sequence>BIKE360_RING_CAPACITY) ++core->ring_replacements;
    chunk->sequence=core->next_sequence++;
    chunk->received_ms=now;chunk->size=size;chunk->event=event;
    if (size) memcpy(chunk->bytes,bytes,size);
    core->bytes_received+=size;
    core->last_received_ms=now;core->received_any=1;
    return 0;
}

int bike360_core_feed(bike360_core *core,const uint8_t *bytes,size_t size,double now) {
    if (store(core,bytes,size,now,BIKE360_RUNNING)) return -1;
    core->source=BIKE360_RUNNING;
    bike360_stream *stream=&core->parser;
    if (stream->used && now-stream->pending_since_ms>250) {
        stream->discarded_bytes+=stream->used;stream->used=0;
    }
    for (size_t i=0;i<size;++i) {
        if (!stream->used) stream->pending_since_ms=now;
        stream->bytes[stream->used++]=bytes[i];
        while (stream->used) {
            if (stream->bytes[0]!=0x54 || (stream->used>=2&&stream->bytes[1]!=0x2c)) {
                discard_first(stream);continue;
            }
            if (stream->used<BIKE360_PACKET_BYTES) break;
            bike360_packet packet;
            int status=bike360_decode_packet(stream->bytes,stream->used,&packet);
            if (!status) {
                ++stream->packets;core->last_packet_ms=now;core->has_packet=1;stream->used=0;
            } else {
                if (status==-2) ++stream->crc_errors;else ++stream->invalid_packets;
                discard_first(stream);
            }
        }
    }
    return 0;
}

int bike360_core_event(bike360_core *core,bike360_source_state event,double now) {
    if (event!=BIKE360_DISCONNECTED&&event!=BIKE360_SOURCE_ERROR) return -1;
    if (store(core,NULL,0,now,event)) return -1;
    core->source=event;
    core->parser.discarded_bytes+=core->parser.used;core->parser.used=0;
    return 0;
}

int bike360_core_next(const bike360_core *core,uint64_t *cursor,bike360_chunk *out,uint64_t *dropped) {
    if (!core||!cursor||!out||!dropped||!*cursor) return -1;
    *dropped=0;
    uint64_t oldest=core->next_sequence>BIKE360_RING_CAPACITY?core->next_sequence-BIKE360_RING_CAPACITY:1;
    if (*cursor<oldest) { *dropped=oldest-*cursor;*cursor=oldest; }
    if (*cursor>=core->next_sequence) return 0;
    *out=core->ring[(*cursor-1)%BIKE360_RING_CAPACITY];
    ++*cursor;
    return 1;
}

const char *bike360_core_health(const bike360_core *core,double now) {
    if (core->source==BIKE360_DISCONNECTED) return "source_disconnected";
    if (core->source==BIKE360_SOURCE_ERROR) return "source_error";
    if (!core->has_packet) return "waiting_for_packet";
    return now-core->last_packet_ms>250?"missing":"ok";
}

int bike360_chunk_json(uint64_t epoch,const bike360_chunk *chunk,uint64_t dropped,double read_ms,char *out,size_t capacity) {
    if (!chunk||!out||!capacity||chunk->size>BIKE360_CHUNK_BYTES||!isfinite(chunk->received_ms)||chunk->received_ms<0||!isfinite(read_ms)||read_ms<chunk->received_ms) return -1;
    char hex[2*BIKE360_CHUNK_BYTES+1];
    static const char digits[]="0123456789abcdef";
    for (size_t i=0;i<chunk->size;++i) { hex[2*i]=digits[chunk->bytes[i]>>4];hex[2*i+1]=digits[chunk->bytes[i]&15]; }
    hex[2*chunk->size]='\0';
    const char *event=chunk->event==BIKE360_DISCONNECTED?",\"discontinuity\":\"source_disconnected\"":
        chunk->event==BIKE360_SOURCE_ERROR?",\"discontinuity\":\"source_error\"":"";
    int length=snprintf(out,capacity,"{\"schema\":\"bike360.raw.v1\",\"epoch\":\"%016" PRIx64 "\",\"sequence\":%" PRIu64
        ",\"received_ms\":%.6f,\"monitor_ms\":%.6f,\"dropped_before\":%" PRIu64 ",\"hex\":\"%s\"%s}\n",
        epoch,chunk->sequence,chunk->received_ms,read_ms,dropped,hex,event);
    return length<0||(size_t)length>=capacity?-1:length;
}

int bike360_status_json(const bike360_core *core,double now,char *out,size_t capacity) {
    if (!core||!out||!capacity||!isfinite(now)||now<0||(core->received_any&&now<core->last_received_ms)) return -1;
    int length=snprintf(out,capacity,"{\"schema\":\"bike360.status.v1\",\"epoch\":\"%016" PRIx64
        "\",\"health\":\"%s\",\"read_ms\":%.6f,\"raw_chunks\":%" PRIu64 ",\"bytes_received\":%" PRIu64
        ",\"valid_packets\":%" PRIu64 ",\"crc_errors\":%" PRIu64 ",\"invalid_packets\":%" PRIu64
        ",\"discarded_bytes\":%" PRIu64 ",\"pending_bytes\":%zu,\"ring_replacements\":%" PRIu64 "}\n",
        core->epoch,bike360_core_health(core,now),now,core->next_sequence-1,core->bytes_received,
        core->parser.packets,core->parser.crc_errors,core->parser.invalid_packets,core->parser.discarded_bytes,
        core->parser.used,core->ring_replacements);
    return length<0||(size_t)length>=capacity?-1:length;
}
