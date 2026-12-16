// Shared by usbprobe and hidprobe: the options and the hex view that marks
// what changed since the previous report.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

enum { kProbeMax = 1024 };

typedef struct {
  bool dump;
  uint16_t vid, pid;
  bool all;                   // print unchanged reports too
  int seconds;                // 0: until Ctrl-C
  bool ignore[kProbeMax];     // bytes that do not count as a change
} ProbeOptions;

// One stream of reports (an endpoint, or a HID report id).
typedef struct {
  const ProbeOptions* opt;
  uint8_t last[kProbeMax];
  int n;  // 0: nothing seen yet
} ProbeView;

static inline bool ProbeParseIgnore(const char* s, bool* out) {
  while (*s) {
    char* end;
    long a = strtol(s, &end, 10), b = a;
    if (end == s) return false;
    if (*end == '-') {
      s = end + 1;
      b = strtol(s, &end, 10);
      if (end == s) return false;
    }
    if (a < 0 || b < a || b >= kProbeMax) return false;
    for (long i = a; i <= b; i++) out[i] = true;
    if (*end == ',') end++;
    else if (*end) return false;
    s = end;
  }
  return true;
}

// False: wrong usage. `iface` gets --iface's number.
static inline bool ProbeParse(int argc, char** argv, ProbeOptions* o, int* iface) {
  for (int i = 1; i < argc; i++) {
    const char* a = argv[i];
    const char* v = i + 1 < argc ? argv[i + 1] : NULL;
    if (!strcmp(a, "--all")) {
      o->all = true;
    } else if (!strcmp(a, "--dump") && v) {
      unsigned vid, pid;
      char extra;
      if (sscanf(v, "%4x:%4x%c", &vid, &pid, &extra) != 2) return false;
      o->vid = (uint16_t)vid;
      o->pid = (uint16_t)pid;
      o->dump = true;
      i++;
    } else if (!strcmp(a, "--iface") && v) {
      *iface = atoi(v);
      i++;
    } else if (!strcmp(a, "--seconds") && v) {
      o->seconds = atoi(v);
      i++;
    } else if (!strcmp(a, "--ignore") && v) {
      if (!ProbeParseIgnore(v, o->ignore)) return false;
      i++;
    } else {
      return false;
    }
  }
  return true;
}

// Prints a report if it differs from the previous one: the bytes as hex
// with the changed ones in [brackets] (and in colour on a terminal), then
// per changed byte the old and new value and the bits that went on or off.
static inline void ProbePrint(ProbeView* v, const char* tag, const uint8_t* d, int n) {
  if (n <= 0) return;
  if (n > kProbeMax) n = kProbeMax;
  const bool first = v->n == 0;
  bool changed = first || n != v->n;
  for (int i = 0; i < n && i < v->n; i++)
    if (d[i] != v->last[i] && !v->opt->ignore[i]) changed = true;
  if (changed || v->opt->all) {
    const bool color = isatty(STDOUT_FILENO);
    struct timeval tv;
    gettimeofday(&tv, NULL);
    printf("%02ld.%03d %s len %d:", (long)(tv.tv_sec % 60), (int)(tv.tv_usec / 1000), tag, n);
    for (int i = 0; i < n; i++) {
      const bool diff = !first && (i >= v->n || d[i] != v->last[i]) && !v->opt->ignore[i];
      if (diff) printf(color ? " \033[1;33m[%02x]\033[0m" : " [%02x]", d[i]);
      else printf(" %02x", d[i]);
    }
    printf("\n");
    for (int i = 0; !first && i < n && i < v->n; i++) {
      const uint8_t x = d[i] ^ v->last[i];
      if (!x || v->opt->ignore[i]) continue;
      printf("       byte %d: %02x -> %02x ", i, v->last[i], d[i]);
      for (int b = 0; b < 8; b++)
        if (x >> b & 1) printf(" bit%d %s", b, d[i] >> b & 1 ? "on" : "off");
      printf("\n");
    }
    fflush(stdout);
  }
  memcpy(v->last, d, (size_t)n);
  v->n = n;
}
