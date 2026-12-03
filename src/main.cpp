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
  String weather;  // empty = from Heppenheim
} cfg;
WebServer server(80);
bool serverUp, otaUp, uploaded;
File incoming;
String nowPlaying, requested;  // requested: clip chosen with "Play now"
String nextClip;               // the surprise that plays at nextEventAt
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
String base() { return "/" + effectiveWeather() + "/" + part(); }

// The scene for the next surprise. Picked ahead so the dashboard can show it; picked again if weather or time of day changed.
String upcoming() {
  if (!nextClip.startsWith(base() + "/")) nextClip = pickClip(base() + "/event");
  return nextClip;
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
  else if (k == "weather") cfg.weather = v == "clear" || v == "cold" || v == "snow" || v == "rain" || v == "wind" ? v : "";
  else return false;
  return true;
}

String settingsText(const char *fmt) {
  char buf[220];
  snprintf(buf, sizeof buf, fmt, cfg.brightDay, cfg.brightNight, cfg.wake, cfg.sleep, cfg.eventMin, cfg.eventMax, cfg.motion, cfg.weather.c_str());
  return buf;
}

void handleState() {
  struct tm t;
  char clock[6] = "?";
  if (getLocalTime(&t, 0)) strftime(clock, sizeof clock, "%H:%M", &t);
  String json = String("{\"time\":\"") + clock + "\",\"part\":\"" + part() + "\",\"weather\":\"" + effectiveWeather() + "\",\"auto\":\"" + weather +
                "\",\"clip\":\"" + nowPlaying + "\",\"next\":\"" + (strcmp(part(), "night") ? upcoming() : String()) +
                "\",\"nextIn\":" + max(0, (int)(nextEventAt - millis()) / 1000) + ",\"rssi\":" + WiFi.RSSI() +
                ",\"motionAgo\":" + (motionSeenAt ? (int)((millis() - motionSeenAt) / 1000) : -1) + ",\"cfg\":" +
                settingsText("{\"brightDay\":%d,\"brightNight\":%d,\"wake\":%d,\"sleep\":%d,\"eventMin\":%d,\"eventMax\":%d,\"motion\":%d,\"weather\":\"%s\"}") + "}";
  server.send(200, "application/json", json);
}

// Every scene of the current weather, for the "Play now" buttons.
void handleClips() {
  String json = "[";
  for (const char *p : {"morning", "day", "evening"})
    for (const char *type : {"event", "hide"}) {
      String dir = "/" + effectiveWeather() + "/" + p + "/" + type;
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
    f.print(settingsText("brightDay=%d\nbrightNight=%d\nwake=%d\nsleep=%d\neventMin=%d\neventMax=%d\nmotion=%d\nweather=%s\n"));
    f.close();
    scheduleEvent();
  }
  server.send(ok ? 200 : 400, "text/plain", ok ? "ok" : "unknown setting");
}

void handlePlay() {
  String path = server.arg("clip");
  // only clips that are really on the card
  bool ok = path.startsWith("/") && path.indexOf("..") < 0 && path.endsWith(".mjpeg") && SD.exists(path);
  if (ok) requested = path;
  server.send(ok ? 200 : 404, "text/plain", ok ? "ok" : "no such clip");
}

// POST /upload, one clip per request, file name = its path on the card. Written next to the old clip and swapped in at the end,
// so a clip that is playing is never half written. Only .mjpeg paths, so wifi.txt and ota.txt cannot be replaced.
void handleUpload() {
  HTTPUpload &u = server.upload();
  String path = u.filename;
  if (u.status == UPLOAD_FILE_START) {
    bool ok = path.startsWith("/") && path.indexOf("..") < 0 && path.endsWith(".mjpeg");
    incoming = ok ? SD.open(path + ".part", FILE_WRITE, true) : File();
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (incoming && incoming.write(u.buf, u.currentSize) != u.currentSize) incoming.close();  // card full
  } else if (incoming) {
    incoming.close();
    if (u.status == UPLOAD_FILE_END) {
      SD.remove(path);
      uploaded = SD.rename(path + ".part", path);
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
    server.on("/log", [] { File f = SD.open("/log.csv"); server.streamFile(f, "text/csv"); f.close(); });
    // remove a clip, or start the log again
    server.on("/delete", [] {
      String path = server.arg("path");
      bool ok = path.indexOf("..") < 0 && ((path.startsWith("/") && path.endsWith(".mjpeg")) || path == "/log.csv") && SD.remove(path);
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
    fadeTo(up ? cfg.brightDay : cfg.brightNight);
    housekeeping();
    if (idle && up && !surprise) surprise = dueSurprise();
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
    logLine("play-dashboard", r);
    play(r, up, false);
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
