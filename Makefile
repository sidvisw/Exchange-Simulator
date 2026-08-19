CXX ?= g++
BUILD ?= release

CPPFLAGS ?= -I. -Iexchange
LDLIBS ?= -pthread

ifeq ($(BUILD),release)
OPT_FLAGS := -O3 -march=native -flto
CPPFLAGS += -DLOGGER_ENABLE_DEBUG=0 -DNDEBUG
LDFLAGS += -flto
else ifeq ($(BUILD),debug)
OPT_FLAGS := -O0 -g3
CPPFLAGS += -DLOGGER_ENABLE_DEBUG=1
else
$(error Unsupported BUILD '$(BUILD)'. Use BUILD=release or BUILD=debug)
endif

CXXFLAGS ?=
CXXFLAGS += -std=c++20 -Wall -Wextra -Wpedantic $(OPT_FLAGS)

OBJ_DIR := build/$(BUILD)/obj
BIN_DIR := build/$(BUILD)/bin

COMMON_SRCS := \
	common/mcast_socket.cpp \
	common/tcp_server.cpp \
	common/tcp_socket.cpp

EXCHANGE_SRCS := \
	exchange/exchange_main.cpp \
	exchange/market_data/market_data_publisher.cpp \
	exchange/market_data/snapshot_synthesizer.cpp \
	exchange/matcher/matching_engine.cpp \
	exchange/matcher/me_order.cpp \
	exchange/matcher/me_order_book.cpp \
	exchange/order_server/order_server.cpp

TEST_CLIENT_SRCS := exchange/tests/simple_client.cpp

COMMON_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(COMMON_SRCS))
EXCHANGE_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(EXCHANGE_SRCS))
TEST_CLIENT_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(TEST_CLIENT_SRCS))

EXCHANGE_BIN := $(BIN_DIR)/exchange_main
TEST_CLIENT_BIN := $(BIN_DIR)/simple_client

.PHONY: all clean run test release debug

all: $(EXCHANGE_BIN) $(TEST_CLIENT_BIN)

release:
	$(MAKE) BUILD=release all

debug:
	$(MAKE) BUILD=debug all

$(EXCHANGE_BIN): $(COMMON_OBJS) $(EXCHANGE_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS)

$(TEST_CLIENT_BIN): $(TEST_CLIENT_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS)

$(OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

run: $(EXCHANGE_BIN)
	./$(EXCHANGE_BIN)

test: all
	SNAPSHOT_INTERVAL_SEC=1 ./$(EXCHANGE_BIN) & \
	pid=$$!; \
	trap 'kill -INT $$pid 2>/dev/null || true; wait $$pid 2>/dev/null || true' EXIT; \
	sleep 2; \
	./$(TEST_CLIENT_BIN)

clean:
	rm -rf build
	rm -f *.log
