// Runs on the Mac: c++ -std=c++17 -Isrc test/test_logic.cpp -o /tmp/t && /tmp/t [clip.mjpeg expectedFrames]
#include <cassert>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "logic.h"

int main(int argc, char **argv) {
  auto is = [](const char *a, const char *b) { return !strcmp(a, b); };
  auto part = [](int m) { return daypart(m, 6 * 60 + 30, 21 * 60); };
  assert(is(part(6 * 60 + 29), "night") && is(part(6 * 60 + 30), "morning") && is(part(9 * 60), "day"));
  assert(is(part(15 * 60 + 59), "day") && is(part(16 * 60), "evening") && is(part(21 * 60), "night") && is(part(0), "night"));
  assert(is(daypart(7 * 60, 8 * 60, 19 * 60), "night") && is(daypart(19 * 60, 8 * 60, 19 * 60), "night") && is(daypart(10 * 60, 9 * 60 + 30, 21 * 60), "day"));

  assert(sickToday("1208", "1208") && !sickToday("1208", "1209") && !sickToday("", "") && !sickToday("", "1208"));

  assert(is(weatherKind(73, -2, 50), "snow") && is(weatherKind(61, 5, 50), "rain") && is(weatherKind(3, -5, 45), "wind"));
  assert(is(weatherKind(3, 0, 10), "cold") && is(weatherKind(0, 4.7, 6), "clear"));
  const char *reply = R"({"current_units":{"temperature_2m":"C","weather_code":"wmo code","wind_gusts_10m":"km/h"},)"
                      R"("current":{"time":"2026-12-03T10:45","interval":900,"temperature_2m":-4.7,"weather_code":61,"wind_gusts_10m":6.1}})";
  assert(currentValue(reply, "weather_code") == 61 && currentValue(reply, "temperature_2m") < -4.6 && currentValue(reply, "wind_gusts_10m") > 6);
  assert(std::isnan(currentValue(reply, "rain")) && std::isnan(currentValue("Bad Gateway", "weather_code")));

  // junk, a 7-byte frame, junk, a 4-byte frame, then a frame cut off by the end of the file
  std::vector<int> data = {0x00, 0xFF, 0xD8, 0x11, 0xFF, 0x00, 0xFF, 0xD9, 0x42, 0xFF, 0xD8, 0xFF, 0xD9, 0xFF, 0xD8, 0x01};
  size_t pos = 0;
  auto next = [&] { return pos < data.size() ? data[pos++] : -1; };
  uint8_t out[8];
  assert(nextJpeg(next, out, sizeof out) == 7 && out[2] == 0x11 && out[6] == 0xD9);
  assert(nextJpeg(next, out, sizeof out) == 4);
  assert(nextJpeg(next, out, sizeof out) == 0);
  pos = 0;
  assert(nextJpeg(next, out, 5) == 0);  // frame larger than the buffer is refused, not overrun

  // a 2x1 evening shadow sprite, a flat all-day one, then a sprite whose data is cut off
  const uint8_t lay[] = {3, 0, 4, 1, 2, 0, 1, 0, 0, 4, 10, 20, 30, 200, 100,  5, 0, 6, 0, 7, 0, 8, 0, SPR_FLAT, 15, 1, 2, 3,
                         0, 0, 0, 0, 9, 0, 9, 0, 0, 15, 0, 0, 0, 1, 2};
  Sprite sp[4];
  assert(parseSprites(lay, sizeof lay, 4, sp, 4) == 2 && sp[0].x == 3 && sp[0].y == 260 && sp[0].w == 2 && sp[0].alpha[1] == 100 && sp[1].h == 8);
  assert(parseSprites(lay, sizeof lay, 1, sp, 4) == 1 && sp[0].flags == SPR_FLAT && parseSprites(lay, sizeof lay, 4, sp, 1) == 1);
  auto swap = [](uint16_t v) { return (uint16_t)(v >> 8 | v << 8); };
  Sprite black = {0, 0, 1, 1, 0, 15, 0, 0, 0, nullptr}, glow = {0, 0, 1, 1, SPR_ADD, 15, 255, 255, 255, nullptr};
  assert(tint(swap(0xFFFF), black, 0) == swap(0xFFFF) && tint(swap(0xFFFF), black, 256) == 0);
  assert(swap(tint(swap(0xFFFF), black, 128)) == (16 << 11 | 32 << 5 | 16));
  assert(tint(swap(0x8410), glow, 256) == swap(0xFFFF) && tint(0, glow, 0) == 0);  // ADD stops at white

  if (argc == 3) {
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    static uint8_t frame[32768];
    int frames = 0;
    while (nextJpeg([&] { return fgetc(f); }, frame, sizeof frame)) frames++;
    printf("%s: %d frames\n", argv[1], frames);
    assert(frames == atoi(argv[2]));
  }
  puts("ok");
}
