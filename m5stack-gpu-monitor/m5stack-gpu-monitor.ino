/*
 * M5Stack GPU Monitor — polls FastAPI server on nova-rig
 * and displays 8x RTX 3090 stats on 320x240 LCD.
 *
 * Display cycle (Button A):
 *   Bars → GPU0 → GPU1 → ... → GPU7 → Summary → Bars
 *
 * Button B: force refresh
 * Button C: toggle dark/light theme
 */

#include <M5Unified.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "config.h"

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------

#define SCREEN_COUNT   10  // 0=bars, 1-8=GPU detail, 9=summary
#define SCREEN_W      320
#define SCREEN_H      240

// Temperature color thresholds
#define TEMP_GREEN_MAX  60
#define TEMP_YELLOW_MAX 80

// WiFi reconnect interval (spec: 5 seconds)
#define WIFI_RETRY_MS   5000

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

struct GpuData {
  int   index;
  char  name[48];
  int   temp_c;
  int   gpu_util;
  int   mem_util;
  int   mem_used_mb;
  int   mem_total_mb;
  float power_draw_w;
  float power_limit_w;
  int   fan_speed;
  bool  valid;
};

struct SummaryData {
  float total_power_w;
  float avg_temp;
  float avg_gpu_util;
  float total_mem_used_gb;
  float total_mem_total_gb;
  int   gpu_count;
  int   hottest_index;
  int   hottest_temp;
  bool  valid;
};

GpuData     gpus[8];
GpuData     prev_gpus[8];       // previous frame for partial updates
SummaryData summary;
SummaryData prev_summary;

int      currentScreen   = 0;   // 0=bars, 1-8=detail, 9=summary
bool     darkTheme       = true;
bool     needFullRedraw  = true;
bool     dataStale       = false;
unsigned long lastPollMs = 0;
unsigned long lastSuccessMs = 0;
unsigned long lastWiFiRetryMs = 0;
int      errorCount      = 0;

// Theme colors — set by applyTheme()
uint16_t bgColor, textColor, dimColor, headerColor, tileColor;

// ---------------------------------------------------------------------------
// Theme
// ---------------------------------------------------------------------------

void applyTheme() {
  if (darkTheme) {
    bgColor     = M5.Display.color565(26, 26, 46);    // #1a1a2e
    textColor   = TFT_WHITE;
    dimColor    = M5.Display.color565(136, 136, 136);  // #888
    headerColor = M5.Display.color565(79, 195, 247);   // #4fc3f7
    tileColor   = M5.Display.color565(37, 37, 64);     // #252540
  } else {
    bgColor     = TFT_WHITE;
    textColor   = TFT_BLACK;
    dimColor    = M5.Display.color565(120, 120, 120);
    headerColor = M5.Display.color565(30, 100, 180);
    tileColor   = M5.Display.color565(230, 230, 240);
  }
}

uint16_t tempColor(int temp) {
  if (temp < TEMP_GREEN_MAX) return TFT_GREEN;
  if (temp < TEMP_YELLOW_MAX) return M5.Display.color565(255, 200, 0); // yellow
  return TFT_RED;
}

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------

bool ensureWiFi() {
  if (WiFi.status() == WL_CONNECTED) return true;

  // Throttle reconnect attempts to every 5 seconds per spec
  if (millis() - lastWiFiRetryMs < WIFI_RETRY_MS) return false;
  lastWiFiRetryMs = millis();

  M5.Display.fillScreen(bgColor);
  M5.Display.setTextColor(headerColor, bgColor);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(40, 100);
  M5.Display.println("WiFi Lost...");
  M5.Display.setTextSize(1);
  M5.Display.setCursor(40, 130);
  M5.Display.println("Reconnecting...");

  WiFi.reconnect();
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 10) {
    delay(500);
    attempts++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    needFullRedraw = true;
    return true;
  }
  return false;
}

bool fetchGpus() {
  HTTPClient http;
  String url = String("http://") + SERVER_HOST + ":" + String(SERVER_PORT) + "/gpus";
  http.begin(url);
  http.setTimeout(3000);

  int httpCode = http.GET();
  if (httpCode != 200) {
    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload);
  if (err) return false;

  JsonArray arr = doc.as<JsonArray>();
  for (int i = 0; i < 8 && i < (int)arr.size(); i++) {
    JsonObject g = arr[i];
    gpus[i].index       = g["index"] | i;
    strlcpy(gpus[i].name, g["name"] | "Unknown", sizeof(gpus[i].name));
    gpus[i].temp_c      = g["temp_c"] | 0;
    gpus[i].gpu_util    = g["gpu_util_percent"] | 0;
    gpus[i].mem_util    = g["mem_util_percent"] | 0;
    gpus[i].mem_used_mb = g["mem_used_mb"] | 0;
    gpus[i].mem_total_mb= g["mem_total_mb"] | 0;
    gpus[i].power_draw_w= g["power_draw_w"] | 0.0f;
    gpus[i].power_limit_w= g["power_limit_w"] | 0.0f;
    gpus[i].fan_speed   = g["fan_speed_percent"] | 0;
    gpus[i].valid       = !g["error"].is<const char*>();
  }
  return true;
}

bool fetchSummary() {
  HTTPClient http;
  String url = String("http://") + SERVER_HOST + ":" + String(SERVER_PORT) + "/summary";
  http.begin(url);
  http.setTimeout(3000);

  int httpCode = http.GET();
  if (httpCode != 200) {
    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, payload);
  if (err) return false;

  summary.total_power_w    = doc["total_power_w"] | 0.0f;
  summary.avg_temp         = doc["avg_temp"] | 0.0f;
  summary.avg_gpu_util     = doc["avg_gpu_util"] | 0.0f;
  summary.total_mem_used_gb= doc["total_mem_used_gb"] | 0.0f;
  summary.total_mem_total_gb= doc["total_mem_total_gb"] | 0.0f;
  summary.gpu_count        = doc["gpu_count"] | 0;
  summary.hottest_index    = doc["hottest_gpu_index"] | 0;
  summary.hottest_temp     = doc["hottest_gpu_temp"] | 0;
  summary.valid            = true;
  return true;
}

void pollServer() {
  if (!ensureWiFi()) {
    dataStale = true;
    return;
  }

  bool ok;
  if (currentScreen == 9) {
    ok = fetchSummary();
  } else {
    ok = fetchGpus();
  }

  if (ok) {
    dataStale = false;
    lastSuccessMs = millis();
    errorCount = 0;
  } else {
    dataStale = true;
    errorCount++;
  }
}

// ---------------------------------------------------------------------------
// Drawing — Bar View (screen 0)
// ---------------------------------------------------------------------------

void drawBarsScreen() {
  int titleH = 22;
  int footerH = 22;
  int rowH = (SCREEN_H - titleH - footerH) / 8;  // ~24px per GPU

  if (needFullRedraw) {
    M5.Display.fillScreen(bgColor);

    // Title
    M5.Display.setTextColor(headerColor, bgColor);
    M5.Display.setTextSize(2);
    M5.Display.setCursor(100, 3);
    M5.Display.print("NOVA-RIG");

    if (dataStale) {
      M5.Display.setTextSize(1);
      M5.Display.setTextColor(TFT_RED, bgColor);
      M5.Display.setCursor(270, 6);
      M5.Display.print("STALE");
    }
  }

  int barX = 75;
  int barW = 190;
  int barH = rowH - 6;

  for (int i = 0; i < 8; i++) {
    int y = titleH + i * rowH;
    bool changed = needFullRedraw
      || gpus[i].temp_c != prev_gpus[i].temp_c
      || gpus[i].gpu_util != prev_gpus[i].gpu_util;

    if (!changed) continue;

    // Clear row
    M5.Display.fillRect(0, y, SCREEN_W, rowH, bgColor);

    // GPU label
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(dimColor, bgColor);
    M5.Display.setCursor(4, y + (rowH - 8) / 2);
    M5.Display.printf("G%d", i);

    // Temp
    uint16_t tc = gpus[i].valid ? tempColor(gpus[i].temp_c) : dimColor;
    M5.Display.setTextColor(tc, bgColor);
    M5.Display.setCursor(24, y + (rowH - 8) / 2);
    M5.Display.printf("%2dC", gpus[i].temp_c);

    // Bar background
    M5.Display.fillRect(barX, y + 3, barW, barH, M5.Display.color565(50, 50, 50));

    // Bar fill
    if (gpus[i].valid && gpus[i].gpu_util > 0) {
      int fillW = (gpus[i].gpu_util * barW) / 100;
      M5.Display.fillRect(barX, y + 3, fillW, barH, tc);
    }

    // Percentage
    M5.Display.setTextColor(textColor, bgColor);
    M5.Display.setCursor(barX + barW + 6, y + (rowH - 8) / 2);
    M5.Display.printf("%3d%%", gpus[i].gpu_util);
  }

  // Footer — always redraw (power/VRAM change frequently)
  {
    int fy = SCREEN_H - footerH;
    M5.Display.fillRect(0, fy, SCREEN_W, footerH, bgColor);
    M5.Display.drawLine(0, fy, SCREEN_W, fy, dimColor);

    float totalPower = 0;
    float totalMemUsed = 0;
    float totalMemTotal = 0;
    for (int i = 0; i < 8; i++) {
      if (!gpus[i].valid) continue;
      totalPower += gpus[i].power_draw_w;
      totalMemUsed += gpus[i].mem_used_mb;
      totalMemTotal += gpus[i].mem_total_mb;
    }

    M5.Display.setTextSize(1);
    M5.Display.setTextColor(M5.Display.color565(255, 152, 0), bgColor); // orange
    M5.Display.setCursor(10, fy + 6);
    M5.Display.printf("%.0fW", totalPower);

    M5.Display.setTextColor(headerColor, bgColor);
    M5.Display.setCursor(160, fy + 6);
    M5.Display.printf("%.0f/%.0fGB", totalMemUsed / 1024.0, totalMemTotal / 1024.0);
  }
}

// ---------------------------------------------------------------------------
// Drawing — Detail View (screens 1-8)
// ---------------------------------------------------------------------------

void drawDetailScreen(int gpuIdx) {
  GpuData& g = gpus[gpuIdx];

  if (needFullRedraw) {
    M5.Display.fillScreen(bgColor);

    // Header
    M5.Display.setTextColor(headerColor, bgColor);
    M5.Display.setTextSize(2);
    M5.Display.setCursor(20, 6);
    M5.Display.printf("GPU %d", gpuIdx);

    M5.Display.setTextSize(1);
    M5.Display.setTextColor(dimColor, bgColor);
    M5.Display.setCursor(120, 10);
    M5.Display.print(g.name);

    if (dataStale) {
      M5.Display.setTextColor(TFT_RED, bgColor);
      M5.Display.setCursor(270, 10);
      M5.Display.print("STALE");
    }
  }

  // 2x3 grid of stat tiles
  int tileW = 148;
  int tileH = 56;
  int startY = 30;
  int gapX = 8;
  int gapY = 6;
  int col1X = 6;
  int col2X = col1X + tileW + gapX;

  struct Tile {
    const char* label;
    char value[16];
    uint16_t color;
  };

  Tile tiles[6];
  snprintf(tiles[0].value, sizeof(tiles[0].value), "%d C", g.temp_c);
  tiles[0].label = "TEMP";
  tiles[0].color = tempColor(g.temp_c);

  snprintf(tiles[1].value, sizeof(tiles[1].value), "%d%%", g.gpu_util);
  tiles[1].label = "GPU UTIL";
  tiles[1].color = TFT_GREEN;

  snprintf(tiles[2].value, sizeof(tiles[2].value), "%.1f/%.1fG",
    g.mem_used_mb / 1024.0, g.mem_total_mb / 1024.0);
  tiles[2].label = "VRAM";
  tiles[2].color = headerColor;

  snprintf(tiles[3].value, sizeof(tiles[3].value), "%.0f/%.0fW",
    g.power_draw_w, g.power_limit_w);
  tiles[3].label = "POWER";
  tiles[3].color = M5.Display.color565(255, 152, 0);

  snprintf(tiles[4].value, sizeof(tiles[4].value), "%d%%", g.mem_util);
  tiles[4].label = "MEM UTIL";
  tiles[4].color = headerColor;

  snprintf(tiles[5].value, sizeof(tiles[5].value), "%d%%", g.fan_speed);
  tiles[5].label = "FAN";
  tiles[5].color = textColor;

  for (int t = 0; t < 6; t++) {
    int col = t % 2;
    int row = t / 2;
    int tx = (col == 0) ? col1X : col2X;
    int ty = startY + row * (tileH + gapY);

    bool changed = needFullRedraw; // for partial updates, compare prev values
    if (!changed) {
      GpuData& pg = prev_gpus[gpuIdx];
      switch (t) {
        case 0: changed = g.temp_c != pg.temp_c; break;
        case 1: changed = g.gpu_util != pg.gpu_util; break;
        case 2: changed = g.mem_used_mb != pg.mem_used_mb; break;
        case 3: changed = (int)g.power_draw_w != (int)pg.power_draw_w; break;
        case 4: changed = g.mem_util != pg.mem_util; break;
        case 5: changed = g.fan_speed != pg.fan_speed; break;
      }
    }
    if (!changed) continue;

    // Tile background
    M5.Display.fillRoundRect(tx, ty, tileW, tileH, 4, tileColor);

    // Label
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(dimColor, tileColor);
    M5.Display.setCursor(tx + 8, ty + 6);
    M5.Display.print(tiles[t].label);

    // Value
    M5.Display.setTextSize(2);
    M5.Display.setTextColor(tiles[t].color, tileColor);
    M5.Display.setCursor(tx + 8, ty + 24);
    M5.Display.print(tiles[t].value);
  }

  // Footer
  if (needFullRedraw) {
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(dimColor, bgColor);
    M5.Display.setCursor(80, 225);
    M5.Display.printf("GPU %d of 8  |  Btn A: next", gpuIdx + 1);
  }
}

// ---------------------------------------------------------------------------
// Drawing — Summary View (screen 9)
// ---------------------------------------------------------------------------

void drawSummaryScreen() {
  if (needFullRedraw) {
    M5.Display.fillScreen(bgColor);

    // Title
    M5.Display.setTextColor(headerColor, bgColor);
    M5.Display.setTextSize(2);
    M5.Display.setCursor(50, 4);
    M5.Display.print("NOVA-RIG SUMMARY");

    if (dataStale) {
      M5.Display.setTextSize(1);
      M5.Display.setTextColor(TFT_RED, bgColor);
      M5.Display.setCursor(270, 8);
      M5.Display.print("STALE");
    }
  }

  // Big power number
  bool powerChanged = needFullRedraw
    || (int)summary.total_power_w != (int)prev_summary.total_power_w;
  if (powerChanged) {
    M5.Display.fillRect(0, 28, SCREEN_W, 45, bgColor);
    M5.Display.setTextColor(M5.Display.color565(255, 152, 0), bgColor);
    M5.Display.setTextSize(1);
    M5.Display.setCursor(120, 30);
    M5.Display.print("TOTAL POWER");
    M5.Display.setTextSize(3);
    char buf[16];
    snprintf(buf, sizeof(buf), "%.0fW", summary.total_power_w);
    int textW = strlen(buf) * 18; // approx width at size 3
    M5.Display.setCursor((SCREEN_W - textW) / 2, 44);
    M5.Display.print(buf);
  }

  // 2x2 stat grid
  int tileW = 148;
  int tileH = 50;
  int startY = 80;
  int gapX = 8;
  int gapY = 6;
  int col1X = 6;
  int col2X = col1X + tileW + gapX;

  struct { const char* label; char value[16]; uint16_t color; } tiles[4];

  snprintf(tiles[0].value, sizeof(tiles[0].value), "%.1f C", summary.avg_temp);
  tiles[0].label = "AVG TEMP";
  tiles[0].color = tempColor((int)summary.avg_temp);

  snprintf(tiles[1].value, sizeof(tiles[1].value), "%.1f%%", summary.avg_gpu_util);
  tiles[1].label = "AVG GPU UTIL";
  tiles[1].color = TFT_GREEN;

  snprintf(tiles[2].value, sizeof(tiles[2].value), "%.0f/%.0fGB",
    summary.total_mem_used_gb, summary.total_mem_total_gb);
  tiles[2].label = "TOTAL VRAM";
  tiles[2].color = headerColor;

  snprintf(tiles[3].value, sizeof(tiles[3].value), "%d GPUs",
    summary.gpu_count);
  tiles[3].label = "ACTIVE";
  tiles[3].color = TFT_GREEN;

  for (int t = 0; t < 4; t++) {
    int col = t % 2;
    int row = t / 2;
    int tx = (col == 0) ? col1X : col2X;
    int ty = startY + row * (tileH + gapY);

    // Always redraw on full, otherwise check changes
    if (!needFullRedraw) {
      bool changed = false;
      switch (t) {
        case 0: changed = (int)summary.avg_temp != (int)prev_summary.avg_temp; break;
        case 1: changed = (int)summary.avg_gpu_util != (int)prev_summary.avg_gpu_util; break;
        case 2: changed = (int)summary.total_mem_used_gb != (int)prev_summary.total_mem_used_gb; break;
        case 3: changed = summary.gpu_count != prev_summary.gpu_count; break;
      }
      if (!changed) continue;
    }

    M5.Display.fillRoundRect(tx, ty, tileW, tileH, 4, tileColor);
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(dimColor, tileColor);
    M5.Display.setCursor(tx + 8, ty + 6);
    M5.Display.print(tiles[t].label);
    M5.Display.setTextSize(2);
    M5.Display.setTextColor(tiles[t].color, tileColor);
    M5.Display.setCursor(tx + 8, ty + 24);
    M5.Display.print(tiles[t].value);
  }

  // Hottest GPU callout
  if (needFullRedraw || summary.hottest_index != prev_summary.hottest_index
      || summary.hottest_temp != prev_summary.hottest_temp) {
    int cy = startY + 2 * (tileH + gapY) + 4;
    M5.Display.fillRoundRect(6, cy, SCREEN_W - 12, 30, 4, tileColor);
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(dimColor, tileColor);
    M5.Display.setCursor(14, cy + 4);
    M5.Display.print("HOTTEST GPU");
    M5.Display.setTextColor(TFT_RED, tileColor);
    M5.Display.setCursor(14, cy + 16);
    M5.Display.printf("GPU %d  -  %d C", summary.hottest_index, summary.hottest_temp);
  }

  // Error count (if any)
  if (errorCount > 0 && needFullRedraw) {
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(TFT_RED, bgColor);
    M5.Display.setCursor(10, 226);
    M5.Display.printf("Errors: %d", errorCount);
  }
}

// ---------------------------------------------------------------------------
// Drawing — dispatch
// ---------------------------------------------------------------------------

void drawCurrentScreen() {
  if (currentScreen == 0) {
    drawBarsScreen();
  } else if (currentScreen >= 1 && currentScreen <= 8) {
    drawDetailScreen(currentScreen - 1);
  } else if (currentScreen == 9) {
    drawSummaryScreen();
  }

  // Save previous state for next partial update
  memcpy(prev_gpus, gpus, sizeof(gpus));
  memcpy(&prev_summary, &summary, sizeof(summary));
  needFullRedraw = false;
}

// ---------------------------------------------------------------------------
// Boot screen
// ---------------------------------------------------------------------------

void drawBootScreen() {
  M5.Display.fillScreen(bgColor);
  M5.Display.setTextColor(headerColor, bgColor);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(40, 60);
  M5.Display.println("GPU Monitor");
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(textColor, bgColor);
  M5.Display.setCursor(40, 100);
  M5.Display.printf("WiFi: %s", WIFI_SSID);
  M5.Display.setCursor(40, 115);
  M5.Display.printf("Server: %s:%d", SERVER_HOST, SERVER_PORT);
  M5.Display.setCursor(40, 140);
  M5.Display.setTextColor(dimColor, bgColor);
  M5.Display.println("Connecting...");
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);

  applyTheme();
  drawBootScreen();

  // Connect WiFi
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    attempts++;
  }

  if (WiFi.status() != WL_CONNECTED) {
    M5.Display.setTextColor(TFT_RED, bgColor);
    M5.Display.setCursor(40, 160);
    M5.Display.println("WiFi FAILED - retrying...");
    // Will retry in loop via ensureWiFi()
  } else {
    M5.Display.setTextColor(TFT_GREEN, bgColor);
    M5.Display.setCursor(40, 160);
    M5.Display.printf("Connected: %s", WiFi.localIP().toString().c_str());
  }

  delay(1500);

  // Wait for server to be reachable before entering main loop
  while (WiFi.status() == WL_CONNECTED) {
    if (fetchGpus()) break;
    M5.Display.fillScreen(bgColor);
    M5.Display.setTextColor(TFT_RED, bgColor);
    M5.Display.setTextSize(2);
    M5.Display.setCursor(20, 80);
    M5.Display.println("Server unreachable");
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(dimColor, bgColor);
    M5.Display.setCursor(20, 115);
    M5.Display.printf("%s:%d", SERVER_HOST, SERVER_PORT);
    M5.Display.setCursor(20, 135);
    M5.Display.println("Retrying in 5s...");
    delay(5000);
  }

  needFullRedraw = true;
  drawCurrentScreen();
}

// ---------------------------------------------------------------------------
// Loop
// ---------------------------------------------------------------------------

void loop() {
  M5.update();

  // Button A — next screen
  if (M5.BtnA.wasClicked()) {
    currentScreen = (currentScreen + 1) % SCREEN_COUNT;
    needFullRedraw = true;
    pollServer(); // fetch fresh data for new screen
    drawCurrentScreen();
  }

  // Button B — force refresh
  if (M5.BtnB.wasClicked()) {
    pollServer();
    drawCurrentScreen();
  }

  // Button C — toggle theme
  if (M5.BtnC.wasClicked()) {
    darkTheme = !darkTheme;
    applyTheme();
    needFullRedraw = true;
    drawCurrentScreen();
  }

  // Timed poll
  if (millis() - lastPollMs >= POLL_INTERVAL) {
    lastPollMs = millis();
    pollServer();
    drawCurrentScreen();
  }

  delay(20); // keep loop responsive for buttons
}
