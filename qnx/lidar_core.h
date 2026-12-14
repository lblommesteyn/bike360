#ifndef BIKE360_LIDAR_CORE_H
#define BIKE360_LIDAR_CORE_H
#include "lidar_packet.h"
#define BIKE360_CHUNK_BYTES 512
#define BIKE360_RING_CAPACITY 64
#define BIKE360_JSON_BYTES 2048

typedef enum { BIKE360_WAITING, BIKE360_RUNNING, BIKE360_DISCONNECTED, BIKE360_SOURCE_ERROR } bike360_source_state;
typedef struct {
    uint64_t sequence;
    double received_ms;
    size_t size;
    uint8_t bytes[BIKE360_CHUNK_BYTES];
    bike360_source_state event;
} bike360_chunk;
typedef struct {
    uint8_t bytes[BIKE360_PACKET_BYTES];
    size_t used;
    double pending_since_ms;
    uint64_t packets, crc_errors, invalid_packets, discarded_bytes;
} bike360_stream;
typedef struct {
    bike360_stream parser;
    bike360_chunk ring[BIKE360_RING_CAPACITY];
    uint64_t epoch, next_sequence, bytes_received, ring_replacements;
    double last_received_ms, last_packet_ms;
    int received_any, has_packet;
    bike360_source_state source;
} bike360_core;

/* Caller owns synchronization. All storage is fixed-capacity. */
void bike360_core_init(bike360_core *core, uint64_t epoch);
int bike360_core_feed(bike360_core *core, const uint8_t *bytes, size_t size, double received_ms);
int bike360_core_event(bike360_core *core, bike360_source_state event, double now_ms);
/* Cursor starts at 1. Return 1 for a chunk, 0 if none, -1 for invalid args.
 * dropped_before counts records overwritten before this reader consumed them. */
int bike360_core_next(const bike360_core *core, uint64_t *cursor, bike360_chunk *out, uint64_t *dropped_before);
const char *bike360_core_health(const bike360_core *core, double now_ms);
int bike360_chunk_json(uint64_t epoch, const bike360_chunk *chunk, uint64_t dropped_before,
                       double read_ms, char *output, size_t capacity);
int bike360_status_json(const bike360_core *core, double now_ms, char *output, size_t capacity);
#endif
