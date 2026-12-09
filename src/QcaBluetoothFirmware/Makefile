ROOT      := /Users/pangqingyu/workspace/z16-hackintosh
MKSDK     := $(ROOT)/Radeonized-src/third_party/MacKernelSDK
FW_DIR    := $(ROOT)/qca-bt-macos/fw
BUILD     := $(ROOT)/qca-bt-macos/build/QcaBluetoothFirmware
OUT       := $(BUILD)/out

SDK   := $(shell xcrun --show-sdk-path 2>/dev/null)
ARCH  := -arch x86_64
MINOS := -mmacosx-version-min=12.0
CC    := xcrun clang
CXX   := xcrun clang++

PRODUCT := QcaBluetoothFirmware

KEXT_CFLAGS := $(ARCH) $(MINOS) -isysroot $(SDK) -nostdinc \
               -std=gnu11 -O2 -fno-strict-aliasing -fwrapv -mkernel \
               -fno-builtin -fno-common -fno-stack-protector -fno-omit-frame-pointer \
               -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
               -I$(MKSDK)/Headers -Wall

KEXT_CXXFLAGS := $(ARCH) $(MINOS) -isysroot $(SDK) -nostdinc \
                 -std=gnu++17 -O2 -fno-strict-aliasing -mkernel -fapple-kext -fno-rtti \
                 -fno-exceptions -fno-builtin -fno-common -fno-stack-protector \
                 -DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
                 -I$(MKSDK)/Headers -Wall -Werror

OBJS := $(BUILD)/QcaBluetoothFirmware.o $(BUILD)/qca_fw_blobs.o $(BUILD)/kmod_info.o
KEXT := $(OUT)/$(PRODUCT).kext
BIN  := $(KEXT)/Contents/MacOS/$(PRODUCT)

all: $(KEXT)

$(BUILD)/QcaBluetoothFirmware.o: QcaBluetoothFirmware.cpp
	@mkdir -p $(BUILD)
	@$(CXX) $(KEXT_CXXFLAGS) -c $< -o $@

$(BUILD)/qca_fw_blobs.o: qca_fw_blobs.S
	@mkdir -p $(BUILD)
	@$(CC) $(ARCH) $(MINOS) -isysroot $(SDK) -x assembler-with-cpp -I$(FW_DIR) -c $< -o $@

$(BUILD)/kmod_info.o: kmod_info.c
	@mkdir -p $(BUILD)
	@$(CC) $(KEXT_CFLAGS) -c $< -o $@

$(KEXT): $(OBJS) Info.plist
	@rm -rf $(KEXT)
	@mkdir -p $(dir $(BIN))
	@cp Info.plist $(KEXT)/Contents/Info.plist
	@plutil -lint -s $(KEXT)/Contents/Info.plist
	@$(CXX) $(ARCH) $(MINOS) -isysroot $(SDK) -nostdlib -Xlinker -kext \
	    -L$(MKSDK)/Library/x86_64 $(OBJS) -lkmod -o $(BIN)
	@codesign --force --sign - $(KEXT)
	@echo "BUILT $(KEXT) ($$(du -sh $(KEXT) | awk '{print $$1}'))"
