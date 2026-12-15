CC ?= cc
QCC ?= qcc
QNX_VARIANT ?= gcc_ntoaarch64le
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O2
CORE = lidar_packet.c lidar_core.c

.PHONY: host qnx bike360d bike360d-qnx
host: build/lidar-core build/lidar-serial build/bike360d build/detector-test build/bike360
qnx: build/lidar-resource-manager build/qnx/bike360d build/qnx/bike360
bike360d: build/bike360d
bike360d-qnx: build/qnx/bike360d

build:
	mkdir -p build

build/lidar-core: $(CORE) lidar_core_cli.c lidar_core.h lidar_packet.h | build
	$(CC) $(CFLAGS) $(CORE) lidar_core_cli.c -lm -o $@

build/lidar-serial: $(CORE) serial_reader.c lidar_serial_cli.c serial_reader.h lidar_core.h | build
	$(CC) $(CFLAGS) $(CORE) serial_reader.c lidar_serial_cli.c -lm -o $@

build/lidar-resource-manager: $(CORE) serial_reader.c lidar_resource_manager.c lidar_core.h lidar_packet.h serial_reader.h | build
	$(QCC) -V$(QNX_VARIANT) -D_QNX_SOURCE $(CFLAGS) $(CORE) serial_reader.c lidar_resource_manager.c -pthread -lm -o $@

DAEMON = bike360d.c detector.c lidar_packet.c

build/bike360d: $(DAEMON) detector.h lidar_packet.h | build
	$(CC) $(CFLAGS) $(DAEMON) -lm -o $@

build/detector-test: detector.c detector.h detector_test.c | build
	$(CC) $(CFLAGS) -fsanitize=address,undefined detector.c detector_test.c -lm -o $@

build/qnx/bike360d: $(DAEMON) detector.h lidar_packet.h
	mkdir -p build/qnx
	$(QCC) -V$(QNX_VARIANT) -D_QNX_SOURCE $(CFLAGS) $(DAEMON) -lsocket -lm -o $@

SYSTEM = isolation.c sandbox.c resmgr.c main.c safety.c dash.c super.c bike360_shm.c detector.c lidar_packet.c
SYSTEM_H = bike360_common.h bike360_shm.h detector.h lidar_packet.h

build/bike360: $(SYSTEM) $(SYSTEM_H) | build
	$(CC) $(CFLAGS) $(SYSTEM) -lm -lpthread -o $@

build/qnx/bike360: $(SYSTEM) $(SYSTEM_H)
	mkdir -p build/qnx
	$(QCC) -V$(QNX_VARIANT) -D_QNX_SOURCE $(CFLAGS) $(SYSTEM) -lsocket -lslog2 -lm -o $@
