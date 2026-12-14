/* Portable independent standard-frame decoder. No QNX API or vendor code needed. */
#include "lidar_packet.h"
static uint16_t u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
int bike360_decode_packet(const uint8_t *data, size_t size, bike360_packet *out) {
    if (!data || !out || size != BIKE360_PACKET_BYTES || data[0] != 0x54 || data[1] != 0x2c)
        return -1;
    uint8_t crc = 0;
    for (size_t i = 0; i < size - 1; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (uint8_t)((crc << 1) ^ ((crc & 0x80) ? 0x4d : 0));
    }
    if (crc != data[size - 1]) return -2;
    uint16_t speed = u16(data + 2), start = u16(data + 4), end = u16(data + 42);
    unsigned span = ((unsigned)end + 36000 - start) % 36000;
    if (!speed || speed > 10000 || start >= 36000 || end >= 36000 || span > 3000)
        return -3;
    out->speed_dps = speed;
    out->sensor_timestamp_ms = u16(data + 44);
    for (unsigned i = 0; i < 12; ++i) {
        double angle = (start + i * span / 11.0) / 100.0;
        if (angle >= 360) angle -= 360;
        out->points[i].sensor_angle_deg = angle;
        out->points[i].distance_mm = u16(data + 6 + 3 * i);
        out->points[i].confidence = data[8 + 3 * i];
    }
    return 0;
}

#ifdef BIKE360_DECODER_MAIN
#include <stdio.h>
int main(void) {
    uint8_t data[BIKE360_PACKET_BYTES];
    bike360_packet packet;
    size_t size;
    while ((size = fread(data, 1, sizeof data, stdin)) != 0) {
        int status = bike360_decode_packet(data, size, &packet);
        printf("{\"status\":%d", status);
        if (!status) {
            printf(",\"speed_dps\":%u,\"sensor_timestamp_ms\":%u,\"points\":[",
                   packet.speed_dps, packet.sensor_timestamp_ms);
            for (unsigned i = 0; i < 12; ++i) {
                printf("%s[%.10f,%u,%u]", i ? "," : "", packet.points[i].sensor_angle_deg,
                       packet.points[i].distance_mm, packet.points[i].confidence);
            }
            printf("]");
        }
        printf("}\n");
    }
    return ferror(stdin) ? 1 : 0;
}
#endif
