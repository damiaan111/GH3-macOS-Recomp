# make -C tools/probe   builds build/probe/usbprobe and build/probe/hidprobe
# Needs libusb and hidapi (Homebrew), found through pkg-config.
OUT := ../../build/probe
CFLAGS += -std=c11 -O2 -g -Wall -Wextra

all: $(OUT)/usbprobe $(OUT)/hidprobe

$(OUT)/usbprobe: usbprobe.c probe.h | $(OUT)
	$(CC) $(CFLAGS) $$(pkg-config --cflags libusb-1.0) $< -o $@ $$(pkg-config --libs libusb-1.0)

$(OUT)/hidprobe: hidprobe.c probe.h | $(OUT)
	$(CC) $(CFLAGS) $$(pkg-config --cflags hidapi) $< -o $@ $$(pkg-config --libs hidapi)

$(OUT):
	mkdir -p $@

clean:
	rm -f $(OUT)/usbprobe $(OUT)/hidprobe

.PHONY: all clean
