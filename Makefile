CC = gcc
CFLAGS = -Wall -Wextra -O2 -g -std=c11 -D_GNU_SOURCE
LDFLAGS = -lpthread -lssl -lcrypto

SRC_DIR = src
BUILD_DIR = build
BIN = kizuma

SRCS = $(SRC_DIR)/main.c \
       $(SRC_DIR)/config.c \
       $(SRC_DIR)/net/listener.c \
       $(SRC_DIR)/net/conn.c \
       $(SRC_DIR)/net/conn_pool.c \
       $(SRC_DIR)/net/tls.c \
       $(SRC_DIR)/http/parser.c \
       $(SRC_DIR)/http/keepalive.c \
       $(SRC_DIR)/http/http2.c \
       $(SRC_DIR)/http/hpack.c \
       $(SRC_DIR)/lb/strategy.c \
       $(SRC_DIR)/lb/healthcheck.c \
       $(SRC_DIR)/ratelimit/token_bucket.c \
       $(SRC_DIR)/util/ring_buffer.c \
       $(SRC_DIR)/util/log.c \
       $(SRC_DIR)/util/slab.c

OBJS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SRCS))

.PHONY: all clean run

all: $(BUILD_DIR) $(BIN)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)/net $(BUILD_DIR)/http $(BUILD_DIR)/lb $(BUILD_DIR)/ratelimit $(BUILD_DIR)/util

$(BIN): $(OBJS)
	$(CC) $(OBJS) -o $(BIN) $(LDFLAGS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD_DIR) $(BIN)

run: $(BIN)
	./$(BIN)

test: $(BIN)
	@echo "Running basic connectivity test..."
	@timeout 2 ./$(BIN) -h 127.0.0.1 -p 18080 &
	@sleep 1
	@echo "Test complete"
