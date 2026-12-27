# Trình biên dịch và cờ cơ bản
CC = gcc
CFLAGS = -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -g -Iinclude
COV_FLAGS = --coverage -O0

# Các thư mục dự án
SRC_DIR = src
SERVER_DIR = $(SRC_DIR)/server
CLIENT_DIR = $(SRC_DIR)/client_cli
TEST_DIR = tests
BIN_DIR = bin
BUILD_DIR = build
COV_DIR = coverage

# Tự động quét danh sách file nguồn (.c)
SERVER_SRCS = $(wildcard $(SERVER_DIR)/*.c)
CLIENT_SRCS = $(wildcard $(CLIENT_DIR)/*.c)
# Lọc bỏ main.c của server khi biên dịch Unit Test để tránh trùng hàm main()
CORE_SRCS = $(filter-out $(SERVER_DIR)/main.c, $(SERVER_SRCS))
TEST_SRCS = $(wildcard $(TEST_DIR)/test_*.c)

# File thực thi đầu ra
SERVER_BIN = $(BIN_DIR)/server
CLIENT_BIN = $(BIN_DIR)/client
SAN_FLAGS = -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie

# Mặc định biên dịch cả Server và Client CLI
all: dirs $(SERVER_BIN) $(CLIENT_BIN)

# Tạo sẵn các thư mục cần thiết nếu chưa tồn tại
dirs:
	@mkdir -p $(BIN_DIR) $(BUILD_DIR) logs data

# Biên dịch Server
$(SERVER_BIN): $(SERVER_SRCS) $(wildcard include/*.h) | dirs
	$(CC) $(CFLAGS) $(SERVER_SRCS) -o $(SERVER_BIN)

# Biên dịch Client CLI
$(CLIENT_BIN): $(CLIENT_SRCS) $(wildcard include/*.h) | dirs
	$(CC) $(CFLAGS) $(CLIENT_SRCS) -o $(CLIENT_BIN)

# Biên dịch và chạy toàn bộ Unit Test kèm cờ đo Coverage
test: dirs
	@mkdir -p $(BUILD_DIR)/unit/data $(BUILD_DIR)/unit/logs
	@find $(BUILD_DIR)/unit -name '*.gcda' -delete
	@set -e; test -n "$(TEST_SRCS)"; \
	for test_file in $(TEST_SRCS); do \
		name=$$(basename "$$test_file" .c); \
		echo "=== $$name ==="; \
		$(CC) $(CFLAGS) $(COV_FLAGS) $(CORE_SRCS) "$$test_file" $(TEST_DIR)/unity/unity.c -I$(TEST_DIR)/unity -o "$(BUILD_DIR)/unit/$$name"; \
		(cd $(BUILD_DIR)/unit && "./$$name"); \
	done

# Xuất báo cáo độ phủ mã nguồn (Coverage > 90%) bằng gcov và lcov
coverage: test
	mkdir -p $(COV_DIR)
	lcov --capture --directory $(BUILD_DIR)/unit --output-file $(COV_DIR)/all.info
	lcov --extract $(COV_DIR)/all.info '*/src/server/*.c' --output-file $(COV_DIR)/coverage.info
	lcov --list $(COV_DIR)/coverage.info
	genhtml $(COV_DIR)/coverage.info --output-directory $(COV_DIR)/html
	awk -F: '/^LF:/{n+=$$2} /^LH:/{hit+=$$2} END{exit (!n || hit*100 < n*90)}' $(COV_DIR)/coverage.info

e2e: all
	python3 tests/test_e2e_auction.py

load: all
	python3 tests/load_test.py

gui-test: all
	python3 tests/test_gui.py

sanitize: all
	$(CC) $(CFLAGS) $(SAN_FLAGS) $(SERVER_SRCS) -o $(BUILD_DIR)/server-san
	SERVER_BIN=$(BUILD_DIR)/server-san python3 tests/test_e2e_auction.py
	SERVER_BIN=$(BUILD_DIR)/server-san python3 tests/load_test.py

clean:
	rm -rf $(BIN_DIR) $(BUILD_DIR) $(COV_DIR) *.gcov *.gcno *.gcda

.PHONY: all dirs test coverage clean e2e load gui-test sanitize
