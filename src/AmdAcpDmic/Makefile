ROOT      := /Users/pangqingyu/workspace/z16-hackintosh
MKSDK     := $(ROOT)/Radeonized-src/third_party/MacKernelSDK
BUILD     := $(ROOT)/acp-dmic-macos/build
OUT       := $(BUILD)/out

SDK   := $(shell xcrun --show-sdk-path 2>/dev/null)
ARCH  := -arch x86_64
MINOS := -mmacosx-version-min=13.0
CC    := xcrun clang
CXX   := xcrun clang++

PRODUCT   := AmdAcpDmic
BUNDLE_ID := com.z16.AmdAcpDmic
VER       := 0.1.1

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
                 -isystem $(MKSDK)/Headers $(DEFS) -Wall -Wextra -Wno-deprecated-declarations -Wno-#warnings -Werror

OBJS := $(BUILD)/AmdAcpDmic.o $(BUILD)/kmod_info.o
KEXT := $(OUT)/$(PRODUCT).kext
BIN  := $(KEXT)/Contents/MacOS/$(PRODUCT)

.PHONY: all clean

all: $(KEXT)

$(BUILD)/AmdAcpDmic.o: AmdAcpDmic.cpp acp6x_regs.h
	@mkdir -p $(BUILD)
	@$(CXX) $(KEXT_CXXFLAGS) -c $< -o $@

$(BUILD)/kmod_info.o: kmod_info.c
	@mkdir -p $(BUILD)
	@$(CC) $(KEXT_CFLAGS) -c $< -o $@

$(KEXT): $(OBJS) Info.plist
	@rm -rf $(KEXT)
	@mkdir -p $(dir $(BIN))
	@sed -e 's/$$(EXECUTABLE_NAME)/$(PRODUCT)/g' \
	     -e 's/$$(PRODUCT_NAME)/$(PRODUCT)/g' \
	     -e 's/$$(PRODUCT_BUNDLE_IDENTIFIER)/$(BUNDLE_ID)/g' \
	     -e 's/$$(MODULE_VERSION)/$(VER)/g' Info.plist > $(KEXT)/Contents/Info.plist
	@plutil -lint -s $(KEXT)/Contents/Info.plist
	@$(CXX) $(ARCH) $(MINOS) -isysroot $(SDK) -nostdlib -Xlinker -kext \
	    -L$(MKSDK)/Library/x86_64 $(OBJS) -lkmod -o $(BIN)
	@codesign --force --sign - $(KEXT)
	@echo "BUILT $(KEXT) ($$(du -sh $(KEXT) | awk '{print $$1}'))"

clean:
	rm -rf $(BUILD)
