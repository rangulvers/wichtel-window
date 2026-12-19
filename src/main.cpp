#include <Arduino.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <JPEGDEC.h>
#include <SD.h>
#include <TFT_eSPI.h>
#include <WebServer.h>
#include <WiFi.h>

#include "logic.h"
#include "page.h"

const int PIN_BL = 21, PIN_SD_CS = 5;
const int PIN_MOTION = 27;  // connector CN1; HIGH = motion (PIR or radar module)
const int ROTATION = 0;     // set to 2 if the picture is upside down
const uint32_t FRAME_MS = 100;  // must match the fps in tools/convert.sh
const char *TZ = "CET-1CEST,M3.5.0,M10.5.0/3";
const size_t FRAME_MAX = 32768;
// Heppenheim (Bergstrasse). Plain http: the answer is public and this keeps TLS out of the firmware.
const char *WEATHER_URL = "http://api.open-meteo.com/v1/forecast?latitude=49.64&longitude=8.64&current=temperature_2m,weather_code,wind_gusts_10m";

TFT_eSPI tft;
JPEGDEC jpeg;
File clip;
uint8_t *frame;
uint8_t chunk[4096];
size_t chunkLen, chunkPos;
int brightness;
uint32_t nextEventAt, motionQuietUntil, weatherAt, motionSeenAt;
const char *weather = "clear";  // as fetched; effectiveWeather() applies the dashboard override

// Changed from the dashboard, kept in /settings.txt on the card. Times are minutes after midnight.
struct {
  int brightDay = 255, brightNight = 40, wake = 6 * 60 + 30, sleep = 21 * 60, eventMin = 3, eventMax = 15;
  bool motion = true;
  bool off = false;  // away: screen dark, no surprises, until switched back on
  String weather;    // empty = from Heppenheim
  String day;        // "MMDD" to pretend it is that date, empty = today
  String birthdays;  // "MMDD,MMDD": the cake stands on the table on these dates
  String sick;       // "MMDD": on that date Lumpy stays in bed, clips from /sick
} cfg;
WebServer server(80);
bool serverUp, otaUp, uploaded;
File incoming;
String nowPlaying, requested;  // requested: clip chosen with "Play now"
const char *requestedWhy = "play-dashboard";
String nextClip, nextFor;      // the surprise that plays at nextEventAt, and the base() it was picked for
// Sprites laid over every frame (format in logic.h): today's /days/MMDD.lay, the birthday cake and the note in /sign.lay.
Sprite sprites[80];
uint8_t *layerData[3];
int spriteCount;
String layerKey;
bool layersDirty, signHeld;  // signHeld: the new note appears when Lumpy waves, not before
uint32_t frameNo;
bool pulledByMotion;           // motion moved nextEventAt forward

void fadeTo(int target) {
  while (brightness != target) {
    brightness += constrain(target - brightness, -8, 8);
    analogWrite(PIN_BL, brightness);
    delay(8);
  }
}

void message(const char *text) {
  Serial.println(text);
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(text, 10, 150, 2);
  fadeTo(cfg.brightDay);
}

int nextByte() {
  if (chunkPos == chunkLen) {
    chunkLen = clip.read(chunk, sizeof chunk);
    chunkPos = 0;
    if (!chunkLen) return -1;
  }
  return chunk[chunkPos++];
}

int drawBlock(JPEGDRAW *d) {
  for (int i = 0; i < spriteCount; i++) {
    const Sprite &s = sprites[i];
    int x0 = max(d->x, s.x), x1 = min(d->x + d->iWidth, s.x + s.w), y0 = max(d->y, s.y), y1 = min(d->y + d->iHeight, s.y + s.h);
    if (x0 >= x1 || y0 >= y1) continue;
    // flames and tree lights change brightness about three times a second, each on its own
    int k = s.flags & SPR_TWINKLE ? 150 + (((frameNo / 3 + i * 7) * 2654435761u) >> 24) % 107 : 256;
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++) {
        int a = s.flags & SPR_FLAT ? 255 : s.alpha[(y - s.y) * s.w + x - s.x];
        uint16_t &px = d->pPixels[(y - d->y) * d->iWidth + x - d->x];
        if (a) px = tint(px, s, (a + 1) * k >> 8);
      }
  }
  tft.pushImage(d->x, d->y, d->iWidth, d->iHeight, d->pPixels);
  return 1;
}

String pickClip(const String &dir) {
  String pick;
  int n = 0;
  File d = SD.open(dir);
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String name = f.name();
    name = name.substring(name.lastIndexOf('/') + 1);
    // macOS leaves "._name" junk files on the card
    if (!f.isDirectory() && name[0] != '.' && name.endsWith(".mjpeg") && random(++n) == 0)
      pick = dir + "/" + name;
  }
  return pick;
}

const char *part() {
  struct tm t;
  // no WiFi or no time yet: a lit evening room rather than a dark one
  return getLocalTime(&t, 0) ? daypart(t.tm_hour * 60 + t.tm_min, cfg.wake, cfg.sleep) : "evening";
}

String effectiveWeather() { return cfg.weather != "" ? cfg.weather : String(weather); }

// "MMDD", or "" while the clock is not set.
String today() {
  struct tm t;
  char b[5] = "";
  if (getLocalTime(&t, 0)) strftime(b, sizeof b, "%m%d", &t);
  return cfg.day != "" ? cfg.day : String(b);
}

// Sick day: while awake, everything plays from /sick/... (Lumpy in bed). Not if those clips are missing from the card; nights are as always.
bool sick() {
  return sickToday(cfg.sick.c_str(), today().c_str()) && strcmp(part(), "night") && SD.exists("/sick/" + effectiveWeather() + "/" + part() + "/idle");
}
String base() { return (sick() ? "/sick/" : "/") + effectiveWeather() + "/" + part(); }

// The scene for the next surprise. Picked ahead so the dashboard can show it; picked again if weather or time of day changed.
// On a special day, one in three comes from /days/MMDD (Santa on the 24th, fireworks on New Year's Eve).
String upcoming() {
  if (nextClip == "" || nextFor != today() + base()) {
    nextFor = today() + base();
    nextClip = random(3) ? "" : pickClip("/days/" + today() + base() + "/event");
    if (nextClip == "") nextClip = pickClip(base() + "/event");
  }
  return nextClip;
}

// Loads the sprites for this clip. The tree only stands in evening clips, so the time of day comes from the clip's path.
void loadLayers(const String &clipPath) {
  uint8_t bit = clipPath.indexOf("/morning/") >= 0 ? 1 : clipPath.indexOf("/day/") >= 0 ? 2 : clipPath.indexOf("/evening/") >= 0 ? 4 : 8;
  String day = today(), key = day + bit + cfg.birthdays;
  if (key == layerKey && !layersDirty) return;
  layerKey = key;
  layersDirty = false;
  spriteCount = 0;
  String files[3] = {day != "" ? "/days/" + day + ".lay" : "", day != "" && cfg.birthdays.indexOf(day) >= 0 ? "/days/birthday.lay" : "",
                     signHeld ? "" : "/sign.lay"};
  for (int i = 0; i < 3; i++) {
    free(layerData[i]);
    layerData[i] = nullptr;
    File f = files[i] != "" ? SD.open(files[i]) : File();
    size_t n = f ? f.size() : 0;
    if (!n || n > 60000 || !(layerData[i] = (uint8_t *)malloc(n))) continue;
    f.read(layerData[i], n);
    spriteCount += parseSprites(layerData[i], n, bit, sprites + spriteCount, 80 - spriteCount);
  }
  Serial.printf("layers %s: %d sprites, largest free block %u\n", key.c_str(), spriteCount, ESP.getMaxAllocHeap());
}

// Files the dashboard may write or delete: clips and layer files, never wifi.txt or ota.txt.
bool cardPath(const String &path) {
  return path.startsWith("/") && path.indexOf("..") < 0 && (path.endsWith(".mjpeg") || path.endsWith(".lay"));
}

// Lumpy walks in and waves, or sits up in bed and waves on a sick day. False at night, when he is asleep.
bool wave(const char *why) {
  String clip = base() + (sick() ? "/event/wave.mjpeg" : "/event/walk.mjpeg");
  if (!strcmp(part(), "night") || !SD.exists(clip)) return false;
  requested = clip;
  requestedWhy = why;
  return true;
}

// One line in /log.csv on the card: time, what happened, detail, weather.
void logLine(const char *what, const String &detail) {
  struct tm t;
  char stamp[20] = "?";
  if (getLocalTime(&t, 0)) strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &t);
  File f = SD.open("/log.csv", FILE_APPEND);
  f.printf("%s,%s,%s,%s\n", stamp, what, detail.c_str(), effectiveWeather().c_str());
  f.close();
}

void scheduleEvent() { nextEventAt = millis() + random(cfg.eventMin * 60000, max(cfg.eventMin, cfg.eventMax) * 60000 + 1); }

// One setting from the card or the dashboard; values are clamped, unknown keys refused.
bool setting(const String &k, const String &v) {
  int n = v.toInt();
  if (k == "brightDay") cfg.brightDay = constrain(n, 5, 255);
  else if (k == "brightNight") cfg.brightNight = constrain(n, 0, 255);
  else if (k == "wake") cfg.wake = constrain(n, 0, 1439);
  else if (k == "sleep") cfg.sleep = constrain(n, 0, 1439);
  else if (k == "eventMin") cfg.eventMin = constrain(n, 1, 120);
  else if (k == "eventMax") cfg.eventMax = constrain(n, 1, 240);
  else if (k == "motion") cfg.motion = n != 0;
  else if (k == "off") cfg.off = n != 0;
  else if (k == "weather") cfg.weather = v == "clear" || v == "cold" || v == "snow" || v == "rain" || v == "wind" ? v : "";
  else if (k == "day" || k == "birthdays" || k == "sick") {
    for (char c : v)
      if (!isdigit(c) && c != ',') return false;
    if (k != "birthdays" && v.length() != 0 && v.length() != 4) return false;
    if (v.length() > 49) return false;
    (k == "day" ? cfg.day : k == "sick" ? cfg.sick : cfg.birthdays) = v;
  }
  else return false;
  return true;
}

String settingsText(const char *fmt) {
  char buf[400];
  snprintf(buf, sizeof buf, fmt, cfg.brightDay, cfg.brightNight, cfg.wake, cfg.sleep, cfg.eventMin, cfg.eventMax, cfg.motion, cfg.weather.c_str(),
           cfg.day.c_str(), cfg.birthdays.c_str(), cfg.sick.c_str(), cfg.off);
  return buf;
}

void handleState() {
  struct tm t;
  char clock[6] = "?";
  if (getLocalTime(&t, 0)) strftime(clock, sizeof clock, "%H:%M", &t);
  String json = String("{\"time\":\"") + clock + "\",\"part\":\"" + part() + "\",\"weather\":\"" + effectiveWeather() + "\",\"auto\":\"" + weather +
                "\",\"clip\":\"" + nowPlaying + "\",\"next\":\"" + (strcmp(part(), "night") ? upcoming() : String()) +
                "\",\"nextIn\":" + max(0, (int)(nextEventAt - millis()) / 1000) + ",\"rssi\":" + WiFi.RSSI() +
                ",\"motionAgo\":" + (motionSeenAt ? (int)((millis() - motionSeenAt) / 1000) : -1) + ",\"day\":\"" + today() +
                "\",\"sick\":" + (int)sick() + ",\"sprites\":" + spriteCount + ",\"heap\":" + ESP.getMaxAllocHeap() + ",\"note\":" + (int)SD.exists("/sign.lay") + ",\"cfg\":" +
                settingsText("{\"brightDay\":%d,\"brightNight\":%d,\"wake\":%d,\"sleep\":%d,\"eventMin\":%d,\"eventMax\":%d,\"motion\":%d,\"weather\":\"%s\",\"day\":\"%s\",\"birthdays\":\"%s\",\"sick\":\"%s\",\"off\":%d}") + "}";
  server.send(200, "application/json", json);
}

// Every scene of the current weather, and today's special ones, for the "Play now" buttons. On a sick day only the ones in bed.
void handleClips() {
  String json = "[";
  String ill = sick() ? "/sick" : "", roots[] = {ill, ill != "" ? ill : "/days/" + today()};
  for (int r = 0; r < (roots[0] == roots[1] ? 1 : 2); r++)
   for (const char *p : {"morning", "day", "evening"})
    for (const char *type : {"event", "hide"}) {
      String dir = roots[r] + "/" + effectiveWeather() + "/" + p + "/" + type;
      File d = SD.open(dir);
      for (File f = d.openNextFile(); f; f = d.openNextFile()) {
        String name = f.name();
        name = name.substring(name.lastIndexOf('/') + 1);
        if (name[0] != '.' && name.endsWith(".mjpeg")) json += (json.length() > 1 ? ",\"" : "\"") + dir + "/" + name + "\"";
      }
    }
  server.send(200, "application/json", json + "]");
}

void handleSet() {
  bool ok = server.args() > 0;
  for (int i = 0; i < server.args(); i++) ok = setting(server.argName(i), server.arg(i)) && ok;
  if (ok) {
    File f = SD.open("/settings.txt", FILE_WRITE);
    f.print(settingsText("brightDay=%d\nbrightNight=%d\nwake=%d\nsleep=%d\neventMin=%d\neventMax=%d\nmotion=%d\nweather=%s\nday=%s\nbirthdays=%s\nsick=%s\noff=%d\n"));
    f.close();
    scheduleEvent();
  }
  server.send(ok ? 200 : 400, "text/plain", ok ? "ok" : "unknown setting");
}

void handlePlay() {
  String path = server.arg("clip");
  // only clips that are really on the card
  bool ok = cardPath(path) && path.endsWith(".mjpeg") && SD.exists(path);
  if (ok) {
    requested = path;
    requestedWhy = "play-dashboard";
  }
  server.send(ok ? 200 : 404, "text/plain", ok ? "ok" : "no such clip");
}

// POST /upload, one file per request, file name = its path on the card. Written next to the old file and swapped in at the end,
// so a clip that is playing is never half written.
void handleUpload() {
  HTTPUpload &u = server.upload();
  String path = u.filename;
  if (u.status == UPLOAD_FILE_START) {
    incoming = cardPath(path) ? SD.open(path + ".part", FILE_WRITE, true) : File();
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (incoming && incoming.write(u.buf, u.currentSize) != u.currentSize) incoming.close();  // card full
  } else if (incoming) {
    incoming.close();
    if (u.status == UPLOAD_FILE_END) {
      SD.remove(path);
      uploaded = SD.rename(path + ".part", path);
      layersDirty = true;
      if (path == "/sign.lay") signHeld = wave("play-sign");
    }
  }
}

// Called once per frame: starts the dashboard when WiFi is up, answers it, and notes motion.
void housekeeping() {
  if (digitalRead(PIN_MOTION)) motionSeenAt = millis() | 1;
  if (!serverUp && WiFi.status() == WL_CONNECTED) {
    MDNS.begin("lumpy");
    server.on("/", [] { server.send_P(200, "text/html", PAGE); });
    server.on("/state", handleState);
    server.on("/clips", handleClips);
    server.on("/set", handleSet);
    server.on("/play", handlePlay);
    // also a page for the phone's home screen: opening it makes him wave
    server.on("/wave", [] {
      server.send(200, "text/html", String("<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'><title>Lumpy</title>"
                                           "<body style='background:#23262d;color:#e8e4dc;font:22px system-ui;text-align:center;padding-top:30vh'>") +
                                      (wave("play-wave") ? "Lumpy waves." : "Lumpy is asleep.") + "<p><a href=/wave style='color:#c9b98f'>Again</a>");
    });
    server.on("/log", [] { File f = SD.open("/log.csv"); server.streamFile(f, "text/csv"); f.close(); });
    // remove a clip, or start the log again
    server.on("/delete", [] {
      String path = server.arg("path");
      bool ok = (cardPath(path) || path == "/log.csv") && SD.remove(path);
      layersDirty = true;
      server.send(ok ? 200 : 404, "text/plain", ok ? "ok" : "not removed");
    });
    server.on("/upload", HTTP_POST, [] {
      server.send(uploaded ? 200 : 400, "text/plain", uploaded ? "ok" : "not saved");
      uploaded = false;
    }, handleUpload);
    server.begin();
    // Firmware over WiFi (pio run -e wifi -t upload), only with a password in /ota.txt on the card.
    File o = SD.open("/ota.txt");
    String pw = o ? o.readStringUntil('\n') : String();
    pw.trim();
    if (pw != "") {
      ArduinoOTA.setMdnsEnabled(false);  // lumpy.local is already announced above
      ArduinoOTA.setPassword(pw.c_str());
      ArduinoOTA.onStart([] {
        clip.close();
        message("Updating...");
      });
      ArduinoOTA.begin();
      otaUp = true;
    }
    serverUp = true;
    Serial.printf("dashboard: http://lumpy.local/ or http://%s/\n", WiFi.localIP().toString().c_str());
  }
  if (serverUp) server.handleClient();
  if (otaUp) ArduinoOTA.handle();
}

// Every 30 minutes, between two clips. Any failure keeps the last known weather.
void updateWeather() {
  if (WiFi.status() != WL_CONNECTED || (weatherAt && millis() - weatherAt < 1800000)) return;
  weatherAt = millis() | 1;
  HTTPClient http;
  http.setTimeout(4000);
  http.begin(WEATHER_URL);
  if (http.GET() == 200) {
    String reply = http.getString();
    float code = currentValue(reply.c_str(), "weather_code"), temp = currentValue(reply.c_str(), "temperature_2m"),
          gust = currentValue(reply.c_str(), "wind_gusts_10m");
    if (!isnan(code) && !isnan(temp) && !isnan(gust)) weather = weatherKind(code, temp, gust);
    Serial.printf("weather: code %.0f, %.1f C, gusts %.0f km/h -> %s\n", code, temp, gust, weather);
  } else Serial.println("weather: no answer");
  http.end();
}

// Returns the kind of surprise that is due now ("hide" or "event"), or nullptr.
const char *dueSurprise() {
  uint32_t now = millis();
  if (cfg.motion && digitalRead(PIN_MOTION) && (int32_t)(now - motionQuietUntil) >= 0) {
    motionQuietUntil = now + 60000;
    if (random(4) == 0) {
      logLine("motion", "startle");
      return "hide";
    }
    // someone is watching: make the next surprise come soon
    uint32_t soon = now + random(5000, 20000);
    bool sooner = (int32_t)(nextEventAt - soon) > 0;
    if (sooner) nextEventAt = soon;
    pulledByMotion = pulledByMotion || sooner;
    logLine("motion", sooner ? "surprise soon" : "surprise was due anyway");
  }
  if ((int32_t)(now - nextEventAt) >= 0) {
    scheduleEvent();
    return "event";
  }
  return nullptr;
}

// Plays one clip and returns the kind of surprise that became due during it. up: Lumpy is awake (bright screen,
// surprises allowed); idle: a room loop, which "Play now" and "hide" may cut short.
// No fade between clips: every scene starts and ends on the empty room, in step with the 10 s idle loop,
// so an "event" waits for the loop to finish.
const char *play(const String &path, bool up, bool idle) {
  nowPlaying = path;
  loadLayers(path);
  clip = SD.open(path);
  chunkLen = chunkPos = 0;
  uint32_t start = millis(), due = start;
  int frames = 0;
  const char *surprise = nullptr;
  size_t len;
  while ((len = nextJpeg(nextByte, frame, FRAME_MAX))) {
    if (jpeg.openRAM(frame, len, drawBlock)) {
      jpeg.setPixelType(RGB565_BIG_ENDIAN);
      tft.startWrite();
      jpeg.decode(0, 0, 0);
      tft.endWrite();
      jpeg.close();
    }
    frames++;
    frameNo++;
    if (signHeld && frames == 45) {  // he is waving now
      signHeld = false;
      layersDirty = true;
      loadLayers(path);
    }
    fadeTo(cfg.off ? 0 : up ? cfg.brightDay : cfg.brightNight);
    housekeeping();
    if (idle && up && !cfg.off && !surprise) surprise = dueSurprise();
    if (idle && (requested != "" || (surprise && !strcmp(surprise, "hide")))) break;
    // shortcut: no frame skipping, so a slow board plays slower than real time; lower fps in convert.sh and FRAME_MS if serial shows under 10 fps
    due += FRAME_MS;
    int32_t wait = due - millis();
    if (wait > 0) delay(wait);
    else due = millis();
  }
  clip.close();
  Serial.printf("%s: %d frames, %.1f fps\n", path.c_str(), frames, frames * 1000.0 / (millis() - start + 1));
  if (!frames) delay(1000);  // unreadable clip: do not spin
  return surprise;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_MOTION, INPUT_PULLDOWN);
  // on-board RGB LED off (active low), it would shine through the house
  for (int p : {4, 16, 17}) {
    pinMode(p, OUTPUT);
    digitalWrite(p, HIGH);
  }
  tft.init();
  tft.setRotation(ROTATION);
  tft.fillScreen(TFT_BLACK);
  frame = (uint8_t *)malloc(FRAME_MAX);

  if (!SD.begin(PIN_SD_CS, SPI, 25000000)) {
    message("No SD card");
    delay(5000);
    ESP.restart();
  }
  File w = SD.open("/wifi.txt");  // line 1: network name, line 2: password
  if (w) {
    String ssid = w.readStringUntil('\n'), pass = w.readStringUntil('\n');
    ssid.trim();
    pass.trim();
    WiFi.begin(ssid.c_str(), pass.c_str());
    configTzTime(TZ, "pool.ntp.org");
  }
  File c = SD.open("/settings.txt");
  while (c && c.available()) {
    String line = c.readStringUntil('\n');
    line.trim();
    setting(line.substring(0, line.indexOf('=')), line.substring(line.indexOf('=') + 1));
  }
  nextEventAt = millis() + 60000;
  logLine("boot", "");
}

void loop() {
  housekeeping();
  updateWeather();
  bool up = strcmp(part(), "night");
  String dir = base(), path = pickClip(dir + "/idle");
  if (path == "") {
    message(("No clips in " + dir + "/idle").c_str());
    delay(2000);
    return;
  }
  const char *surprise = play(path, up, true);
  if (requested != "") {
    String r = requested;
    requested = "";
    logLine(requestedWhy, r);
    play(r, up, false);
    layersDirty = layersDirty || signHeld;
    signHeld = false;
  } else if (surprise) {
    bool hide = !strcmp(surprise, "hide");
    String s = hide ? pickClip(dir + "/hide") : upcoming();
    if (s == "") s = upcoming();
    if (s == nextClip) nextClip = "";
    if (s != "") {
      logLine(hide ? "play-startle" : pulledByMotion ? "play-motion" : "play-timer", s);
      play(s, true, false);
    }
    if (!hide) pulledByMotion = false;
  }
}
