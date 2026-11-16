CC := gcc

CPPFLAGS := -Iinclude
CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -O2 -fsanitize=address -fno-omit-frame-pointer -g -MMD -MP
LDFLAGS := -fsanitize=address
LDLIBS := -lsqlite3

ifdef DEBUG
CFLAGS += -DDEBUG -O0
endif

SRC_DIR := src
BIN_DIR := bin
BUILD_DIR := build

CLIENT := $(BIN_DIR)/dfs
METADATA := $(BIN_DIR)/metadata
DATANODE := $(BIN_DIR)/storage

# Common objects
COMMON_OBJS := $(BUILD_DIR)/utils.o

# Executable-specific objects
CLIENT_OBJS := $(BUILD_DIR)/client.o

METADATA_OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,\
    $(wildcard $(SRC_DIR)/metadata/*.c))

DATANODE_OBJS := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,\
    $(wildcard $(SRC_DIR)/datanode/*.c))

ALL_OBJS := $(COMMON_OBJS) $(CLIENT_OBJS) \
            $(METADATA_OBJS) $(DATANODE_OBJS)

DEPS := $(ALL_OBJS:.o=.d)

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
