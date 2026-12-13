CC = qcc
CFLAGS = -Vgcc_ntox86_64 -Wall -Wextra -O2

TARGETS = build/sensor_rm build/chaos_rm build/chaosctl build/sensor_client

all: $(TARGETS)

build:
	mkdir -p build

build/sensor_rm: src/sensor_rm.c src/chaos_proto.h | build
	$(CC) $(CFLAGS) -o $@ $<

build/chaos_rm: src/chaos_rm.c src/chaos_proto.h | build
	$(CC) $(CFLAGS) -o $@ $<

build/chaosctl: src/chaosctl.c src/chaos_proto.h | build
	$(CC) $(CFLAGS) -o $@ $<

build/sensor_client: src/sensor_client.c src/chaos_proto.h | build
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -rf build

audit: all
	bash scripts/audit.sh

.PHONY: all clean audit
