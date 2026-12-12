// echo_server.ino: ESP32-S3 TCP echo server for the CA2 link test with QNX 8.0 in QEMU.
// Joins Wi-Fi, listens on TCP port 7000, sends back every byte it receives, and prints its IP
// and an echo counter on Serial so the QNX client knows where to connect.
#include <WiFi.h>
#include "secrets.h"

static const uint16_t kPort = 7000;
static const uint8_t kLedPin = RGB_BUILTIN;  // addressable RGB LED on the DevKitC-1

WiFiServer server(kPort);
static uint32_t echoed = 0;

static void led(uint8_t r, uint8_t g, uint8_t b) { rgbLedWrite(kLedPin, r, g, b); }

void setup() {
  Serial.begin(115200);
  delay(500);
  led(16, 16, 0);  // yellow: connecting
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("echo_server: connecting to Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print('.');
  }
  Serial.println();
  server.begin();
  server.setNoDelay(true);
  led(0, 16, 0);  // green: ready
}

void loop() {
  static uint32_t lastInfo = 0;
  if (millis() - lastInfo > 5000) {
    lastInfo = millis();
    Serial.printf("echo_server: ip=%s port=%u echoed=%lu\n",
                  WiFi.localIP().toString().c_str(), kPort, (unsigned long)echoed);
  }

  WiFiClient client = server.accept();
  if (!client) return;
  Serial.printf("echo_server: client %s connected\n", client.remoteIP().toString().c_str());
  led(0, 0, 24);  // blue: client connected
  while (client.connected()) {
    while (client.available()) {
      int c = client.read();
      if (c < 0) break;
      client.write((uint8_t)c);
      echoed++;
    }
    delay(1);
  }
  client.stop();
  Serial.printf("echo_server: client gone, echoed=%lu\n", (unsigned long)echoed);
  led(0, 16, 0);
}
