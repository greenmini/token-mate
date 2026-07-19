// AI Status Display — e-paper firmware v0.1.1
//
// Board: ESP32-C3
// E-paper: common 2.13-inch 122x250 monochrome GDEY0213B74, displayed landscape
// Pins: CS=3, DC=4, RST=5, CLK=6, MOSI=7, BUSY=8
//
// Dependencies (Arduino Library Manager): GxEPD2, Adafruit GFX Library
// Network API after setup: http://ai-status.local/status

#include <GxEPD2_BW.h>
#include <Fonts/FreeMonoBold12pt7b.h>
#include <Fonts/FreeMono9pt7b.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <LittleFS.h>
#include "quota_exhausted_slogan.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

#ifndef TOKEN_MATE_OTA_PASSWORD
#define TOKEN_MATE_OTA_PASSWORD ""
#endif

constexpr uint8_t EPD_CS = 3;
constexpr uint8_t EPD_DC = 4;
constexpr uint8_t EPD_RST = 5;
constexpr uint8_t EPD_BUSY = 8;
constexpr uint8_t EPD_SCK = 6;
constexpr uint8_t EPD_MOSI = 7;
constexpr uint8_t KEY1_PIN = 9;
constexpr uint8_t KEY2_PIN = 1;
constexpr uint8_t KEY3_PIN = 20;
constexpr uint8_t KEY4_PIN = 21;

constexpr char kMdnsName[] = "ai-status";
constexpr char kOtaHostname[] = "token-mate";
constexpr char kApSsid[] = "token mate";
constexpr char kApPassword[] = "88888888";
constexpr uint32_t kStaleAfterMs = 60UL * 1000UL;
constexpr uint32_t kOfflineAfterMs = 5UL * 60UL * 1000UL;
constexpr uint32_t kIdleSleepAfterMs = 10UL * 60UL * 1000UL;
constexpr uint32_t kAccessPointFallbackAfterMs = 60UL * 1000UL;
// Measured physical visible area. The controller still addresses 122x250,
// but pixels outside this top-left 104x212 window are not reliably visible.
constexpr int16_t kSafeLeft = 0;
constexpr int16_t kSafeTop = 0;
constexpr int16_t kSafeWidth = 104;
constexpr int16_t kSafeHeight = 212;
constexpr int16_t kContentLeft = 2;
constexpr int16_t kContentRight = 102;
constexpr int16_t kContentCenter = 52;
constexpr int16_t kContentWidth = 100;
constexpr char kSleepBgPath[] = "/sleep-bg.pbm";
constexpr char kSleepBgTmpPath[] = "/sleep-bg.tmp";
constexpr size_t kMaxSleepBgBytes = 8192;

using Panel = GxEPD2_213_B74;
GxEPD2_BW<Panel, Panel::HEIGHT> display(Panel(EPD_CS, EPD_DC, EPD_RST, EPD_BUSY));
WebServer server(80);
DNSServer dnsServer;
Preferences preferences;
File uploadFile;
size_t uploadBytes = 0;

enum class RunState : uint8_t { OFF, IDLE, RUN, ASK, ERROR, DONE };

struct Status {
  String name = "AI STATUS";
  String quota = "?";
  String weeklyQuota = "?";
  String quotaLabel = "USE";
  String weeklyQuotaLabel = "RST";
  String resetCount = "?";
  String reset5h = "--:--";
  RunState state = RunState::OFF;
  String detail = "no update received";
  uint32_t receivedAt = 0;
  uint32_t revision = 0;
};

Status status;
bool apMode = false;
bool mdnsStarted = false;
bool otaStarted = false;
bool idleSleep = false;
uint32_t idleSince = 0;
bool diagnosticPage = false;
uint32_t setupPreviewUntil = 0;
uint32_t lastRenderedRevision = UINT32_MAX;
uint32_t lastStatusAgeBucket = UINT32_MAX;
uint32_t lastWorkingRefreshAt = 0;
uint32_t doneUntil = 0;
RunState lastRenderedState = RunState::OFF;
bool hasRenderedState = false;
String serialLine;
String lastRenderedQuota = "";
String lastRenderedWeeklyQuota = "";
String lastRenderedQuotaLabel = "";
String lastRenderedWeeklyQuotaLabel = "";
String lastRenderedResetCount = "";
bool lastRenderedExhausted = false;
bool sleepBackgroundShown = false;
bool calibrationPage = false;
bool calibrationPending = false;
bool calibrationReturnPending = false;
bool calibrationNative = true;
int16_t calibrationX = 0;
int16_t calibrationY = 0;
int16_t calibrationW = kSafeWidth;
int16_t calibrationH = kSafeHeight;
enum class RefreshArea : uint8_t { ALL, STATUS, BARS, SETUP };

const char* stateText(RunState state) {
  switch (state) {
    case RunState::OFF: return "OFFLINE";
    case RunState::IDLE: return "READY";
    case RunState::RUN: return "WORKING";
    case RunState::ASK: return "NEEDS YOU";
    case RunState::ERROR: return "ERROR";
    case RunState::DONE: return "DONE";
  }
  return "OFFLINE";
}

bool parseState(String input, RunState& result) {
  input.trim();
  input.toUpperCase();
  if (input == "OFF" || input == "OFFLINE") result = RunState::OFF;
  else if (input == "IDLE") result = RunState::IDLE;
  else if (input == "RUN" || input == "RUNNING") result = RunState::RUN;
  else if (input == "ASK" || input == "ATTN" || input == "ATTENTION") result = RunState::ASK;
  else if (input == "ERR" || input == "ERROR") result = RunState::ERROR;
  else return false;
  return true;
}

String cleanText(String value, size_t maxLength) {
  value.trim();
  value.replace("\r", " ");
  value.replace("\n", " ");
  if (value.length() > maxLength) value = value.substring(0, maxLength - 1) + ".";
  return value;
}

bool validQuota(const String& quota) {
  if (quota == "?") return true;
  if (quota.isEmpty()) return false;
  for (size_t i = 0; i < quota.length(); ++i) if (!isDigit(quota[i])) return false;
  const int value = quota.toInt();
  return value >= 0 && value <= 100;
}

String jsonValue(const String& body, const char* key) {
  const String needle = String('"') + key + '"';
  int start = body.indexOf(needle);
  if (start < 0) return "";
  start = body.indexOf(':', start + needle.length());
  if (start < 0) return "";
  ++start;
  while (start < body.length() && isSpace(body[start])) ++start;
  if (start < body.length() && body[start] == '"') {
    const int end = body.indexOf('"', start + 1);
    return end < 0 ? "" : body.substring(start + 1, end);
  }
  int end = start;
  while (end < body.length() && body[end] != ',' && body[end] != '}' && !isSpace(body[end])) ++end;
  return body.substring(start, end);
}

String htmlEscape(String value) {
  value.replace("&", "&amp;");
  value.replace("<", "&lt;");
  value.replace(">", "&gt;");
  value.replace("\"", "&quot;");
  value.replace("'", "&#39;");
  return value;
}

String jsonEscape(String value) {
  value.replace("\\", "\\\\");
  value.replace("\"", "\\\"");
  value.replace("\r", "\\r");
  value.replace("\n", "\\n");
  return value;
}

String pbmToken(File& file) {
  String token;
  bool inComment = false;
  while (file.available()) {
    const char c = static_cast<char>(file.read());
    if (inComment) {
      if (c == '\n' || c == '\r') inComment = false;
      continue;
    }
    if (c == '#') { inComment = true; continue; }
    if (isSpace(c)) {
      if (!token.isEmpty()) return token;
      continue;
    }
    token += c;
    if (token.length() > 12) return token;
  }
  return token;
}

bool readPbmHeader(File& file, int& width, int& height, size_t& dataOffset) {
  file.seek(0, SeekSet);
  if (pbmToken(file) != "P4") return false;
  width = pbmToken(file).toInt();
  height = pbmToken(file).toInt();
  dataOffset = file.position();
  return width > 0 && height > 0;
}

bool validSleepBackground(const char* path) {
  File file = LittleFS.open(path, "r");
  if (!file) return false;
  int width = 0, height = 0;
  size_t dataOffset = 0;
  const bool ok = readPbmHeader(file, width, height, dataOffset) &&
                  width == display.width() && height == display.height() &&
                  file.size() >= dataOffset + ((width + 7) / 8) * height &&
                  file.size() <= kMaxSleepBgBytes;
  file.close();
  return ok;
}

bool hasSleepBackground() {
  return LittleFS.exists(kSleepBgPath) && validSleepBackground(kSleepBgPath);
}

String setupApSsid() {
  return String(kApSsid);
}

uint32_t statusAgeMs() {
  return status.receivedAt == 0 ? UINT32_MAX : millis() - status.receivedAt;
}

RunState visibleState() {
  const uint32_t age = statusAgeMs();
  if (status.receivedAt == 0 || age >= kOfflineAfterMs) return RunState::OFF;
  if (doneUntil != 0 && millis() < doneUntil) return RunState::DONE;
  return status.state;
}

String ageText() {
  const uint32_t age = statusAgeMs();
  if (age == UINT32_MAX) return "no data";
  if (age < 60UL * 1000UL) return "updated " + String(age / 1000UL) + "s ago";
  return "updated " + String(age / 60000UL) + "m ago";
}

void drawCenteredText(const String& text, int16_t centerX, int16_t baselineY,
                      const GFXfont* font = nullptr) {
  display.setFont(font);
  int16_t x1 = 0, y1 = 0;
  uint16_t width = 0, height = 0;
  display.getTextBounds(text, 0, baselineY, &x1, &y1, &width, &height);
  display.setCursor(centerX - static_cast<int16_t>(width) / 2 - x1, baselineY);
  display.print(text);
}

void drawRightText(const String& text, int16_t rightX, int16_t baselineY,
                   const GFXfont* font = nullptr) {
  display.setFont(font);
  int16_t x1 = 0, y1 = 0;
  uint16_t width = 0, height = 0;
  display.getTextBounds(text, 0, baselineY, &x1, &y1, &width, &height);
  display.setCursor(rightX - static_cast<int16_t>(width) - x1, baselineY);
  display.print(text);
}

void drawPixelBar(int16_t x, int16_t y, int value, bool known) {
  // Ten chunky cells map directly to 10% steps and stay crisp after repeated
  // partial refreshes. The one-pixel inset keeps filled cells from bleeding
  // into their outlines on monochrome panels.
  constexpr uint8_t segments = 10;
  constexpr int16_t segmentW = 8;
  constexpr int16_t segmentH = 12;
  constexpr int16_t gap = 2;
  int filled = 0;
  if (known) filled = constrain((value * segments + 99) / 100, 0, segments);
  for (uint8_t i = 0; i < segments; ++i) {
    const int16_t sx = x + i * (segmentW + gap);
    display.drawRect(sx, y, segmentW, segmentH, GxEPD_BLACK);
    if (known && i < filled) {
      display.fillRect(sx + 1, y + 1, segmentW - 2, segmentH - 2, GxEPD_BLACK);
    }
  }
}

void drawResetBlocks(int16_t x, int16_t y, int count) {
  constexpr uint8_t total = 3;
  constexpr int16_t blockW = 29;
  constexpr int16_t blockH = 14;
  constexpr int16_t gap = 6;
  const int filled = constrain(count, 0, total);
  for (uint8_t i = 0; i < total; ++i) {
    const int16_t sx = x + i * (blockW + gap);
    display.drawRect(sx, y, blockW, blockH, GxEPD_BLACK);
    if (i < filled) display.fillRect(sx + 2, y + 2, blockW - 4, blockH - 4, GxEPD_BLACK);
  }
}

void drawStatePixels(int16_t x, int16_t y, RunState shown) {
  if (shown == RunState::RUN) {
    display.fillRect(x, y + 4, 5, 5, GxEPD_BLACK);
    display.fillRect(x + 8, y, 5, 5, GxEPD_BLACK);
    display.fillRect(x + 16, y + 4, 5, 5, GxEPD_BLACK);
  } else if (shown == RunState::IDLE || shown == RunState::DONE) {
    display.drawRect(x, y, 18, 12, GxEPD_BLACK);
    display.fillRect(x + 4, y + 4, 10, 4, GxEPD_BLACK);
  } else if (shown == RunState::ASK) {
    display.fillRect(x + 6, y, 6, 6, GxEPD_BLACK);
    display.fillRect(x + 6, y + 8, 6, 4, GxEPD_BLACK);
  } else if (shown == RunState::ERROR) {
    display.drawLine(x, y, x + 18, y + 12, GxEPD_BLACK);
    display.drawLine(x + 18, y, x, y + 12, GxEPD_BLACK);
    display.fillRect(x + 7, y + 5, 5, 3, GxEPD_BLACK);
  } else {
    display.drawRect(x, y + 2, 18, 8, GxEPD_BLACK);
  }
}

void renderMainPage(RefreshArea area) {
  if (area == RefreshArea::SETUP) {
    display.setRotation(0);
    display.setPartialWindow(kSafeLeft, kSafeTop, kSafeWidth, kSafeHeight);
    display.firstPage();
    do {
      display.fillScreen(GxEPD_WHITE);
      display.setTextColor(GxEPD_BLACK);
      display.setFont();
      display.setCursor(6, 24);
      display.print("TOKEN MATE");
      display.setCursor(6, 40);
      display.print("WIFI SETUP");
      display.drawFastHLine(6, 48, 92, GxEPD_BLACK);
      display.setCursor(6, 68);
      display.print("1 Join:");
      display.setCursor(8, 83);
      display.print(cleanText(setupApSsid(), 14));
      display.setCursor(6, 105);
      display.print("2 Password:");
      display.setCursor(14, 120);
      display.print(kApPassword);
      display.setCursor(6, 142);
      display.print("3 Open:");
      display.setCursor(14, 157);
      display.print("192.168.4.1");
      display.setCursor(6, 186);
      display.print("Scan in web");
    } while (display.nextPage());
    return;
  }

  const RunState shown = visibleState();
  const bool stale = statusAgeMs() >= kStaleAfterMs && shown != RunState::OFF;
  const String title = stateText(shown);
  const String quota = status.quota == "?" ? "--" : status.quota + "%";
  const String weeklyQuota = status.weeklyQuota == "?" ? "--" : status.weeklyQuota + "%";
  const bool quotaExhausted = status.quota != "?" && status.quota.toInt() == 0;
  const bool lowQuota = !quotaExhausted && status.quota != "?" && status.quota.toInt() <= 20;
  String detail = status.detail;
  if (shown == RunState::OFF) detail = "no update received";
  else if (stale) detail = "sync delayed";
  else if (detail.isEmpty()) detail = shown == RunState::RUN ? "task in progress" : "waiting for work";

  display.setRotation(0);
  if (area == RefreshArea::STATUS) display.setPartialWindow(kSafeLeft, kSafeTop, kSafeWidth, 98);
  else if (area == RefreshArea::BARS) display.setPartialWindow(kSafeLeft, 94, kSafeWidth, 118);
  else display.setPartialWindow(kSafeLeft, kSafeTop, kSafeWidth, kSafeHeight);
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);
    display.setTextColor(GxEPD_BLACK);
    // When the short-window quota is exhausted, give the display a single,
    // calm endpoint instead of a pair of empty progress bars.
    if (quotaExhausted) {
      display.setFont();
      display.setCursor(2, 13);
      display.print("TOKEN MATE");
      display.drawFastHLine(kContentLeft, 20, kContentWidth, GxEPD_BLACK);
      drawCenteredText("NO TOKEN", kContentCenter, 76, &FreeMono9pt7b);
      display.setFont();
      display.setCursor(2, 112);
      display.print("NEXT RESET");
      drawCenteredText(status.reset5h, kContentCenter, 146, &FreeMonoBold12pt7b);
      display.drawFastHLine(14, 164, 76, GxEPD_BLACK);
      drawCenteredText("TAKE A BREAK", kContentCenter, 188);
      continue;
    }

    display.setFont();
    display.setCursor(2, 13);
    display.print("TOKEN MATE");
    drawRightText(apMode ? "SET" : "WIFI", kContentRight, 13);
    display.drawFastHLine(kContentLeft, 20, kContentWidth, GxEPD_BLACK);

    display.setCursor(2, 35);
    display.print("STATUS");
    drawStatePixels(80, 27, shown);

    const GFXfont* stateFont = title.length() > 7 ? &FreeMono9pt7b : &FreeMonoBold12pt7b;
    drawCenteredText(title, kContentCenter, 65, stateFont);
    display.setFont();
    drawCenteredText(cleanText(detail, 16), kContentCenter, 85);
    display.drawFastHLine(kContentLeft, 95, kContentWidth, GxEPD_BLACK);

    display.setFont();
    display.setCursor(2, 110);
    display.print(cleanText(status.quotaLabel, 4));
    display.print(lowQuota ? " LOW" : " LEFT");
    drawRightText(quota, kContentRight, 110);
    drawPixelBar(kContentLeft, 118, status.quota.toInt(), status.quota != "?");

    display.drawFastHLine(kContentLeft, 146, kContentWidth, GxEPD_BLACK);
    display.setFont();
    display.setCursor(2, 161);
    display.print(cleanText(status.weeklyQuotaLabel, 4));
    if (status.weeklyQuotaLabel == "RST") {
      display.print(" CREDITS");
      drawRightText(status.resetCount == "?" ? "--" : status.resetCount, kContentRight, 161);
      drawResetBlocks(kContentLeft, 176, status.resetCount.toInt());
      drawCenteredText("AVAILABLE", kContentCenter, 207);
    } else {
      display.print(" LEFT");
      drawRightText(weeklyQuota, kContentRight, 161);
      drawPixelBar(kContentLeft, 176, status.weeklyQuota.toInt(), status.weeklyQuota != "?");
    }
  } while (display.nextPage());
  // Keep controller RAM and the partial-update waveform alive between draws.
  // Powering the panel down here makes this controller reinitialize with a
  // visibly global waveform on the next update.
}

void renderDiagnosticPage() {
  display.setRotation(0);
  display.setPartialWindow(kSafeLeft, kSafeTop, kSafeWidth, kSafeHeight);
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);
    display.setTextColor(GxEPD_BLACK);
    display.setFont();
    display.setCursor(8, 28);
    display.print("DIAGNOSTICS");
    display.drawFastHLine(8, 36, 88, GxEPD_BLACK);
    display.setCursor(8, 58);
    display.print(apMode ? "AP mode" : "Host:");
    display.setCursor(8, 73);
    display.print(apMode ? "192.168.4.1" : "ai-status.local");
    display.setCursor(8, 100);
    display.print(apMode ? "WiFi setup" : WiFi.localIP().toString());
    display.setCursor(8, 127);
    display.print("RSSI: ");
    display.print(apMode ? 0 : WiFi.RSSI());
    display.setCursor(8, 154);
    display.print(cleanText(ageText(), 15));
    display.setCursor(8, 204);
    display.print("KEY1: return");
  } while (display.nextPage());
  display.hibernate();
}

void renderCalibrationPage() {
  display.setRotation(0);
  display.setFullWindow();
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);
    display.setTextColor(GxEPD_BLACK);
    display.setFont();

    if (calibrationNative) {
      // Six nested one-pixel borders reveal how many pixels are physically
      // missing on each side. The 2 px spacing makes every border countable.
      for (int16_t inset = 0; inset <= 10; inset += 2) {
        display.drawRect(inset, inset, 122 - inset * 2, 250 - inset * 2, GxEPD_BLACK);
      }
      display.drawFastHLine(16, 125, 90, GxEPD_BLACK);
      display.drawFastVLine(61, 80, 91, GxEPD_BLACK);
      display.fillRect(58, 122, 7, 7, GxEPD_BLACK);
      drawCenteredText("NATIVE TEST", 61, 105);
      drawCenteredText("122 x 250", 61, 119);
      drawCenteredText("COUNT BORDERS", 61, 145);
      display.setCursor(14, 28);
      display.print("TL");
      display.setCursor(96, 28);
      display.print("TR");
      display.setCursor(14, 237);
      display.print("BL");
      display.setCursor(96, 237);
      display.print("BR");
    } else {
      const int16_t x = calibrationX;
      const int16_t y = calibrationY;
      const int16_t w = calibrationW;
      const int16_t h = calibrationH;
      display.drawRect(x, y, w, h, GxEPD_BLACK);
      if (w > 6 && h > 6) display.drawRect(x + 2, y + 2, w - 4, h - 4, GxEPD_BLACK);
      if (w > 12 && h > 12) {
        display.fillRect(x + 4, y + 4, 5, 5, GxEPD_BLACK);
        display.fillRect(x + w - 9, y + 4, 5, 5, GxEPD_BLACK);
        display.fillRect(x + 4, y + h - 9, 5, 5, GxEPD_BLACK);
        display.fillRect(x + w - 9, y + h - 9, 5, 5, GxEPD_BLACK);
      }
      const int16_t cx = x + w / 2;
      const int16_t cy = y + h / 2;
      const int16_t crossX = cx - 12 < x ? x : cx - 12;
      const int16_t crossY = cy - 12 < y ? y : cy - 12;
      const int16_t crossW = w < 24 ? w : 24;
      const int16_t crossH = h < 24 ? h : 24;
      const int16_t line1 = cy - 18 < y + 22 ? y + 22 : cy - 18;
      const int16_t line2 = cy - 4 < y + 36 ? y + 36 : cy - 4;
      const int16_t line3 = cy + 10 < y + 50 ? y + 50 : cy + 10;
      display.drawFastHLine(crossX, cy, crossW, GxEPD_BLACK);
      display.drawFastVLine(cx, crossY, crossH, GxEPD_BLACK);
      drawCenteredText("SAFE AREA", cx, line1);
      drawCenteredText("X" + String(x) + " Y" + String(y), cx, line2);
      drawCenteredText("W" + String(w) + " H" + String(h), cx, line3);
    }
  } while (display.nextPage());
}

void clearNativeScreen() {
  display.setRotation(0);
  display.setFullWindow();
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);
  } while (display.nextPage());
}

void renderSleepBackground() {
  display.setRotation(0);
  display.setFullWindow();
  display.firstPage();
  do {
    display.fillScreen(GxEPD_WHITE);
    if (hasSleepBackground()) {
      File file = LittleFS.open(kSleepBgPath, "r");
      int width = 0, height = 0;
      size_t dataOffset = 0;
      if (file && readPbmHeader(file, width, height, dataOffset)) {
        const size_t bytes = ((width + 7) / 8) * height;
        uint8_t* bitmap = static_cast<uint8_t*>(malloc(bytes));
        if (bitmap) {
          file.seek(dataOffset, SeekSet);
          file.read(bitmap, bytes);
          display.drawBitmap(0, 0, bitmap, width, height, GxEPD_BLACK);
          free(bitmap);
        }
      }
      if (file) file.close();
    } else {
      display.setTextColor(GxEPD_BLACK);
      display.setFont();
      display.setCursor(18, 92);
      display.print("TOKEN MATE");
      display.setCursor(24, 116);
      display.print("sleeping");
      display.drawFastHLine(22, 130, 78, GxEPD_BLACK);
    }
  } while (display.nextPage());
  sleepBackgroundShown = true;
}

void renderIfNeeded(bool force = false) {
  if (calibrationReturnPending) {
    calibrationReturnPending = false;
    clearNativeScreen();
    hasRenderedState = false;
    force = true;
  }
  if (calibrationPage) {
    if (calibrationPending || force) {
      renderCalibrationPage();
      calibrationPending = false;
    }
    return;
  }

  if (setupPreviewUntil != 0 && millis() < setupPreviewUntil) {
    if (force || !hasRenderedState || lastRenderedRevision != status.revision) {
      renderMainPage(RefreshArea::SETUP);
      lastRenderedRevision = status.revision;
      hasRenderedState = true;
    }
    return;
  }
  if (setupPreviewUntil != 0 && millis() >= setupPreviewUntil) {
    setupPreviewUntil = 0;
    force = true;
  }

  if (apMode) {
    if (force || !hasRenderedState || lastRenderedState != RunState::OFF || lastRenderedRevision != status.revision) {
      renderMainPage(RefreshArea::SETUP);
      lastRenderedRevision = status.revision;
      lastRenderedState = RunState::OFF;
      hasRenderedState = true;
    }
    return;
  }

  const RunState shown = visibleState();
  if (sleepBackgroundShown) {
    if (shown == RunState::IDLE && !force && !diagnosticPage) return;
    sleepBackgroundShown = false;
    force = true;
  }
  const bool stateChanged = !hasRenderedState || shown != lastRenderedState;
  const bool displayDataChanged = status.revision != lastRenderedRevision;
  // Task start/end always redraw. While a task is running, redraw once per
  // minute for the elapsed-time indicator; repeated status packets stay quiet.
  const bool workingMinuteTick = shown == RunState::RUN &&
                                 millis() - lastWorkingRefreshAt >= 60000UL;
  if (!force && !stateChanged && !workingMinuteTick && !displayDataChanged) return;
  const bool exhausted = status.quota != "?" && status.quota.toInt() == 0;
  const bool quotaChanged = status.quota != lastRenderedQuota ||
                            status.weeklyQuota != lastRenderedWeeklyQuota ||
                            status.quotaLabel != lastRenderedQuotaLabel ||
                            status.weeklyQuotaLabel != lastRenderedWeeklyQuotaLabel ||
                            status.resetCount != lastRenderedResetCount;
  const bool modeChanged = exhausted != lastRenderedExhausted;
  if (diagnosticPage) renderDiagnosticPage();
  else if (force || !hasRenderedState || modeChanged) renderMainPage(RefreshArea::ALL);
  else {
    if (stateChanged || (displayDataChanged && !quotaChanged) || workingMinuteTick) renderMainPage(RefreshArea::STATUS);
    if (quotaChanged) renderMainPage(RefreshArea::BARS);
  }
  lastRenderedRevision = status.revision;
  lastStatusAgeBucket = statusAgeMs() / 60000UL;
  lastRenderedState = shown;
  hasRenderedState = true;
  lastRenderedQuota = status.quota;
  lastRenderedWeeklyQuota = status.weeklyQuota;
  lastRenderedQuotaLabel = status.quotaLabel;
  lastRenderedWeeklyQuotaLabel = status.weeklyQuotaLabel;
  lastRenderedResetCount = status.resetCount;
  lastRenderedExhausted = exhausted;
  if (shown == RunState::RUN) lastWorkingRefreshAt = millis();
}

bool applyStatus(const String& name, const String& quota, const String& weeklyQuota,
                 const String& quotaLabel, const String& weeklyQuotaLabel,
                 const String& resetCount, const String& reset5h,
                 const String& stateTextValue, const String& detail) {
  RunState parsed;
  if (!parseState(stateTextValue, parsed) || !validQuota(quota) ||
      (!weeklyQuota.isEmpty() && !validQuota(weeklyQuota))) return false;
  const String cleanName = cleanText(name, 12);
  if (cleanName.isEmpty()) return false;
  const String cleanDetail = cleanText(detail, 34);
  const String nextWeeklyQuota = weeklyQuota.isEmpty() ? status.weeklyQuota : weeklyQuota;
  const String nextQuotaLabel = quotaLabel.isEmpty() ? status.quotaLabel : cleanText(quotaLabel, 4);
  const String nextWeeklyQuotaLabel = weeklyQuotaLabel.isEmpty() ? status.weeklyQuotaLabel : cleanText(weeklyQuotaLabel, 4);
  const String nextResetCount = resetCount.isEmpty() ? status.resetCount : cleanText(resetCount, 3);
  const String nextReset5h = reset5h.isEmpty() ? status.reset5h : cleanText(reset5h, 5);
  const bool changed = status.name != cleanName || status.quota != quota ||
                       status.weeklyQuota != nextWeeklyQuota ||
                       status.quotaLabel != nextQuotaLabel ||
                       status.weeklyQuotaLabel != nextWeeklyQuotaLabel ||
                       status.resetCount != nextResetCount ||
                       status.reset5h != nextReset5h ||
                       status.state != parsed || status.detail != cleanDetail;
  status.name = cleanName;
  status.quota = quota;
  status.weeklyQuota = nextWeeklyQuota;
  status.quotaLabel = nextQuotaLabel;
  status.weeklyQuotaLabel = nextWeeklyQuotaLabel;
  status.resetCount = nextResetCount;
  status.reset5h = nextReset5h;
  if (status.state == RunState::RUN && parsed == RunState::IDLE) doneUntil = millis() + 5000UL;
  status.state = parsed;
  status.detail = cleanDetail;
  if (parsed == RunState::IDLE) {
    if (idleSince == 0) idleSince = millis();
  } else {
    idleSince = 0;
    if (idleSleep) { WiFi.setSleep(false); idleSleep = false; }
  }
  status.receivedAt = millis();
  if (changed) ++status.revision;
  return true;
}

void maintainIdleSleep() {
  if (idleSleep || status.state != RunState::IDLE || idleSince == 0) return;
  if (millis() - idleSince < kIdleSleepAfterMs) return;
  renderSleepBackground();
  // Modem sleep preserves the HTTP listener: the next local status packet
  // wakes networking without the latency and data loss of deep sleep.
  WiFi.setSleep(true);
  idleSleep = true;
}

void sendJson(int code, const String& body = "{}") {
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", body);
}

void handleStatusPost() {
  const String body = server.arg("plain");
  const String name = jsonValue(body, "name");
  const String quota = jsonValue(body, "quota");
  const String weeklyQuota = jsonValue(body, "weekly_quota");
  const String quotaLabel = jsonValue(body, "quota_label");
  const String weeklyQuotaLabel = jsonValue(body, "weekly_quota_label");
  const String resetCount = jsonValue(body, "reset_count");
  const String reset5h = jsonValue(body, "reset_5h");
  const String state = jsonValue(body, "state");
  const String detail = jsonValue(body, "detail");
  if (!applyStatus(name, quota, weeklyQuota, quotaLabel, weeklyQuotaLabel, resetCount, reset5h, state, detail)) {
    sendJson(400, "{\"error\":\"expected name, quota/weekly_quota (0..100 or ?), and state\"}");
    return;
  }
  // Respond before refreshing: an e-paper waveform takes seconds, while the
  // caller only needs confirmation that its status was accepted.
  sendJson(202, "{\"accepted\":true}");
}

void handleStatusGet() {
  const String payload = "{\"name\":\"" + status.name + "\",\"quota\":\"" +
                         status.quota + "\",\"weekly_quota\":\"" + status.weeklyQuota +
                         "\",\"quota_label\":\"" + status.quotaLabel +
                         "\",\"weekly_quota_label\":\"" + status.weeklyQuotaLabel +
                         "\",\"reset_count\":\"" + status.resetCount +
                         "\",\"reset_5h\":\"" + status.reset5h +
                         "\",\"state\":\"" + stateText(visibleState()) +
                         "\",\"age_ms\":" + String(statusAgeMs()) + "}";
  sendJson(200, payload);
}

void handleHealth() {
  const String payload = "{\"ok\":true,\"version\":\"0.1.1\",\"mode\":\"" +
                         String(apMode ? "setup" : "station") + "\",\"rssi\":" +
                         String(apMode ? 0 : WiFi.RSSI()) + "}";
  sendJson(200, payload);
}

void handleSetupPreview() {
  setupPreviewUntil = millis() + 120000UL;
  ++status.revision;
  sendJson(202, "{\"accepted\":true,\"screen\":\"setup-preview\",\"duration_s\":120}");
}

void handleSleepBackgroundGet() {
  if (!hasSleepBackground()) { sendJson(404, "{\"error\":\"no sleep background\"}"); return; }
  File file = LittleFS.open(kSleepBgPath, "r");
  server.streamFile(file, "image/x-portable-bitmap");
  file.close();
}

void handleSleepBackgroundStatus() {
  const bool exists = hasSleepBackground();
  size_t bytes = 0;
  if (exists) {
    File file = LittleFS.open(kSleepBgPath, "r");
    if (file) bytes = file.size();
    if (file) file.close();
  }
  sendJson(200, "{\"exists\":" + String(exists ? "true" : "false") +
                ",\"bytes\":" + String(bytes) +
                ",\"width\":" + String(display.width()) +
                ",\"height\":" + String(display.height()) + "}");
}

void handleSleepBackgroundDelete() {
  if (LittleFS.exists(kSleepBgPath)) LittleFS.remove(kSleepBgPath);
  sleepBackgroundShown = false;
  ++status.revision;
  sendJson(200, "{\"deleted\":true}");
}

void handleSleepBackgroundUpload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (uploadFile) uploadFile.close();
    if (LittleFS.exists(kSleepBgTmpPath)) LittleFS.remove(kSleepBgTmpPath);
    uploadBytes = 0;
    uploadFile = LittleFS.open(kSleepBgTmpPath, "w");
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!uploadFile) return;
    uploadBytes += upload.currentSize;
    if (uploadBytes <= kMaxSleepBgBytes) uploadFile.write(upload.buf, upload.currentSize);
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) uploadFile.close();
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (uploadFile) uploadFile.close();
    if (LittleFS.exists(kSleepBgTmpPath)) LittleFS.remove(kSleepBgTmpPath);
    uploadBytes = 0;
  }
}

void handleSleepBackgroundPost() {
  if (uploadFile) uploadFile.close();
  if (uploadBytes > kMaxSleepBgBytes || !validSleepBackground(kSleepBgTmpPath)) {
    if (LittleFS.exists(kSleepBgTmpPath)) LittleFS.remove(kSleepBgTmpPath);
    sendJson(400, "{\"error\":\"expected 1-bit PBM P4 image matching display size\"}");
    return;
  }
  if (LittleFS.exists(kSleepBgPath)) LittleFS.remove(kSleepBgPath);
  LittleFS.rename(kSleepBgTmpPath, kSleepBgPath);
  sleepBackgroundShown = false;
  ++status.revision;
  sendJson(200, "{\"uploaded\":true}");
}

void handleSleepPreview() {
  renderSleepBackground();
  sendJson(202, "{\"accepted\":true,\"screen\":\"sleep-background\"}");
}

void handleCalibrationRoot() {
  const String page = R"HTML(<!doctype html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>TOKEN MATE 屏幕校准</title><style>*{box-sizing:border-box}body{font:16px/1.55 system-ui,-apple-system,Segoe UI,sans-serif;max-width:38rem;margin:0 auto;padding:1.5rem 1rem 3rem;color:#171717}h1{font-size:1.55rem;margin:0 0 .35rem}.sub{color:#666;margin:0 0 1.25rem}.card{border:1px solid #ddd;border-radius:14px;padding:1rem;margin:1rem 0;background:#fafafa}h2{font-size:1.1rem;margin:0 0 .5rem}.hint{color:#555;font-size:.92rem}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:.7rem}.field label{display:block;font-size:.82rem;color:#555;margin-bottom:.25rem}.field input{width:100%;min-height:44px;border:1px solid #bbb;border-radius:9px;padding:.65rem;font:inherit}button,a.button{display:block;width:100%;min-height:46px;border:1px solid #171717;border-radius:10px;padding:.7rem 1rem;background:#171717;color:#fff;font:inherit;font-weight:650;text-align:center;text-decoration:none;cursor:pointer}button.secondary,a.secondary{background:#fff;color:#171717}.actions{display:grid;gap:.65rem;margin-top:.9rem}.status{min-height:1.5em;color:#555;margin:.8rem 0 0}@media(min-width:560px){.actions{grid-template-columns:repeat(2,minmax(0,1fr))}}</style><h1>屏幕分辨率测量</h1><p class="sub">面板标称 122×250。测试图会触发一次完整刷新，这是校准过程中的正常现象。</p><section class="card"><h2>1. 原生边界测试</h2><p class="hint">墨水屏会显示 6 层嵌套边框、四角标记和中心十字。观察每一边能看到几层线，以及 TL、TR、BL、BR 是否完整。</p><button onclick="showNative()">显示 122×250 测试图</button></section><section class="card"><h2>2. 安全区域试算</h2><p class="hint">调整坐标，直到双层边框和四个黑色角点都完整可见。建议每次以 2 像素为步长。</p><div class="grid"><div class="field"><label for="x">左侧 X</label><input id="x" type="number" min="0" max="114" value="0"></div><div class="field"><label for="y">顶部 Y</label><input id="y" type="number" min="0" max="242" value="0"></div><div class="field"><label for="w">宽度 W</label><input id="w" type="number" min="8" max="122" value="112"></div><div class="field"><label for="h">高度 H</label><input id="h" type="number" min="8" max="250" value="214"></div></div><div class="actions"><button onclick="showSafe()">显示安全区域</button><button class="secondary" onclick="shrink()">四边各收缩 2px</button></div></section><section class="card"><h2>3. 完成测量</h2><p class="hint">记录最终的 X、Y、W、H。返回状态屏幕后，把四个数发给 Codex，即可据此重排正式界面。</p><div class="actions"><button class="secondary" onclick="returnScreen()">返回状态屏</button><a class="button secondary" href="/">返回后台首页</a></div><p id="status" class="status" aria-live="polite"></p></section><script>const out=document.getElementById('status');async function post(data){out.textContent='正在刷新墨水屏…';try{const r=await fetch('/screen-calibrate',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(data)});const j=await r.json();out.textContent=r.ok?'测试图已发送：'+JSON.stringify(j):'发送失败'}catch(e){out.textContent='设备连接失败'}}function showNative(){post({mode:'native'})}function showSafe(){post({mode:'safe',x:x.value,y:y.value,w:w.value,h:h.value})}function shrink(){x.value=+x.value+2;y.value=+y.value+2;w.value=Math.max(8,+w.value-4);h.value=Math.max(8,+h.value-4);showSafe()}async function returnScreen(){out.textContent='正在返回状态屏…';await fetch('/screen-return',{method:'POST'});out.textContent='已返回状态屏'}</script></html>)HTML";
  server.send(200, "text/html", page);
}

void handleCalibrationPost() {
  calibrationNative = server.arg("mode") != "safe";
  if (!calibrationNative) {
    calibrationX = constrain(server.arg("x").toInt(), 0, 114);
    calibrationY = constrain(server.arg("y").toInt(), 0, 242);
    calibrationW = constrain(server.arg("w").toInt(), 8, 122 - calibrationX);
    calibrationH = constrain(server.arg("h").toInt(), 8, 250 - calibrationY);
  }
  calibrationPage = true;
  calibrationPending = true;
  sleepBackgroundShown = false;
  sendJson(202, "{\"accepted\":true,\"mode\":\"" + String(calibrationNative ? "native" : "safe") +
                "\",\"x\":" + String(calibrationX) + ",\"y\":" + String(calibrationY) +
                ",\"w\":" + String(calibrationW) + ",\"h\":" + String(calibrationH) + "}");
}

void handleCalibrationReturn() {
  calibrationPage = false;
  calibrationPending = false;
  calibrationReturnPending = true;
  diagnosticPage = false;
  sleepBackgroundShown = false;
  sendJson(202, "{\"accepted\":true,\"screen\":\"status\"}");
}

void handleStationRoot() {
  const String ip = WiFi.localIP().toString();
  const String page = String(R"HTML(<!doctype html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>TOKEN MATE Admin</title><style>:root{--ink:#151515;--muted:#666;--line:#dedede;--surface:#f8f8f8;--accent:#16834f;--danger:#a22}*{box-sizing:border-box}body{font:16px/1.45 system-ui,-apple-system,Segoe UI,sans-serif;max-width:52rem;margin:0 auto;padding:1.5rem 1rem 3rem;color:var(--ink);background:#fff}h1{font-size:1.55rem;line-height:1.1;letter-spacing:-.025em;margin:0}h2{font-size:1.25rem;margin:0}.topbar{display:flex;align-items:flex-start;justify-content:space-between;gap:1rem}.device-meta{color:var(--muted);font-size:.88rem;margin:.4rem 0 0}.connection{display:inline-flex;align-items:center;gap:.4rem;white-space:nowrap;font-size:.84rem;font-weight:650;padding:.35rem .58rem;border:1px solid #cce6d8;border-radius:999px;background:#f2faf6;color:#12683f}.dot{width:.48rem;height:.48rem;border-radius:50%;background:var(--accent)}.connection.offline{color:#8a2424;border-color:#ebcaca;background:#fff5f5}.connection.offline .dot{background:#b42d2d}.overview{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:.65rem;margin:1.25rem 0}.card{border:1px solid var(--line);border-radius:14px;padding:.9rem;background:var(--surface)}.status-card{min-width:0}.label{color:var(--muted);font-size:.78rem;font-weight:600;letter-spacing:.02em;text-transform:uppercase}.metric{font-size:1.35rem;line-height:1.15;font-weight:780;margin-top:.3rem;overflow-wrap:anywhere;font-variant-numeric:tabular-nums}.quota-card{grid-column:1/-1}.quota-head{display:flex;align-items:end;justify-content:space-between;gap:1rem}.quota-value{font-size:1.55rem;font-weight:800;font-variant-numeric:tabular-nums}.progress{height:.65rem;margin-top:.65rem;border:1px solid var(--ink);border-radius:999px;padding:2px;background:#fff;overflow:hidden}.progress-fill{display:block;width:0;height:100%;border-radius:999px;background:var(--ink);transition:width .2s ease}.sleep-card{margin-top:.75rem}.sleep-copy{color:#555;font-size:.92rem;line-height:1.55;margin:.55rem 0 1rem}.sleep-layout{display:grid;gap:1rem}.controls{min-width:0}input[type=file]{display:block;width:100%;max-width:100%;overflow:hidden;font:inherit;font-size:.9rem}.actions{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:.55rem;margin-top:.8rem}button{min-height:44px;padding:.68rem .8rem;border:1px solid var(--ink);border-radius:11px;background:var(--ink);color:#fff;font:inherit;font-weight:650;cursor:pointer}button.primary{grid-column:1/-1}button.secondary{background:#fff;color:var(--ink);border-color:#ccc}button.danger{background:#fff;color:var(--danger);border-color:#dfbcbc}button:disabled{cursor:not-allowed;opacity:.42}.hint{min-height:1.4em;color:var(--muted);font-size:.88rem;margin:.8rem 0 0}.preview{display:flex;justify-content:center;align-items:flex-start}.preview-frame{padding:.45rem;border:1px solid #ccc;border-radius:10px;background:#eee}canvas{display:block;border:1px solid #aaa;border-radius:4px;image-rendering:pixelated;background:#fff;width:122px;height:250px}@media(min-width:640px){body{padding:2rem 1.5rem 4rem}.overview{grid-template-columns:repeat(4,minmax(0,1fr))}.quota-card{grid-column:span 2}.sleep-layout{grid-template-columns:minmax(0,1fr) 154px;align-items:start}.preview{justify-content:flex-end}}@media(max-width:359px){body{padding-left:.75rem;padding-right:.75rem}h1{font-size:1.4rem}.metric{font-size:1.18rem}.card{padding:.78rem}.connection{padding:.3rem .48rem}}@media(prefers-reduced-motion:reduce){.progress-fill{transition:none}}</style><header class="topbar"><div><h1>TOKEN MATE</h1><p class="device-meta">)HTML") + ip + R"HTML( · <span id="wifi">Wi-Fi --</span></p></div><div id="connection" class="connection"><span class="dot"></span><span id="connectionText">Online</span></div></header><main><section class="overview" aria-label="Device status"><div class="card status-card"><div class="label">Work state</div><div class="metric" id="state">--</div></div><div class="card status-card"><div class="label">Reset credits</div><div class="metric" id="reset">--</div></div><div class="card quota-card"><div class="quota-head"><div><div class="label">Weekly quota</div><div class="metric" id="quotaLabel">7D</div></div><div class="quota-value" id="quota">--%</div></div><div id="quotaBar" class="progress" role="progressbar" aria-label="Weekly quota remaining" aria-valuemin="0" aria-valuemax="100" aria-valuenow="0"><span id="quotaFill" class="progress-fill"></span></div></div></section><section class="card sleep-card"><h2>Sleep background</h2><p class="sleep-copy">Choose an image for the 122×250 e-paper screen. It appears after 10 minutes without work.</p><div class="sleep-layout"><div class="controls"><input id="file" type="file" accept="image/*" aria-label="Choose sleep background image"><div class="actions"><button id="uploadBtn" class="primary" onclick="uploadBg()" disabled>Upload background</button><button id="previewBtn" class="secondary" onclick="previewSleep()" disabled>Preview</button><button id="deleteBtn" class="danger" onclick="deleteBg()" disabled>Delete</button></div><p id="bgState" class="hint" aria-live="polite">Checking background...</p></div><div class="preview"><div class="preview-frame"><canvas id="canvas" width="122" height="250" aria-label="Black and white sleep background preview"></canvas></div></div></div></section></main><script>const W=122,H=250,cv=document.getElementById('canvas'),cx=cv.getContext('2d');cx.fillStyle='white';cx.fillRect(0,0,W,H);function setOnline(online){connection.classList.toggle('offline',!online);connectionText.textContent=online?'Online':'Offline'}async function refresh(){try{const h=await (await fetch('/health',{cache:'no-store'})).json();const s=await (await fetch('/status',{cache:'no-store'})).json();const b=await (await fetch('/sleep-bg/status',{cache:'no-store'})).json();setOnline(true);wifi.textContent=(h.rssi||0)+' dBm';state.textContent=s.state||'--';reset.textContent=s.reset_count||'--';quotaLabel.textContent=s.quota_label||'7D';const q=Math.max(0,Math.min(100,parseInt(s.quota,10)||0));quota.textContent=q+'%';quotaFill.style.width=q+'%';quotaBar.setAttribute('aria-valuenow',q);bgState.textContent=b.exists?'Background saved · '+b.bytes+' bytes':'No custom background yet';previewBtn.disabled=!b.exists;deleteBtn.disabled=!b.exists}catch(e){setOnline(false);bgState.textContent='Device status unavailable'}}function drawImageToCanvas(img){cx.fillStyle='white';cx.fillRect(0,0,W,H);const scale=Math.min(W/img.width,H/img.height);const w=Math.round(img.width*scale),h=Math.round(img.height*scale);cx.drawImage(img,Math.floor((W-w)/2),Math.floor((H-h)/2),w,h);const d=cx.getImageData(0,0,W,H);for(let i=0;i<d.data.length;i+=4){const y=.299*d.data[i]+.587*d.data[i+1]+.114*d.data[i+2];const v=y<160?0:255;d.data[i]=d.data[i+1]=d.data[i+2]=v;d.data[i+3]=255}cx.putImageData(d,0,0)}file.onchange=()=>{const f=file.files[0];uploadBtn.disabled=!f;if(!f)return;const img=new Image();img.onload=()=>{drawImageToCanvas(img);URL.revokeObjectURL(img.src)};img.src=URL.createObjectURL(f)};function pbmBlob(){const d=cx.getImageData(0,0,W,H).data,row=Math.ceil(W/8),bytes=new Uint8Array(row*H);for(let y=0;y<H;y++)for(let x=0;x<W;x++){const i=(y*W+x)*4,black=d[i]<128;if(black)bytes[y*row+(x>>3)]|=128>>(x&7)}const header=new TextEncoder().encode('P4\n'+W+' '+H+'\n');return new Blob([header,bytes],{type:'application/octet-stream'})}async function uploadBg(){uploadBtn.disabled=true;const fd=new FormData();fd.append('file',pbmBlob(),'sleep-bg.pbm');bgState.textContent='Uploading...';const r=await fetch('/sleep-bg',{method:'POST',body:fd});bgState.textContent=r.ok?'Uploaded. Preview it or wait for idle sleep.':'Upload failed: '+await r.text();await refresh();uploadBtn.disabled=!file.files[0]}async function previewSleep(){previewBtn.disabled=true;await fetch('/sleep-preview',{method:'POST'});bgState.textContent='Preview sent to screen';previewBtn.disabled=false}async function deleteBg(){if(!confirm('Delete the saved sleep background?'))return;deleteBtn.disabled=true;await fetch('/sleep-bg',{method:'DELETE'});await refresh()}refresh();setInterval(refresh,5000);</script></html>)HTML";
  server.send(200, "text/html", page);
}

void handleRoot() {
  if (!apMode) { handleStationRoot(); return; }
  const String apSsid = htmlEscape(setupApSsid());
  const String page = String(R"HTML(<!doctype html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>TOKEN MATE Wi-Fi Setup</title><style>body{font:16px system-ui,-apple-system,Segoe UI,sans-serif;max-width:34rem;margin:2rem auto;padding:0 1rem;color:#111}h1{font-size:1.7rem;margin:.2rem 0 1rem}.card{border:1px solid #ddd;border-radius:16px;padding:1rem;margin:1rem 0;background:#fafafa}.hint{color:#555;line-height:1.55}.net{display:flex;justify-content:space-between;gap:.75rem;align-items:center;width:100%;box-sizing:border-box;margin:.45rem 0;padding:.8rem;border:1px solid #ccc;border-radius:12px;background:#fff;text-align:left}.net:focus,.net.selected{outline:2px solid #111}.ssid{font-weight:650;overflow:hidden;text-overflow:ellipsis}.meta{white-space:nowrap;color:#666;font-size:.9rem}input{display:block;width:100%;box-sizing:border-box;margin:.45rem 0 1rem;padding:.8rem;border:1px solid #bbb;border-radius:10px;font:inherit}button{padding:.75rem 1rem;border:0;border-radius:12px;background:#111;color:#fff;font:inherit}button.secondary{background:#eee;color:#111}.row{display:flex;gap:.6rem;flex-wrap:wrap}.small{font-size:.9rem;color:#666}</style><h1>TOKEN MATE 配网</h1><div class="card"><p class="hint">第一次使用：手机或电脑连接热点 <b>)HTML") + apSsid + R"HTML(</b>，密码 <b>88888888</b>，然后在这里选择家里的 2.4GHz Wi‑Fi。</p><p class="small">不需要手动输入 Wi‑Fi 名称。扫描不到时，请确认路由器开启了 2.4GHz 网络。</p></div><div class="row"><button class="secondary" type="button" onclick="scan()">扫描附近 Wi‑Fi</button><span id="scanState" class="small">准备扫描</span></div><div id="networks" class="card">点击“扫描附近 Wi‑Fi”。</div><form method="post" action="/wifi" onsubmit="return beforeSubmit()"><label>已选择 Wi‑Fi</label><input id="ssid" name="ssid" readonly required placeholder="请先从扫描列表选择"><label>Wi‑Fi 密码</label><input name="password" type="password" autocomplete="current-password" placeholder="无密码网络可留空"><button>保存并重启设备</button></form><script>const box=document.getElementById('networks'),state=document.getElementById('scanState'),ssid=document.getElementById('ssid');function bars(r){return r>=-55?'▮▮▮▮':r>=-67?'▮▮▮▯':r>=-78?'▮▮▯▯':'▮▯▯▯'}function pick(n,b){ssid.value=n;document.querySelectorAll('.net').forEach(x=>x.classList.remove('selected'));b.classList.add('selected')}async function scan(){state.textContent='扫描中，大约需要几秒…';box.textContent='正在搜索 2.4GHz Wi‑Fi…';try{const r=await fetch('/scan',{cache:'no-store'});const data=await r.json();if(!data.networks.length){box.innerHTML='<p class="hint">没有扫描到网络。请靠近路由器后重试。</p>';state.textContent='未找到网络';return}box.innerHTML='';data.networks.forEach(n=>{const b=document.createElement('button');b.type='button';b.className='net';b.innerHTML='<span class="ssid"></span><span class="meta"></span>';b.querySelector('.ssid').textContent=n.ssid;b.querySelector('.meta').textContent=bars(n.rssi)+' '+n.rssi+'dBm '+(n.open?'开放':'加密');b.onclick=()=>pick(n.ssid,b);box.appendChild(b)});state.textContent='扫描完成，点选一个网络'}catch(e){box.innerHTML='<p class="hint">扫描失败，请刷新页面或重新连接设备热点。</p>';state.textContent='扫描失败'}}function beforeSubmit(){if(!ssid.value){alert('请先扫描并选择 Wi‑Fi');return false}return true}scan();</script></html>)HTML";
  server.send(200, "text/html", page);
}

void handleWifiScan() {
  if (!apMode) { sendJson(403, "{\"error\":\"available only in setup mode\"}"); return; }
  WiFi.scanDelete();
  const int count = WiFi.scanNetworks(false, true);
  String body = "{\"networks\":[";
  bool first = true;
  for (int i = 0; i < count; ++i) {
    const String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    bool duplicate = false;
    for (int j = 0; j < i; ++j) {
      if (WiFi.SSID(j) == ssid) { duplicate = true; break; }
    }
    if (duplicate) continue;
    if (!first) body += ",";
    first = false;
    body += "{\"ssid\":\"" + jsonEscape(ssid) + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
            ",\"open\":" + String(WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  body += "]}";
  WiFi.scanDelete();
  sendJson(200, body);
}

void handleWifiPost() {
  if (!apMode) { sendJson(403, "{\"error\":\"available only in setup mode\"}"); return; }
  const String ssid = cleanText(server.arg("ssid"), 32);
  const String password = server.arg("password");
  if (ssid.isEmpty()) { server.send(400, "text/plain", "Wi-Fi name is required"); return; }
  preferences.begin("network", false);
  preferences.putString("ssid", ssid);
  preferences.putString("password", password);
  preferences.end();
  server.send(200, "text/html", "Saved. The display is restarting.");
  delay(800);
  ESP.restart();
}

void startAccessPoint() {
  apMode = true;
  // Keep STA enabled too: a temporary router failure must not prevent a later
  // reconnect, and the setup page remains reachable in the meantime.
  WiFi.mode(WIFI_AP_STA);
  const String ssid = setupApSsid();
  WiFi.softAP(ssid.c_str(), kApPassword);
  dnsServer.start(53, "*", WiFi.softAPIP());
  ++status.revision;
}

void startMdns() {
  if (mdnsStarted || WiFi.status() != WL_CONNECTED) return;
  mdnsStarted = MDNS.begin(kMdnsName);
  if (mdnsStarted) MDNS.addService("http", "tcp", 80);
}

void startOta() {
  if (otaStarted || WiFi.status() != WL_CONNECTED) return;
  // OTA stays disabled until a private password is supplied in secrets.h.
  if (strlen(TOKEN_MATE_OTA_PASSWORD) == 0) {
    Serial.println("OTA disabled: set TOKEN_MATE_OTA_PASSWORD in secrets.h");
    return;
  }
  ArduinoOTA.setHostname(kOtaHostname);
  ArduinoOTA.setPassword(TOKEN_MATE_OTA_PASSWORD);
  ArduinoOTA.onStart([] { Serial.println("OTA update started"); });
  ArduinoOTA.onEnd([] { Serial.println("OTA update complete"); });
  ArduinoOTA.begin();
  otaStarted = true;
  Serial.printf("OTA ready: %s.local\n", kOtaHostname);
}

void startNetwork() {
  preferences.begin("network", true);
  const String ssid = preferences.getString("ssid", "");
  const String password = preferences.getString("password", "");
  preferences.end();
  if (ssid.isEmpty()) { startAccessPoint(); return; }
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), password.c_str());
  const uint32_t startedAt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startedAt < 30000UL) delay(200);
  if (WiFi.status() != WL_CONNECTED) {
    startAccessPoint();
    // startAccessPoint switches to AP+STA; repeat begin so the saved network
    // continues to be tried while the configuration page is available.
    WiFi.begin(ssid.c_str(), password.c_str());
    return;
  }
  startMdns();
  startOta();
}

void maintainNetwork() {
  static uint32_t lastReconnectAttempt = 0;
  static uint32_t disconnectedSince = 0;
  if (WiFi.status() == WL_CONNECTED) {
    disconnectedSince = 0;
    startMdns();
    startOta();
    if (apMode) {
      dnsServer.stop();
      WiFi.softAPdisconnect(true);
      apMode = false;
      ++status.revision;  // Refresh the header from SETUP to WIFI.
    }
    return;
  }

  if (disconnectedSince == 0) disconnectedSince = millis();
  if (!apMode && millis() - disconnectedSince >= kAccessPointFallbackAfterMs) {
    // A device can lose its saved network after it has already booted, for
    // example when it is carried to another home. Keep retrying STA while
    // exposing the setup portal so the user can choose a new 2.4 GHz network.
    startAccessPoint();
  }

  if (millis() - lastReconnectAttempt < 20000UL) return;
  lastReconnectAttempt = millis();
  preferences.begin("network", true);
  const String ssid = preferences.getString("ssid", "");
  const String password = preferences.getString("password", "");
  preferences.end();
  if (!ssid.isEmpty()) WiFi.begin(ssid.c_str(), password.c_str());
}

void handleSerial() {
  while (Serial.available()) {
    const char c = static_cast<char>(Serial.read());
    if (c == '\n') {
      serialLine.trim();
      if (serialLine.startsWith("AI|")) {
        const int a = serialLine.indexOf('|', 3);
        const int b = a < 0 ? -1 : serialLine.indexOf('|', a + 1);
        if (a > 0 && b > 0) {
          applyStatus(serialLine.substring(3, a), serialLine.substring(a + 1, b), "", "", "", "", "",
                      serialLine.substring(b + 1), "");
          renderIfNeeded();
        }
      }
      serialLine = "";
    } else if (c != '\r' && serialLine.length() < 160) serialLine += c;
  }
}

void handleKeys() {
  static bool previousKey1 = HIGH;
  const bool key1 = digitalRead(KEY1_PIN);
  if (previousKey1 == HIGH && key1 == LOW) {
    if (calibrationPage) {
      calibrationPage = false;
      calibrationPending = false;
      calibrationReturnPending = true;
      diagnosticPage = false;
    } else {
      diagnosticPage = !diagnosticPage;
    }
    renderIfNeeded(true);
  }
  previousKey1 = key1;
}

void setup() {
  Serial.begin(115200);
  SPI.begin(EPD_SCK, -1, EPD_MOSI, EPD_CS);
  // One initial waveform establishes controller RAM; all normal updates below
  // use the small partial windows selected by renderMainPage().
  display.init(115200, true, 50, false);
  if (!LittleFS.begin(true)) Serial.println("LittleFS mount failed");
  pinMode(KEY1_PIN, INPUT_PULLUP);
  pinMode(KEY2_PIN, INPUT_PULLUP);
  pinMode(KEY3_PIN, INPUT_PULLUP);
  pinMode(KEY4_PIN, INPUT_PULLUP);
  startNetwork();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/status", HTTP_GET, handleStatusGet);
  server.on("/status", HTTP_POST, handleStatusPost);
  server.on("/health", HTTP_GET, handleHealth);
  server.on("/setup-preview", HTTP_GET, handleSetupPreview);
  server.on("/setup-preview", HTTP_POST, handleSetupPreview);
  server.on("/sleep-bg", HTTP_GET, handleSleepBackgroundGet);
  server.on("/sleep-bg", HTTP_POST, handleSleepBackgroundPost, handleSleepBackgroundUpload);
  server.on("/sleep-bg", HTTP_DELETE, handleSleepBackgroundDelete);
  server.on("/sleep-bg/status", HTTP_GET, handleSleepBackgroundStatus);
  server.on("/sleep-preview", HTTP_POST, handleSleepPreview);
  server.on("/calibration", HTTP_GET, handleCalibrationRoot);
  server.on("/screen-calibrate", HTTP_POST, handleCalibrationPost);
  server.on("/screen-return", HTTP_POST, handleCalibrationReturn);
  server.on("/scan", HTTP_GET, handleWifiScan);
  server.on("/wifi", HTTP_POST, handleWifiPost);
  server.onNotFound([] {
    if (apMode) handleRoot();
    else sendJson(404, "{\"error\":\"not found\"}");
  });
  server.begin();
  renderIfNeeded(true);
}

void loop() {
  server.handleClient();
  if (apMode) dnsServer.processNextRequest();
  if (otaStarted) ArduinoOTA.handle();
  handleSerial();
  handleKeys();
  maintainNetwork();
  maintainIdleSleep();
  renderIfNeeded();
  delay(5);
}
