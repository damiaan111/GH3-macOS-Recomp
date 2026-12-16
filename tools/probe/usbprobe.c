// usbprobe: USB devices and raw interrupt IN packets, over libusb.
//   usbprobe                      every device: VID:PID, names, interfaces, endpoints
//   usbprobe --dump VID:PID       packets of its vendor-class interfaces as hex
// Only vendor-class (FF) interfaces are read: macOS has no driver for those,
// so a user process may claim them. Nothing is sent to the device and no
// driver is ever detached. HID devices: use hidprobe.

#include <libusb.h>

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "probe.h"

static volatile sig_atomic_t g_stop = 0;
static void OnSignal(int s) { (void)s; g_stop = 1; }

static const char* ClassName(int c) {
  switch (c) {
    case 0x00: return "per interface";
    case 0x01: return "audio";
    case 0x02: return "CDC";
    case 0x03: return "HID";
    case 0x08: return "mass storage";
    case 0x09: return "hub";
    case 0x0A: return "CDC data";
    case 0x0B: return "smart card";
    case 0x0E: return "video";
    case 0xE0: return "wireless";
    case 0xEF: return "misc";
    case 0xFF: return "vendor";
    default: return "other";
  }
}

// What the XInput family's interface triples are.
static const char* Hint(const struct libusb_interface_descriptor* a) {
  if (a->bInterfaceClass != 0xFF) return "";
  if (a->bInterfaceSubClass == 0x5D) {
    switch (a->bInterfaceProtocol) {
      case 0x01: return "  <- wired XInput (Xbox 360) controller";
      case 0x81: return "  <- Xbox 360 wireless receiver, controller slot";
      case 0x82: return "  <- Xbox 360 wireless receiver, headset";
      case 0x02: return "  <- Xbox 360 extra interface";
      case 0x03: return "  <- Xbox 360 headset";
    }
  }
  if (a->bInterfaceSubClass == 0x47 && a->bInterfaceProtocol == 0xD0)
    return "  <- Xbox One/Series (GIP) controller";
  return "";
}

static void PrintString(libusb_device_handle* h, const char* label, uint8_t index) {
  unsigned char s[256];
  if (h && index && libusb_get_string_descriptor_ascii(h, index, s, sizeof s) > 0)
    printf("    %s: %s\n", label, s);
}

static struct libusb_config_descriptor* Config(libusb_device* d) {
  struct libusb_config_descriptor* cfg = NULL;
  if (libusb_get_active_config_descriptor(d, &cfg) == 0) return cfg;
  // With no driver macOS can leave a device unconfigured.
  if (libusb_get_config_descriptor(d, 0, &cfg) == 0) return cfg;
  return NULL;
}

static void List(libusb_device* d) {
  struct libusb_device_descriptor dd;
  if (libusb_get_device_descriptor(d, &dd) != 0) return;
  printf("%04x:%04x  bus %d address %d  class %02x/%02x/%02x (%s)  bcdDevice %04x\n", dd.idVendor,
         dd.idProduct, libusb_get_bus_number(d), libusb_get_device_address(d), dd.bDeviceClass,
         dd.bDeviceSubClass, dd.bDeviceProtocol, ClassName(dd.bDeviceClass), dd.bcdDevice);
  libusb_device_handle* h = NULL;
  int rc = libusb_open(d, &h);
  if (rc == 0) {
    PrintString(h, "manufacturer", dd.iManufacturer);
    PrintString(h, "product", dd.iProduct);
    libusb_close(h);
  } else {
    printf("    (names unavailable: %s)\n", libusb_error_name(rc));
  }
  struct libusb_config_descriptor* cfg = Config(d);
  if (!cfg) {
    printf("    (no configuration descriptor)\n\n");
    return;
  }
  for (int i = 0; i < cfg->bNumInterfaces; i++) {
    for (int k = 0; k < cfg->interface[i].num_altsetting; k++) {
      const struct libusb_interface_descriptor* a = &cfg->interface[i].altsetting[k];
      printf("    interface %d alt %d: class/sub/proto %02x/%02x/%02x (%s)%s\n",
             a->bInterfaceNumber, a->bAlternateSetting, a->bInterfaceClass, a->bInterfaceSubClass,
             a->bInterfaceProtocol, ClassName(a->bInterfaceClass), Hint(a));
      for (int e = 0; e < a->bNumEndpoints; e++) {
        static const char* kType[] = {"control", "isochronous", "bulk", "interrupt"};
        const struct libusb_endpoint_descriptor* ep = &a->endpoint[e];
        printf("        endpoint %02x: %s %s, max packet %d, interval %d\n", ep->bEndpointAddress,
               kType[ep->bmAttributes & 3], ep->bEndpointAddress & 0x80 ? "IN" : "OUT",
               ep->wMaxPacketSize, ep->bInterval);
      }
    }
  }
  libusb_free_config_descriptor(cfg);
  printf("\n");
}

typedef struct {
  int iface;
  uint8_t ep;
  int size;
  int active;
  struct libusb_transfer* t;
  ProbeView view;
} Reader;

static void LIBUSB_CALL OnPacket(struct libusb_transfer* t) {
  Reader* r = t->user_data;
  if (t->status == LIBUSB_TRANSFER_COMPLETED) {
    char tag[32];
    snprintf(tag, sizeof tag, "if%d ep%02x", r->iface, r->ep);
    ProbePrint(&r->view, tag, t->buffer, t->actual_length);
  } else if (t->status != LIBUSB_TRANSFER_TIMED_OUT) {
    if (t->status != LIBUSB_TRANSFER_CANCELLED)
      fprintf(stderr, "interface %d: read ended (%s)\n", r->iface,
              t->status == LIBUSB_TRANSFER_NO_DEVICE ? "unplugged" : "transfer error");
    r->active = 0;
    return;
  }
  if (g_stop || libusb_submit_transfer(t) != 0) r->active = 0;
}

static int Dump(libusb_context* ctx, libusb_device* d, const ProbeOptions* opt, int only_iface) {
  struct libusb_config_descriptor* cfg = Config(d);
  if (!cfg) {
    fprintf(stderr, "no configuration descriptor\n");
    return 1;
  }
  enum { kMax = 16 };
  static Reader rd[kMax];
  int n = 0;
  for (int i = 0; i < cfg->bNumInterfaces; i++) {
    if (cfg->interface[i].num_altsetting < 1) continue;
    const struct libusb_interface_descriptor* a = &cfg->interface[i].altsetting[0];
    if (only_iface >= 0 && a->bInterfaceNumber != only_iface) continue;
    if (a->bInterfaceClass != 0xFF) {
      fprintf(stderr, "interface %d: class %02x (%s), skipped (only vendor class is read)\n",
              a->bInterfaceNumber, a->bInterfaceClass, ClassName(a->bInterfaceClass));
      continue;
    }
    for (int e = 0; e < a->bNumEndpoints && n < kMax; e++) {
      const struct libusb_endpoint_descriptor* ep = &a->endpoint[e];
      if ((ep->bmAttributes & 3) != LIBUSB_TRANSFER_TYPE_INTERRUPT ||
          !(ep->bEndpointAddress & LIBUSB_ENDPOINT_IN))
        continue;
      rd[n].iface = a->bInterfaceNumber;
      rd[n].ep = ep->bEndpointAddress;
      rd[n].size = ep->wMaxPacketSize & 0x7FF;
      rd[n].view.opt = opt;
      n++;
    }
  }
  libusb_free_config_descriptor(cfg);
  if (!n) {
    fprintf(stderr, "no vendor-class interface with an interrupt IN endpoint: try hidprobe\n");
    return 1;
  }
  libusb_device_handle* h = NULL;
  int rc = libusb_open(d, &h);
  if (rc != 0) {
    fprintf(stderr, "cannot open: %s\n", libusb_error_name(rc));
    return 1;
  }
  int config = 0;
  if (libusb_get_configuration(h, &config) == 0 && config == 0) libusb_set_configuration(h, 1);
  int started = 0, last = -1;
  for (int i = 0; i < n; i++) {
    if (rd[i].iface != last) {
      rc = libusb_claim_interface(h, rd[i].iface);
      if (rc != 0) {
        fprintf(stderr, "interface %d is in use (%s): quit Steam, the game and other readers\n",
                rd[i].iface, libusb_error_name(rc));
        continue;
      }
      last = rd[i].iface;
    }
    unsigned char* buf = malloc((size_t)rd[i].size);
    rd[i].t = libusb_alloc_transfer(0);
    if (!buf || !rd[i].t) {
      free(buf);
      continue;
    }
    libusb_fill_interrupt_transfer(rd[i].t, h, rd[i].ep, buf, rd[i].size, OnPacket, &rd[i], 250);
    rd[i].t->flags = LIBUSB_TRANSFER_FREE_BUFFER;
    if ((rc = libusb_submit_transfer(rd[i].t)) != 0) {
      fprintf(stderr, "interface %d: %s\n", rd[i].iface, libusb_error_name(rc));
      continue;
    }
    rd[i].active = 1;
    started++;
    fprintf(stderr, "reading interface %d, endpoint %02x\n", rd[i].iface, rd[i].ep);
  }
  if (started) fprintf(stderr, "press one button at a time. Ctrl-C stops.\n");
  const time_t end = opt->seconds > 0 ? time(NULL) + opt->seconds : 0;
  for (;;) {
    if (end && time(NULL) >= end) g_stop = 1;
    int active = 0;
    for (int i = 0; i < n; i++) active += rd[i].active;
    if (!active) break;
    struct timeval tv = {0, 100000};
    libusb_handle_events_timeout_completed(ctx, &tv, NULL);
  }
  for (int i = 0; i < n; i++)
    if (rd[i].t) libusb_free_transfer(rd[i].t);
  libusb_close(h);  // releases the interfaces
  return started ? 0 : 1;
}

int main(int argc, char** argv) {
  ProbeOptions opt = {0};
  int iface = -1;
  if (!ProbeParse(argc, argv, &opt, &iface)) {
    fprintf(stderr,
            "usage: usbprobe [--dump VID:PID [--iface N] [--all] [--ignore LIST] [--seconds N]]\n"
            "  --iface N      only interface N\n"
            "  --all          print repeated packets too (default: only changes)\n"
            "  --ignore LIST  bytes that do not count as a change, e.g. 3,10-13\n"
            "  --seconds N    stop after N seconds (default: Ctrl-C)\n");
    return 2;
  }
  signal(SIGINT, OnSignal);
  signal(SIGTERM, OnSignal);
  libusb_context* ctx = NULL;
  int rc = libusb_init_context(&ctx, NULL, 0);
  if (rc != 0) {
    fprintf(stderr, "libusb: %s\n", libusb_error_name(rc));
    return 1;
  }
  libusb_device** list = NULL;
  ssize_t count = libusb_get_device_list(ctx, &list);
  int result = 0;
  if (!opt.dump) {
    for (ssize_t i = 0; i < count; i++) List(list[i]);
    printf("%zd devices\n", count);
  } else {
    libusb_device* found = NULL;
    for (ssize_t i = 0; i < count && !found; i++) {
      struct libusb_device_descriptor dd;
      if (libusb_get_device_descriptor(list[i], &dd) == 0 && dd.idVendor == opt.vid &&
          dd.idProduct == opt.pid)
        found = list[i];
    }
    if (found) {
      result = Dump(ctx, found, &opt, iface);
    } else {
      fprintf(stderr, "no device %04x:%04x\n", opt.vid, opt.pid);
      result = 1;
    }
  }
  if (list) libusb_free_device_list(list, 1);
  libusb_exit(ctx);
  return result;
}
