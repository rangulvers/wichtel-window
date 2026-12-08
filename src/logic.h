#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stddef.h>
#include <stdint.h>

// Which set of scenes plays; at night the screen is dimmed and Lumpy sleeps.
inline const char *daypart(int minuteOfDay, int wake, int sleep) {
  if (minuteOfDay < wake || minuteOfDay >= sleep) return "night";
  return minuteOfDay < 9 * 60 ? "morning" : minuteOfDay < 16 * 60 ? "day" : "evening";
}

// The sick day is kept as its date ("MMDD"), so Lumpy is well again the next morning without anyone switching it off.
inline bool sickToday(const char *sick, const char *today) { return *sick && !strcmp(sick, today); }

// WMO weather code, temperature in C, gusts in km/h -> name of the clip folder
inline const char *weatherKind(int code, float temp, float gust) {
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "snow";
  if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82) || code >= 95) return "rain";
  if (gust >= 40) return "wind";
  return temp <= 0 ? "cold" : "clear";
}

// Number behind "key": in the "current" object of an Open-Meteo reply (the reply repeats the keys in "current_units" first).
inline float currentValue(const char *json, const char *key) {
  char pat[40];
  snprintf(pat, sizeof pat, "\"%s\":", key);
  const char *p = strstr(json, "\"current\":");
  if (p) p = strstr(p, pat);
  return p ? atof(p + strlen(pat)) : NAN;
}

template <typename NextByte>
size_t nextJpeg(NextByte next, uint8_t *out, size_t cap) {
  int b, prev = -1;
  while ((b = next()) >= 0 && !(prev == 0xFF && b == 0xD8)) prev = b;
  if (b < 0 || cap < 2) return 0;
  out[0] = 0xFF;
  out[1] = 0xD8;
  size_t n = 2;
  prev = b;
  while ((b = next()) >= 0) {
    if (n == cap) return 0;
    out[n++] = b;
    if (prev == 0xFF && b == 0xD9) return n;
    prev = b;
  }
  return 0;
}

// A layer file is a list of sprites the firmware lays over every video frame: the presents on the shelf, candle flames,
// the note from the dashboard. Each sprite: x, y, w, h (uint16, low byte first), flags, parts, r, g, b, then w*h alpha
// bytes (none if FLAT). parts: bit 0 morning, 1 day, 2 evening, 3 night.
enum { SPR_ADD = 1, SPR_FLAT = 2, SPR_TWINKLE = 4, SPR_HEAD = 13 };
struct Sprite {
  int x, y, w, h;
  uint8_t flags, parts, r, g, b;
  const uint8_t *alpha;
};

// Sprites of buf that belong to this time of day. A cut-off file ends the list early. Returns how many were written to out.
inline int parseSprites(const uint8_t *buf, size_t len, uint8_t partBit, Sprite *out, int max) {
  int n = 0;
  for (size_t p = 0; p + SPR_HEAD <= len;) {
    const uint8_t *h = buf + p;
    Sprite s = {h[0] | h[1] << 8, h[2] | h[3] << 8, h[4] | h[5] << 8, h[6] | h[7] << 8, h[8], h[9], h[10], h[11], h[12], h + SPR_HEAD};
    p += SPR_HEAD + (s.flags & SPR_FLAT ? 0 : (size_t)s.w * s.h);
    if (p > len) break;
    if ((s.parts & partBit) && n < max) out[n++] = s;
  }
  return n;
}

// One screen pixel (RGB565, bytes swapped as the display wants them) moved towards the sprite colour, or brightened by it (ADD). a: 0..256.
inline uint16_t tint(uint16_t px, const Sprite &s, int a) {
  px = px >> 8 | px << 8;
  int r = px >> 11, g = px >> 5 & 63, b = px & 31, tr = s.r >> 3, tg = s.g >> 2, tb = s.b >> 3;
  if (s.flags & SPR_ADD) {
    r = r + tr * a / 256 > 31 ? 31 : r + tr * a / 256;
    g = g + tg * a / 256 > 63 ? 63 : g + tg * a / 256;
    b = b + tb * a / 256 > 31 ? 31 : b + tb * a / 256;
  } else {
    r += (tr - r) * a / 256;
    g += (tg - g) * a / 256;
    b += (tb - b) * a / 256;
  }
  px = r << 11 | g << 5 | b;
  return px >> 8 | px << 8;
}
