// hidprobe: HID devices and their raw input reports, over hidapi.
//   hidprobe                      every HID device: VID:PID, names, usage page/usage
//   hidprobe --dump VID:PID       input reports as hex, with what changed per report
// Opened shared (not exclusive) and read only. Keyboards and mice are listed
// but never dumped. Vendor-class USB devices are not HID: use usbprobe.

#include <hidapi.h>
#include <hidapi_darwin.h>

#include <signal.h>
#include <time.h>
#include <wchar.h>

#include "probe.h"

static volatile sig_atomic_t g_stop = 0;
static void OnSignal(int s) { (void)s; g_stop = 1; }

static const char* UsageName(unsigned short page, unsigned short usage) {
  if (page == 0x01) {
    switch (usage) {
      case 0x01: return "pointer";
      case 0x02: return "mouse";
      case 0x04: return "joystick";
      case 0x05: return "gamepad";
      case 0x06: return "keyboard";
      case 0x07: return "keypad";
      case 0x08: return "multi-axis controller";
      case 0x80: return "system control";
    }
    return "generic desktop";
  }
  if (page == 0x0C) return "consumer control";
  if (page == 0x0D) return "digitizer";
  if (page >= 0xFF00) return "vendor defined";
  return "other";
}

// A keyboard, keypad, mouse or pointer collection.
static bool Typing(const struct hid_device_info* d) {
  return d->usage_page == 0x01 &&
         (d->usage == 0x01 || d->usage == 0x02 || d->usage == 0x06 || d->usage == 0x07);
}

static const char* BusName(hid_bus_type b) {
  switch (b) {
    case HID_API_BUS_USB: return "USB";
    case HID_API_BUS_BLUETOOTH: return "Bluetooth";
    case HID_API_BUS_I2C: return "I2C";
    case HID_API_BUS_SPI: return "SPI";
    default: return "other bus";
  }
}

static void List(const struct hid_device_info* all) {
  int n = 0;
  for (const struct hid_device_info* d = all; d; d = d->next, n++) {
    printf("%04x:%04x  usage %04x/%04x (%s)  interface %d  %s  release %04x\n", d->vendor_id,
           d->product_id, d->usage_page, d->usage, UsageName(d->usage_page, d->usage),
           d->interface_number, BusName(d->bus_type), d->release_number);
    printf("    %ls / %ls\n",
           d->manufacturer_string && *d->manufacturer_string ? d->manufacturer_string : L"-",
           d->product_string && *d->product_string ? d->product_string : L"-");
  }
  printf("%d HID collections\n", n);
}

static int Dump(const struct hid_device_info* all, const ProbeOptions* opt, int iface) {
  // A device with a typing collection can have others on the same path.
  const struct hid_device_info* pick = NULL;
  bool seen = false;
  for (const struct hid_device_info* d = all; d; d = d->next) {
    if (d->vendor_id != opt->vid || d->product_id != opt->pid) continue;
    if (iface >= 0 && d->interface_number != iface) continue;
    seen = true;
    bool typing = false;
    for (const struct hid_device_info* e = all; e; e = e->next)
      if (!strcmp(e->path, d->path) && Typing(e)) typing = true;
    if (typing) continue;
    const bool pad = d->usage_page == 0x01 && (d->usage == 0x04 || d->usage == 0x05);
    if (!pick || pad) pick = d;
    if (pad) break;
  }
  if (!pick) {
    fprintf(stderr, seen ? "%04x:%04x is a keyboard or mouse: not dumped\n"
                         : "no HID device %04x:%04x (vendor-class USB? try usbprobe)\n",
            opt->vid, opt->pid);
    return 1;
  }
  hid_darwin_set_open_exclusive(0);
  hid_device* h = hid_open_path(pick->path);
  if (!h) {
    fprintf(stderr, "cannot open: %ls\n", hid_error(NULL));
    return 1;
  }
  unsigned char desc[HID_API_MAX_REPORT_DESCRIPTOR_SIZE];
  int dn = hid_get_report_descriptor(h, desc, sizeof desc);
  if (dn > 0) {
    printf("report descriptor, %d bytes:", dn);
    for (int i = 0; i < dn; i++) printf("%s%02x", i % 32 ? " " : "\n  ", desc[i]);
    printf("\n");
  }
  // Byte 0 is the report id only if the descriptor has report ids (item 85).
  bool ids = false;
  for (int i = 0; i < dn;) {
    const int tag = desc[i];
    if (tag == 0x85) ids = true;
    i += tag == 0xFE && i + 1 < dn ? 3 + desc[i + 1] : 1 + ((tag & 3) == 3 ? 4 : tag & 3);
  }
  printf("reading usage %04x/%04x (%s), %s\n", pick->usage_page, pick->usage,
         UsageName(pick->usage_page, pick->usage),
         ids ? "byte 0 is the report id" : "no report ids");
  fprintf(stderr, "press one button at a time. Ctrl-C stops.\n");
  fflush(stdout);
  static ProbeView views[256];
  const time_t end = opt->seconds > 0 ? time(NULL) + opt->seconds : 0;
  int result = 0;
  while (!g_stop && (!end || time(NULL) < end)) {
    unsigned char buf[kProbeMax];
    const int n = hid_read_timeout(h, buf, sizeof buf, 250);
    if (n < 0) {
      fprintf(stderr, "read failed (unplugged?): %ls\n", hid_error(h));
      result = 1;
      break;
    }
    if (n == 0) continue;
    ProbeView* v = &views[ids ? buf[0] : 0];
    v->opt = opt;
    char tag[16];
    snprintf(tag, sizeof tag, "id %02x", ids ? buf[0] : 0);
    ProbePrint(v, tag, buf, n);
  }
  hid_close(h);
  return result;
}

int main(int argc, char** argv) {
  ProbeOptions opt = {0};
  int iface = -1;
  if (!ProbeParse(argc, argv, &opt, &iface)) {
    fprintf(stderr,
            "usage: hidprobe [--dump VID:PID [--iface N] [--all] [--ignore LIST] [--seconds N]]\n"
            "  --iface N      only USB interface N\n"
            "  --all          print repeated reports too (default: only changes)\n"
            "  --ignore LIST  bytes that do not count as a change, e.g. 3,10-13 (tilt sensors)\n"
            "  --seconds N    stop after N seconds (default: Ctrl-C)\n");
    return 2;
  }
  signal(SIGINT, OnSignal);
  signal(SIGTERM, OnSignal);
  if (hid_init() != 0) {
    fprintf(stderr, "hidapi: %ls\n", hid_error(NULL));
    return 1;
  }
  struct hid_device_info* all = hid_enumerate(0, 0);
  int result = 0;
  if (opt.dump) result = Dump(all, &opt, iface);
  else List(all);
  hid_free_enumeration(all);
  hid_exit();
  return result;
}
