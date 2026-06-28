#include <WiFi.h>
#include <HTTPClient.h>
#include "config.h"

// Onboard LED — ESP32-S3 DevKitC uses GPIO 48, others may use GPIO 2
#define LED_PIN 48

void setup() {
  Serial.begin(115200);
  delay(1000);
  pinMode(LED_PIN, OUTPUT);

  Serial.println("\n=== ESP32-S3 Connectivity Test ===");
  Serial.printf("Connecting to WiFi: %s\n", WIFI_SSID);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    digitalWrite(LED_PIN, !digitalRead(LED_PIN));
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nWiFi connected! IP: %s\n", WiFi.localIP().toString().c_str());
    digitalWrite(LED_PIN, HIGH);
  } else {
    Serial.println("\nWiFi connection FAILED");
    digitalWrite(LED_PIN, LOW);
    return;
  }

  // Test server connectivity
  Serial.printf("Testing server at http://%s:%d/health\n", SERVER_HOST, SERVER_PORT);

  HTTPClient http;
  String url = String("http://") + SERVER_HOST + ":" + String(SERVER_PORT) + "/health";
  http.begin(url);
  http.setTimeout(5000);

  int httpCode = http.GET();
  if (httpCode == 200) {
    String payload = http.getString();
    Serial.printf("Server OK! Response: %s\n", payload.c_str());
  } else if (httpCode > 0) {
    Serial.printf("Server returned HTTP %d\n", httpCode);
  } else {
    Serial.printf("Connection failed: %s\n", http.errorToString(httpCode).c_str());
  }
  http.end();

  Serial.println("=== Test complete ===");
}

void loop() {
  // Blink LED to show sketch is alive
  digitalWrite(LED_PIN, HIGH);
  delay(500);
  digitalWrite(LED_PIN, LOW);
  delay(500);
}
