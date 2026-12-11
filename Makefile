# PS Export Bridge: the PS5 in Home Assistant over MQTT, with the measurements built in and a web interface on port 9161.
# Build with the ps5-payload-dev SDK (PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk).
#   make           ps5-export-bridge.elf      the local API on 127.0.0.1 only, the web interface on the network
#   make dev       ps5-export-bridge-dev.elf  the API also on the network, for testing from a PC; never release it
#   make test      host tests with AddressSanitizer and UBSan (gcc, no SDK)

.DEFAULT_GOAL := all
TITLE   := ps5-export-bridge
VERSION := 0.49.0

ifdef PS5_PAYLOAD_SDK
    include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
endif

CFLAGS := -Wall -Wextra -O2 -std=c11 -D_DEFAULT_SOURCE -DHA_VERSION='"$(VERSION)"' -Isrc
LDLIBS := -lkernel_sys -lSceSystemService -lpthread
SRCS   := src/main.c src/mqtt.c src/config.c src/json.c src/buf.c src/http.c src/sources.c src/discovery.c src/power.c \
          src/events.c src/notifications.c src/chain.c src/procs.c src/launch.c src/collect.c src/measure.c src/collect/metrics.c src/collect/sensors.c src/collect/cpuload.c src/collect/fps.c src/collect/gta6.c src/collect/gta6_stats.c src/collect/optional.c \
          src/collect/shadowmount.c src/collect/http_post.c src/art.c src/playtime.c src/trophies.c src/psn_proto.c src/psn_merge.c src/nanodns.c src/captures.c src/mediasrv.c src/pair.c src/mdns.c
HDRS   := $(wildcard src/*.h src/collect/*.h) src/web_index.h src/cacert_pem.h
# HTTPS for the console's build only: curl with mbedTLS from the SDK, checked against third_party/cacert.
PSN_SRCS := src/psn.c
PSN_LIBS  = -I$(PS5_PAYLOAD_SDK)/target/include $(PS5_PAYLOAD_SDK)/target/lib/libcurl.a $(PS5_PAYLOAD_SDK)/target/lib/libmbedtls.a             $(PS5_PAYLOAD_SDK)/target/lib/libmbedx509.a $(PS5_PAYLOAD_SDK)/target/lib/libmbedcrypto.a -lSceNet
PYTHON ?= python3

# The web page travels inside the payload as a C string.
src/web_index.h: web/index.html tools/embed.py
	$(PYTHON) tools/embed.py web/index.html $@

# The CA roots travel inside the payload too.
src/cacert_pem.h: third_party/cacert/cacert.pem tools/embed.py
	$(PYTHON) tools/embed.py third_party/cacert/cacert.pem $@ CACERT_PEM

# SQLite (public domain, third_party/sqlite) reads the system's notification database. Built once into its own
# object, without the project's warnings (upstream code, left as it is), optimised for size: -Os takes the ELF from 1.4 to
# 1.07 MB.
SQLITE_FLAGS := -Os -w -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 \
                -DSQLITE_OMIT_DEPRECATED -DSQLITE_OMIT_SHARED_CACHE -DSQLITE_OMIT_PROGRESS_CALLBACK -DSQLITE_DQS=0
SQLITE_SRC   := third_party/sqlite/sqlite3.c

# stb_image and stb_image_write (public domain, third_party/stb) shrink the game art for MQTT; their own object too.
STB_FLAGS := -O2 -w
STB_SRC   := third_party/stb/stb.c

HOST_CC ?= gcc
HOST_FLAGS := -Wall -Wextra -O1 -std=c11 -D_DEFAULT_SOURCE -fsanitize=address,undefined -fno-sanitize-recover=all

all: $(TITLE).elf

require-sdk:
	@test -n "$(PS5_PAYLOAD_SDK)" || { echo "PS5_PAYLOAD_SDK is undefined; export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk"; exit 1; }

build/sqlite3.o: $(SQLITE_SRC) | require-sdk
	@mkdir -p build
	$(CC) $(SQLITE_FLAGS) -c -o $@ $<

build/stb.o: $(STB_SRC) | require-sdk
	@mkdir -p build
	$(CC) $(STB_FLAGS) -c -o $@ $<

build/host/stb.o: $(STB_SRC)
	@mkdir -p build/host
	$(HOST_CC) $(STB_FLAGS) -c -o $@ $<

build/host/sqlite3.o: $(SQLITE_SRC)
	@mkdir -p build/host
	$(HOST_CC) $(SQLITE_FLAGS) -c -o $@ $<

$(TITLE).elf: require-sdk $(SRCS) $(HDRS) build/sqlite3.o build/stb.o
	$(CC) $(CFLAGS) -o $@ $(SRCS) $(PSN_SRCS) build/sqlite3.o build/stb.o $(PSN_LIBS) $(LDLIBS)
	$(PYTHON) tools/check_static.py $@ || (rm -f $@; false)

dev: $(TITLE)-dev.elf

$(TITLE)-dev.elf: require-sdk $(SRCS) $(HDRS) build/sqlite3.o build/stb.o
	$(CC) $(CFLAGS) -DHA_DEV -o $@ $(SRCS) $(PSN_SRCS) build/sqlite3.o build/stb.o $(PSN_LIBS) $(LDLIBS)
	$(PYTHON) tools/check_static.py $@ || (rm -f $@; false)

test: build/host/sqlite3.o build/host/stb.o
	$(PYTHON) tools/check_i18n.py web/index.html
	@mkdir -p build/config
	@$(HOST_CC) $(HOST_FLAGS) -DCONFIG_DIRECTORY='"build/config"' -o build/test_homeassistant \
		tests/test_homeassistant.c src/mqtt.c src/config.c src/json.c src/buf.c src/http.c src/sources.c src/discovery.c \
		src/events.c src/notifications.c src/chain.c src/measure.c src/art.c src/playtime.c src/trophies.c src/psn_proto.c src/psn_merge.c src/nanodns.c src/captures.c src/mediasrv.c src/pair.c src/mdns.c src/collect/gta6_stats.c tests/collect_stub.c build/host/sqlite3.o build/host/stb.o -lm -lpthread
	@./build/test_homeassistant

clean:
	rm -rf $(TITLE).elf $(TITLE)-dev.elf build

.PHONY: all require-sdk dev test clean
