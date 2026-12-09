# Makefile for Navi24GPU.kext v0.1.0 (macOS Tahoe Lilu plugin)
ROOT      := /Users/pangqingyu/workspace/z16-hackintosh
MKSDK     := $(ROOT)/Radeonized-src/third_party/MacKernelSDK
LILU      := $(ROOT)/Radeonized-src/third_party/Lilu/Lilu
FW_DIR    := $(ROOT)/navi24-macos/firmware/amd-fw
BUILD     := $(ROOT)/navi24-macos/build/plugin
OUT       := $(BUILD)/out

SDK   := $(shell xcrun --show-sdk-path 2>/dev/null)
ARCH  := -arch x86_64
MINOS := -mmacosx-version-min=13.0
CC    := xcrun clang
CXX   := xcrun clang++

PRODUCT   := Navi24GPU
BUNDLE_ID := com.z16.Navi24GPU
VER       := 0.1.50

DEFS := -DPRODUCT_NAME=$(PRODUCT) -DMODULE_VERSION=$(VER) -DPLUGIN_VERSION='"$(VER)"'

KEXT_CFLAGS := $(ARCH) $(MINOS) -isysroot $(SDK) -nostdinc \
               -std=gnu11 -O2 -fno-strict-aliasing -fwrapv -mkernel \
               -fno-builtin -fno-common -fno-stack-protector -fno-omit-frame-pointer \
               -Wframe-larger-than=1024 \
               -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
               -I$(MKSDK)/Headers $(DEFS) -Wall -Wextra -Werror

KEXT_CXXFLAGS := $(ARCH) $(MINOS) -isysroot $(SDK) -nostdinc \
                 -std=gnu++17 -O2 -fno-strict-aliasing -mkernel -fapple-kext -fno-rtti \
                 -fno-exceptions -fno-builtin -fno-common -fno-stack-protector \
                 -Wframe-larger-than=1024 \
                 -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
                 -I$(MKSDK)/Headers -isystem $(LILU) $(DEFS) -Wall

OBJS := $(BUILD)/kern_start.o $(BUILD)/plugin_start.o $(BUILD)/kmod_info.o $(BUILD)/fw_blobs.o
KEXT := $(OUT)/$(PRODUCT).kext
BIN  := $(KEXT)/Contents/MacOS/$(PRODUCT)

.PHONY: all hosttest kext clean

all: hosttest kext

hosttest: hosttest.c n24_fwhdr.h
	@mkdir -p $(OUT)
	@$(CC) -std=gnu11 -O1 -g -Wall -Wextra -Werror -DN24_FW_DIR='"$(FW_DIR)"' hosttest.c -o $(OUT)/hosttest
	@$(OUT)/hosttest

$(BUILD)/kern_start.o: kern_start.cpp n24_fwhdr.h
	@mkdir -p $(BUILD)
	@$(CXX) $(KEXT_CXXFLAGS) -Werror -c $< -o $@

$(BUILD)/plugin_start.o: $(LILU)/Library/plugin_start.cpp
	@mkdir -p $(BUILD)
	@$(CXX) $(KEXT_CXXFLAGS) -c $< -o $@

$(BUILD)/kmod_info.o: kmod_info.c
	@mkdir -p $(BUILD)
	@$(CC) $(KEXT_CFLAGS) -c $< -o $@

$(BUILD)/fw_blobs.o: fw_blobs.S
	@mkdir -p $(BUILD)
	@$(CC) $(ARCH) $(MINOS) -isysroot $(SDK) -x assembler-with-cpp -I$(FW_DIR) -I$(ROOT)/navi24-macos/firmware -c $< -o $@

kext: hosttest $(OBJS) Info.plist
	@rm -rf $(KEXT)
	@mkdir -p $(dir $(BIN))
	@sed -e 's/$$(EXECUTABLE_NAME)/$(PRODUCT)/g' \
	     -e 's/$$(PRODUCT_NAME)/$(PRODUCT)/g' \
	     -e 's/$$(PRODUCT_BUNDLE_IDENTIFIER)/$(BUNDLE_ID)/g' \
	     -e 's/$$(MODULE_VERSION)/$(VER)/g' Info.plist > $(KEXT)/Contents/Info.plist
	@plutil -lint -s $(KEXT)/Contents/Info.plist
	@$(CXX) $(ARCH) $(MINOS) -isysroot $(SDK) -nostdlib -Xlinker -kext \
	    -L$(MKSDK)/Library/x86_64 $(OBJS) -lkmod -o $(BIN)
	@if nm -u $(BIN) | grep -E 'bg_|n24_|Navi24'; then \
	    echo "FAIL: unresolved internal symbol"; rm -f $(BIN); exit 1; \
	fi
	@codesign --force --sign - $(KEXT)
	@echo "BUILT $(KEXT) ($$(du -sh $(KEXT) | awk '{print $$1}'))"

clean:
	rm -rf $(BUILD)
