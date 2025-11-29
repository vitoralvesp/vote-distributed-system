CC = gcc
CFLAGS = -Wall -Wextra -pthread

SRC_DIR = src
BIN_DIR = bin
LOG_DIR = log
OUT_DIR = out

SERVER_BIN = $(BIN_DIR)/server
CLIENT_BIN = $(BIN_DIR)/client

all: dirs server client

server: $(SERVER_SRC)
	$(CC) $(CFLAGS) $^ -o $(SERVER_BIN)

client: $(CLIENT_SRC)
	$(CC) $(CFLAGS) $^ -o $(CLIENT_BIN)

dirs:
	@mkdir -p $(BIN_DIR) $(LOG_DIR) $(OUT_DIR)

clean:
	rm -rf $(BIN_DIR)

purge: clean
	rm -rf $(LOG_DIR)/*.log $(OUT_DIR)/*.txt
