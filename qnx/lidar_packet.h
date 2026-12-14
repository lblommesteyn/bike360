#ifndef BIKE360_LIDAR_PACKET_H
#define BIKE360_LIDAR_PACKET_H
#include <stddef.h>
#include <stdint.h>
#define BIKE360_PACKET_BYTES 47
typedef struct {
    double sensor_angle_deg;
    uint16_t distance_mm;
    uint8_t confidence;
} bike360_point;
typedef struct {
    uint16_t speed_dps;
    uint16_t sensor_timestamp_ms;
    bike360_point points[12];
} bike360_packet;
/* 0 = valid; -1 = format/size; -2 = CRC; -3 = geometry. */
int bike360_decode_packet(const uint8_t *data, size_t size, bike360_packet *out);
#endif
