CXX      ?= $(shell command -v g++ >/dev/null 2>&1 && echo g++ || echo clang++)
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra
PREFIX   ?= $(HOME)/.local
MODEL    ?= base

SRC_DIR   := src
BUILD_DIR := build
TARGET    := $(BUILD_DIR)/blcap
SRCS      := $(SRC_DIR)/main.cpp $(SRC_DIR)/os.cpp $(SRC_DIR)/utils.cpp
HEADERS   := $(SRC_DIR)/mystl.hpp $(SRC_DIR)/os.hpp $(SRC_DIR)/utils.hpp

WHISPER_DIR := whisper.cpp
WHISPER_BIN := $(WHISPER_DIR)/build/bin/whisper-cli

.PHONY: all build setup whisper model install uninstall check clean

all: build

build: $(TARGET)

$(TARGET): $(SRCS) $(HEADERS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -DBLCAP_SOURCE_DIR=\"$(CURDIR)\" $(SRCS) -o $(TARGET)

whisper:
	@if [ ! -f "$(WHISPER_DIR)/CMakeLists.txt" ]; then \
		echo "Cloning whisper.cpp..."; \
		rm -rf "$(WHISPER_DIR)"; \
		git clone --depth 1 https://github.com/ggml-org/whisper.cpp.git "$(WHISPER_DIR)"; \
	fi
	@if [ ! -x "$(WHISPER_BIN)" ]; then \
		echo "Building whisper.cpp (Release)..."; \
		cmake -B "$(WHISPER_DIR)/build" -S "$(WHISPER_DIR)" -DCMAKE_BUILD_TYPE=Release; \
		cmake --build "$(WHISPER_DIR)/build" --config Release -j; \
	else \
		echo "whisper-cli already built at $(WHISPER_BIN)"; \
	fi

model:
	bash ./download-ggml-model.sh "$(MODEL)"

setup: whisper model build
	@echo ""
	@echo "Build & model setup complete! Run 'make install' to link 'blcap' into $(PREFIX)/bin."

install: build
	@mkdir -p "$(PREFIX)/bin"
	ln -sf "$(CURDIR)/$(TARGET)" "$(PREFIX)/bin/blcap"
	@echo "Installed symlink: $(PREFIX)/bin/blcap -> $(CURDIR)/$(TARGET)"

uninstall:
	rm -f "$(PREFIX)/bin/blcap"
	@echo "Removed $(PREFIX)/bin/blcap"

check: build
	./$(TARGET) --check

clean:
	rm -rf "$(BUILD_DIR)" "$(SRC_DIR)/build"
