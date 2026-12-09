ROOT      := /Users/pangqingyu/workspace/z16-hackintosh
MKSDK     := $(ROOT)/Radeonized-src/third_party/MacKernelSDK
LILU      := $(ROOT)/Radeonized-src/third_party/Lilu/Lilu
BUILD     := $(ROOT)/qca-bt-macos/build/BlueToolFixup
OUT       := $(BUILD)/out

SDK   := $(shell xcrun --show-sdk-path 2>/dev/null)
ARCH  := -arch x86_64
MINOS := -mmacosx-version-min=12.0
CC    := xcrun clang
CXX   := xcrun clang++

PRODUCT   := BlueToolFixup
BUNDLE_ID := as.acidanthera.BrcmPatchRAM.BlueToolFixup
VER       := 2.7.2

DEFS := -DPRODUCT_NAME=$(PRODUCT) -DMODULE_VERSION=$(VER) -DLILU_CUSTOM_IOKIT_INIT

KEXT_CFLAGS := $(ARCH) $(MINOS) -isysroot $(SDK) -nostdinc \
               -std=gnu11 -O2 -fno-strict-aliasing -fwrapv -mkernel \
               -fno-builtin -fno-common -fno-stack-protector -fno-omit-frame-pointer \
               -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
               -I$(MKSDK)/Headers $(DEFS) -Wall

KEXT_CXXFLAGS := $(ARCH) $(MINOS) -isysroot $(SDK) -nostdinc \
                 -std=gnu++17 -O2 -fno-strict-aliasing -mkernel -fapple-kext -fno-rtti \
                 -fno-exceptions -fno-builtin -fno-common -fno-stack-protector \
                 -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
                 -I$(MKSDK)/Headers -isystem $(LILU) $(DEFS) -Wall

OBJS := $(BUILD)/BlueToolFixup.o $(BUILD)/plugin_start.o $(BUILD)/kmod_info.o
KEXT := $(OUT)/$(PRODUCT).kext
BIN  := $(KEXT)/Contents/MacOS/$(PRODUCT)

all: $(KEXT)

$(BUILD)/BlueToolFixup.o: BlueToolFixup.cpp
	@mkdir -p $(BUILD)
	@$(CXX) $(KEXT_CXXFLAGS) -c $< -o $@

$(BUILD)/plugin_start.o: $(LILU)/Library/plugin_start.cpp
	@mkdir -p $(BUILD)
	@$(CXX) $(KEXT_CXXFLAGS) -c $< -o $@

$(BUILD)/kmod_info.o: kmod_info.c
	@mkdir -p $(BUILD)
	@$(CC) $(KEXT_CFLAGS) -c $< -o $@

$(KEXT): $(OBJS) Info.plist
	@rm -rf $(KEXT)
	@mkdir -p $(dir $(BIN))
	@sed -e 's/$$(DEVELOPMENT_LANGUAGE)/en/g' \
	     -e 's/$$(EXECUTABLE_NAME)/$(PRODUCT)/g' \
	     -e 's/$$(PRODUCT_NAME:rfc1034identifier)/$(PRODUCT)/g' \
	     -e 's/$$(PRODUCT_NAME)/$(PRODUCT)/g' \
	     -e 's/$$(PRODUCT_BUNDLE_IDENTIFIER)/$(BUNDLE_ID)/g' \
	     -e 's/$$(MODULE_VERSION)/$(VER)/g' Info.plist > $(KEXT)/Contents/Info.plist
	@plutil -lint -s $(KEXT)/Contents/Info.plist
	@$(CXX) $(ARCH) $(MINOS) -isysroot $(SDK) -nostdlib -Xlinker -kext \
	    -L$(MKSDK)/Library/x86_64 $(OBJS) -lkmod -o $(BIN)
	@codesign --force --sign - $(KEXT)
	@echo "BUILT $(KEXT)"
