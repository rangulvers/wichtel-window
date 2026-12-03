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
