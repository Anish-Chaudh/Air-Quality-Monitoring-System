#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>

// ===== CHANGE THESE THREE =====
const char *WIFI_SSID = "Peace Place";
const char *WIFI_PASSWORD = "12345678";
const char *API_URL = "https://air-quality-index-6thsem.vercel.app/api/live-data";

const int MQ2_PIN = 34;
const int MQ135_PIN = 35;
const int DHT_PIN = 23;

// Calibration: raw ADC values (0-4095). Keep script.js in step with these.
const int MQ2_CLEAN = 500;
const int MQ2_DIRTY = 2500;
const int MQ135_CLEAN = 600;
const int MQ135_DIRTY = 2500;

const int WARMUP_SECONDS = 5;
const unsigned long UPLOAD_EVERY_MS = 30000;   // one Google Sheet row per 30 s
const long NEPAL_OFFSET_SECONDS = 20700;       // UTC+5:45

LiquidCrystal_I2C lcd(0x27, 16, 2);   // try 0x3F if the text does not appear
DHT dht(DHT_PIN, DHT11);
unsigned long lastUpload = 0;
unsigned long lastReconnect = 0;

void printLine(int row, const char *text) {
  char line[17];
  snprintf(line, sizeof(line), "%-16s", text);
  lcd.setCursor(0, row);
  lcd.print(line);
}

void connectWiFi() {
  printLine(0, "Connecting WiFi");
  printLine(1, "");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected: " + WiFi.localIP().toString());
    printLine(0, "WiFi Connected");
    printLine(1, WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\nWiFi failed");
    printLine(0, "WiFi Failed");
    printLine(1, "Running offline");
  }
  delay(2000);
}

int readAverage(int pin) {
  long total = 0;
  for (int i = 0; i < 20; i++) {
    total += analogRead(pin);
    delay(10);
  }
  return total / 20;
}

// 100 = clean air, 0 = very polluted
int toScore(int raw, int clean, int dirty) {
  return constrain(map(raw, clean, dirty, 100, 0), 0, 100);
}

void uploadData(int mq2, int mq135, float t, float h, int score, const char *status) {
  struct tm now;
  if (!getLocalTime(&now, 2000)) {
    Serial.println("Time not synced yet, upload skipped");
    return;
  }

  char date[11], clockTime[9];
  strftime(date, sizeof(date), "%Y-%m-%d", &now);
  strftime(clockTime, sizeof(clockTime), "%H:%M:%S", &now);

  char json[256];
  snprintf(json, sizeof(json),
           "{\"date\":\"%s\",\"time\":\"%s\",\"mq2\":%d,\"mq135\":%d,"
           "\"temperature\":%.0f,\"humidity\":%.0f,\"score\":%d,\"status\":\"%s\"}",
           date, clockTime, mq2, mq135, t, h, score, status);

  WiFiClientSecure client;
  client.setInsecure();   // skips certificate check; acceptable for a student project
  HTTPClient http;
  if (!http.begin(client, API_URL)) {
    Serial.println("Bad API URL");
    return;
  }
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(json);
  Serial.printf("Upload HTTP code: %d\n", code);
  if (code != 200) Serial.println(http.getString());
  http.end();
}

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);

  Wire.begin(21, 22);
  lcd.init();
  lcd.backlight();
  dht.begin();

  connectWiFi();
  configTime(NEPAL_OFFSET_SECONDS, 0, "pool.ntp.org", "time.nist.gov");

  printLine(0, "Air Monitor");
  for (int s = WARMUP_SECONDS; s > 0; s--) {
    char text[17];
    snprintf(text, sizeof(text), "Warming up %ds", s);
    printLine(1, text);
    delay(1000);
  }
}

void loop() {
  if (WiFi.status() != WL_CONNECTED && millis() - lastReconnect > 30000) {
    lastReconnect = millis();
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);   // retries without freezing the LCD
  }

  int mq2Raw = readAverage(MQ2_PIN);
  int mq135Raw = readAverage(MQ135_PIN);
  int score = min(toScore(mq2Raw, MQ2_CLEAN, MQ2_DIRTY),
                  toScore(mq135Raw, MQ135_CLEAN, MQ135_DIRTY));

  // LCD shows "Bad"; the website expects "Poor" for the same level
  const char *lcdStatus = score > 80 ? "Good" : score >= 40 ? "Moderate" : "Bad";
  const char *webStatus = score > 80 ? "Good" : score >= 40 ? "Moderate" : "Poor";

  char line1[17];
  snprintf(line1, sizeof(line1), "Air:%-8s %3d", lcdStatus, score);
  printLine(0, line1);

  float t = dht.readTemperature();
  float h = dht.readHumidity();
  bool dhtOk = !isnan(t) && !isnan(h);

  char line2[17];
  if (dhtOk) {
    snprintf(line2, sizeof(line2), "T:%.0fC H:%.0f%% %s", t, h,
             WiFi.status() == WL_CONNECTED ? "WiFi" : "");
  } else {
    snprintf(line2, sizeof(line2), "DHT11 error");
  }
  printLine(1, line2);

  Serial.printf("MQ2=%d  MQ135=%d  Score=%d  %s\n", mq2Raw, mq135Raw, score, lcdStatus);

  if (dhtOk && WiFi.status() == WL_CONNECTED &&
      (lastUpload == 0 || millis() - lastUpload >= UPLOAD_EVERY_MS)) {
    lastUpload = millis();
    uploadData(mq2Raw, mq135Raw, t, h, score, webStatus);
  }

  delay(2000);
}
