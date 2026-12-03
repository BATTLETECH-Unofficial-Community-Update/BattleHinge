UNAME_S := $(shell uname -s)
OUT_DIR := ../../build/posix

CORE_SRCS := ../log.c ../config.c ../mono_hook.c ../coreclr_hook.c
PRELOAD_SRCS := $(CORE_SRCS) preload.c
TEST_SRCS := $(CORE_SRCS) ../../tests/test_core.c
MOCK_RT_SRCS := ../../tests/posix_mock_runtime.c
MOCK_HOST_SRCS := ../../tests/posix_mock_host.c

CFLAGS_COMMON := -std=c11 -O2 -Wall -Wextra -Werror

ifeq ($(UNAME_S),Darwin)
	TARGET := $(OUT_DIR)/libbattlehinge.dylib
	MOCK_RT := $(OUT_DIR)/libmockruntime.dylib
	CC := clang
	ARCH_FLAGS := -arch arm64 -arch x86_64 -mmacosx-version-min=11.0
	LDFLAGS := -shared -dynamiclib -Wl,-undefined,dynamic_lookup
	LDFLAGS_MOCK_RT := -shared -dynamiclib
	LDFLAGS_HOST :=
else
	TARGET := $(OUT_DIR)/libbattlehinge.so
	MOCK_RT := $(OUT_DIR)/libmockruntime.so
	CC ?= cc
	ARCH_FLAGS := -fPIC
	LDFLAGS := -shared -ldl
	LDFLAGS_MOCK_RT := -shared
	LDFLAGS_HOST := -ldl
endif

MOCK_HOST := $(OUT_DIR)/posix_mock_host

.PHONY: all test clean

all: $(TARGET)

$(TARGET): $(PRELOAD_SRCS)
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS_COMMON) $(ARCH_FLAGS) $(PRELOAD_SRCS) $(LDFLAGS) -o $@

$(MOCK_RT): $(MOCK_RT_SRCS)
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS_COMMON) $(ARCH_FLAGS) $(MOCK_RT_SRCS) $(LDFLAGS_MOCK_RT) -o $@

$(MOCK_HOST): $(MOCK_HOST_SRCS)
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS_COMMON) $(ARCH_FLAGS) -I../../tests $(MOCK_HOST_SRCS) $(LDFLAGS_HOST) -o $@

test: all $(MOCK_RT) $(MOCK_HOST)
	$(CC) $(CFLAGS_COMMON) -I.. $(TEST_SRCS) -o $(OUT_DIR)/test_core
	$(OUT_DIR)/test_core
	bash ../../tests/posix_smoke.sh

clean:
	rm -rf $(OUT_DIR)
