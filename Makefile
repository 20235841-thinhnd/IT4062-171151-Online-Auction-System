# Trình biên dịch và cờ cơ bản
CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -D_POSIX_C_SOURCE=200809L -Iinclude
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
TEST_SRCS = $(wildcard $(TEST_DIR)/*.c) $(wildcard $(TEST_DIR)/unity/*.c)

# File thực thi đầu ra
SERVER_BIN = $(BIN_DIR)/server
CLIENT_BIN = $(BIN_DIR)/client
TEST_BIN = $(BIN_DIR)/test_runner

# Mặc định biên dịch cả Server và Client CLI
all: dirs $(SERVER_BIN) $(CLIENT_BIN)

# Tạo sẵn các thư mục cần thiết nếu chưa tồn tại
dirs:
	@mkdir -p $(BIN_DIR) $(BUILD_DIR) logs data

# Biên dịch Server
$(SERVER_BIN): $(SERVER_SRCS)
	$(CC) $(CFLAGS) $(SERVER_SRCS) -o $(SERVER_BIN)

# Biên dịch Client CLI
$(CLIENT_BIN): $(CLIENT_SRCS)
	$(CC) $(CFLAGS) $(CLIENT_SRCS) -o $(CLIENT_BIN)

# Biên dịch và chạy toàn bộ Unit Test kèm cờ đo Coverage
test: dirs
	@if ! ls $(TEST_DIR)/test_*.c >/dev/null 2>&1; then \
		echo "Chưa có file test nào trong thư mục $(TEST_DIR)/"; \
	else \
		set -e; \
		for test_file in $(TEST_DIR)/test_*.c; do \
			if ! grep -q "UNITY_BEGIN" "$$test_file"; then \
				echo "=== Skipping empty test file: $$test_file ==="; \
				continue; \
			fi; \
			bin_name="$(BIN_DIR)/$$(basename "$$test_file" .c)"; \
			echo "=== Compiling & Running $$test_file ==="; \
			$(CC) $(CFLAGS) $(COV_FLAGS) $(CORE_SRCS) "$$test_file" $(TEST_DIR)/unity/unity.c -I$(TEST_DIR)/unity -o "$$bin_name"; \
			"$$bin_name"; \
		done; \
	fi

# Xuất báo cáo độ phủ mã nguồn (Coverage > 90%) bằng gcov và lcov
coverage: test
	@if ! ls $(TEST_DIR)/test_*.c >/dev/null 2>&1 || [ -z "$(CORE_SRCS)" ]; then \
		echo "Bỏ qua coverage vì chưa có file test hoặc file module lõi."; \
	else \
		mkdir -p $(COV_DIR); \
		for test_file in $(TEST_DIR)/test_*.c; do \
			grep -q "UNITY_BEGIN" "$$test_file" || continue; \
			bin_name="$(BIN_DIR)/$$(basename "$$test_file" .c)"; \
			gcov -o "$$bin_name" $(CORE_SRCS) >/dev/null 2>&1 || true; \
		done; \
		mv -f *.gcov $(COV_DIR)/ 2>/dev/null || true; \
		if command -v lcov >/dev/null 2>&1; then \
			lcov --capture --directory $(BIN_DIR) --output-file $(COV_DIR)/coverage.info; \
			lcov --remove $(COV_DIR)/coverage.info '/usr/*' '*/tests/*' --output-file $(COV_DIR)/coverage.info; \
			lcov --list $(COV_DIR)/coverage.info; \
			genhtml $(COV_DIR)/coverage.info --output-directory $(COV_DIR)/html; \
			echo "Báo cáo HTML đã được xuất tại: $(COV_DIR)/html/index.html"; \
		else \
			echo "Đã chạy gcov xong. Cài thêm 'lcov' nếu muốn xem báo cáo HTML."; \
		fi; \
	fi

# Dọn dẹp toàn bộ file biên dịch và file coverage tạm
clean:
	rm -rf $(BIN_DIR) $(BUILD_DIR) $(COV_DIR) *.gcov *.gcno *.gcda

.PHONY: all dirs test coverage clean
