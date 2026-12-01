CC := gcc

CPPFLAGS := -Iinclude
CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -MMD -MP
LDFLAGS := 
LDLIBS := -lsqlite3 -pthread -lreadline

ifdef DEBUG
	CFLAGS += -O0 -DDEBUG -g -fsanitize=address -fno-omit-frame-pointer 
	LDFLAGS := -fsanitize=address
else
	CFLAGS += -O2
endif

SRC_DIR := src
BIN_DIR := bin
BUILD_DIR := build

CLIENT := $(BIN_DIR)/dfs
METADATA := $(BIN_DIR)/metadata
DATANODE := $(BIN_DIR)/storage

# Source files
COMMON_SRC := $(wildcard $(SRC_DIR)/common/*.c)
CLIENT_SRC := $(SRC_DIR)/client.c $(COMMON)
METADATA_SRC := $(wildcard $(SRC_DIR)/metadata/*.c) $(COMMON)
DATANODE_SRC := $(wildcard $(SRC_DIR)/datanode/*.c) $(COMMON)

# Object files
COMMON_OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(COMMON_SRC))
CLIENT_OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(CLIENT_SRC))
METADATA_OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(METADATA_SRC))
DATANODE_OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(DATANODE_SRC))

DEPS := $(COMMON_OBJS:.o=.d) \
        $(CLIENT_OBJS:.o=.d) \
        $(METADATA_OBJS:.o=.d) \
        $(DATANODE_OBJS:.o=.d)

.PHONY: all clean

all: $(METADATA) $(DATANODE) $(CLIENT)

# Compile
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

# Link
$(METADATA): $(COMMON_OBJS) $(METADATA_OBJS) | $(BIN_DIR)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(DATANODE): $(COMMON_OBJS) $(DATANODE_OBJS) | $(BIN_DIR)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(CLIENT): $(COMMON_OBJS) $(CLIENT_OBJS) | $(BIN_DIR)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

$(BIN_DIR):
	@mkdir -p $@

-include $(DEPS)

clean:
	rm -rf $(BUILD_DIR) $(BIN_DIR)
