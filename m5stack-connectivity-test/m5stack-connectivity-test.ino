#include <M5Unified.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include "config.h"

void drawStatus(const char* line1, const char* line2, uint32_t color) {
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setTextColor(color, TFT_BLACK);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(10, 80);
  M5.Display.println(line1);
  M5.Display.setCursor(10, 120);
  M5.Display.println(line2);
  M5.Display.setTextSize(1);
  M5.Display.setCursor(10, 220);
  M5.Display.setTextColor(TFT_DARKGREY, TFT_BLACK);
  M5.Display.println("Press any button to retry");
}

bool connectWiFi() {
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setTextColor(TFT_WHITE, TFT_BLACK);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(10, 80);
  M5.Display.printf("WiFi: %s", WIFI_SSID);
  M5.Display.setCursor(10, 110);
  M5.Display.println("Connecting...");

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    attempts++;
  }
  return WiFi.status() == WL_CONNECTED;
}

bool testServer() {
  HTTPClient http;
  String url = String("http://") + SERVER_HOST + ":" + String(SERVER_PORT) + "/health";
  http.begin(url);
  http.setTimeout(5000);
  int httpCode = http.GET();
  http.end();
  return httpCode == 200;
}

void runTest() {
  if (!connectWiFi()) {
    drawStatus("WiFi FAILED", WIFI_SSID, TFT_RED);
    return;
  }

  String ipStr = "IP: " + WiFi.localIP().toString();
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setTextColor(TFT_GREEN, TFT_BLACK);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(10, 60);
  M5.Display.println("WiFi OK");
  M5.Display.setCursor(10, 90);
  M5.Display.setTextSize(1);
  M5.Display.println(ipStr.c_str());
  M5.Display.setTextSize(2);
  M5.Display.setCursor(10, 120);
  M5.Display.setTextColor(TFT_WHITE, TFT_BLACK);
  M5.Display.printf("Server %s:%d", SERVER_HOST, SERVER_PORT);
  M5.Display.setCursor(10, 150);
  M5.Display.println("Testing...");

  if (testServer()) {
    drawStatus("Server OK!", WiFi.localIP().toString().c_str(), TFT_GREEN);
  } else {
    drawStatus("Server UNREACHABLE", SERVER_HOST, TFT_RED);
  }
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  runTest();
}

void loop() {
  M5.update();
  if (M5.BtnA.wasClicked() || M5.BtnB.wasClicked() || M5.BtnC.wasClicked()) {
    runTest();
  }
  delay(50);
}
