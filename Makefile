CC       ?= $(shell command -v gcc >/dev/null 2>&1 && echo gcc || echo clang)
CXX      ?= $(shell command -v g++ >/dev/null 2>&1 && echo g++ || echo clang++)
PREFIX   ?= $(HOME)/.local
MODEL    ?= base

HOST_ARCH := $(shell uname -m)
HOST_OS   := $(shell uname -s)

SIMD_FLAGS :=
ARCH_C_SRCS :=
ARCH_CXX_SRCS :=

ifeq ($(filter x86_64 amd64,$(HOST_ARCH)),$(HOST_ARCH))
    SIMD_FLAGS    += -msse4.2 -mavx -mavx2 -mf16c -mfma -mbmi2 -DGGML_SSE42 -DGGML_AVX -DGGML_AVX2 -DGGML_F16C -DGGML_FMA -DGGML_BMI2
    ARCH_C_SRCS   += third_party/whisper/ggml/src/ggml-cpu/arch/x86/quants.c
    ARCH_CXX_SRCS += third_party/whisper/ggml/src/ggml-cpu/arch/x86/repack.cpp
else ifeq ($(filter aarch64 arm64,$(HOST_ARCH)),$(HOST_ARCH))
    ARCH_C_SRCS   += third_party/whisper/ggml/src/ggml-cpu/arch/arm/quants.c
    ARCH_CXX_SRCS += third_party/whisper/ggml/src/ggml-cpu/arch/arm/repack.cpp
endif

OS_DEFS := -D_XOPEN_SOURCE=600
OS_LIBS := -lpthread -lm
ifeq ($(HOST_OS),Linux)
    OS_DEFS += -D_GNU_SOURCE
    OS_LIBS += -ldl
else ifeq ($(HOST_OS),Darwin)
    OS_DEFS += -D_DARWIN_C_SOURCE
else ifeq ($(HOST_OS),FreeBSD)
    OS_DEFS := -D_XOPEN_SOURCE=700 -D__BSD_VISIBLE
endif

WHISPER_DIR  := third_party/whisper
WHISPER_INCS := -I$(WHISPER_DIR)/include -I$(WHISPER_DIR)/src -I$(WHISPER_DIR)/ggml/include -I$(WHISPER_DIR)/ggml/src -I$(WHISPER_DIR)/ggml/src/ggml-cpu
WHISPER_DEFS := -DGGML_USE_CPU -DGGML_USE_CPU_REPACK -DGGML_SCHED_MAX_COPIES=4 -DWHISPER_VERSION=\"1.9.6\" $(OS_DEFS)

CFLAGS   ?= -std=c11 -O2 -ffunction-sections -fdata-sections -Wno-deprecated-declarations
CXXFLAGS ?= -std=c++20 -O2 -ffunction-sections -fdata-sections -Wno-deprecated-declarations

BUILD_DIR := build
OBJ_DIR   := $(BUILD_DIR)/obj
TARGET    := $(BUILD_DIR)/blcap

GGML_C_SRCS := \
    $(WHISPER_DIR)/ggml/src/ggml.c \
    $(WHISPER_DIR)/ggml/src/ggml-alloc.c \
    $(WHISPER_DIR)/ggml/src/ggml-quants.c \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/ggml-cpu.c \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/quants.c \
    $(ARCH_C_SRCS)

GGML_CXX_SRCS := \
    $(WHISPER_DIR)/ggml/src/ggml.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-backend.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-backend-meta.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-backend-dl.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-backend-reg.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-opt.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-threading.cpp \
    $(WHISPER_DIR)/ggml/src/gguf.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/ggml-cpu.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/repack.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/hbm.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/traits.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/amx/amx.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/amx/mmq.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/tiled/tiled.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/tiled/tiled-kernel.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/binary-ops.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/unary-ops.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/vec.cpp \
    $(WHISPER_DIR)/ggml/src/ggml-cpu/ops.cpp \
    $(ARCH_CXX_SRCS) \
    $(WHISPER_DIR)/src/whisper.cpp \
    $(WHISPER_DIR)/src/aneforge/whisper-aneforge.cpp

APP_SRCS := src/main.cpp src/os.cpp src/utils.cpp

C_OBJS   := $(patsubst %.c,$(OBJ_DIR)/%.c.o,$(GGML_C_SRCS))
CXX_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.cpp.o,$(GGML_CXX_SRCS) $(APP_SRCS))

.PHONY: all build setup model install uninstall check clean

all: build

build: $(TARGET)

$(OBJ_DIR)/%.c.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(SIMD_FLAGS) $(WHISPER_DEFS) $(WHISPER_INCS) -c $< -o $@

$(OBJ_DIR)/%.cpp.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(SIMD_FLAGS) $(WHISPER_DEFS) $(WHISPER_INCS) -Isrc -c $< -o $@

$(TARGET): $(C_OBJS) $(CXX_OBJS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) $(C_OBJS) $(CXX_OBJS) $(OS_LIBS) -o $(TARGET)

model: build
	./$(TARGET) models download "$(MODEL)"

setup: build
	./$(TARGET) setup --model "$(MODEL)"

install: build
	@mkdir -p "$(PREFIX)/bin"
	install -m 755 "$(TARGET)" "$(PREFIX)/bin/blcap"
	@echo "Installed $(PREFIX)/bin/blcap"

uninstall:
	rm -f "$(PREFIX)/bin/blcap"
	@echo "Removed $(PREFIX)/bin/blcap"

check: build
	./$(TARGET) --check

clean:
	rm -rf "$(BUILD_DIR)" "src/build"
