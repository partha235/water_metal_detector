#include <Arduino.h>
#include <WiFi.h>
#include "esp_camera.h"
#include <esp_http_server.h>

// =====================================================
// WIFI
// =====================================================
const char* ssid     = "ESP32_CAM_MONITOR";
const char* password = "12345678";

// =====================================================
// SENSOR PINS
// =====================================================
#define TURBIDITY_PIN   33
#define METAL_PIN       13
#define LED_GPIO_NUM     4

// =====================================================
// SENSOR VARIABLES
// =====================================================
volatile int  turbidityValue = 0;
volatile bool metalDetected  = false;
String        waterQuality   = "Unknown";

// =====================================================
// AI-THINKER ESP32-CAM CAMERA PINS
// =====================================================
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

// =====================================================
// HTML PAGE
// =====================================================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-CAM Monitor</title>
<style>
body {
  font-family: Arial, sans-serif;
  background: linear-gradient(135deg,#0f2027,#203a43,#2c5364);
  color: white;
  margin: 0;
  min-height: 100vh;
  display: flex;
  justify-content: center;
  align-items: center;
}
.container {
  width: 90%;
  max-width: 800px;
  background: rgba(255,255,255,0.10);
  padding: 30px;
  border-radius: 20px;
  text-align: center;
  box-shadow: 0 10px 40px rgba(0,0,0,0.5);
}
h1 { margin-bottom: 25px; }
img {
  width: 90%;
  max-width: 640px;
  border-radius: 15px;
  border: 3px solid #00ffea;
  margin-bottom: 25px;
}
.readings {
  font-size: 1.3em;
  line-height: 2;
}
.value { font-weight: bold; }
.good   { color: #00ff88; }
.bad    { color: #ff5555; }
.metal  { color: #ffaa00; }
.no-metal { color: #00ff88; }
.footer {
  margin-top: 20px;
  color: #99bbbb;
}
</style>
</head>
<body>
<div class="container">
  <h1>ESP32-CAM Monitor</h1>
  <h2>Live Camera</h2>
  <img id="camera" src="/capture" alt="Camera">

  <div class="readings">
    <div>Turbidity: <span class="value" id="turbidity">---</span></div>
    <div>Water Quality: <span class="value" id="quality">---</span></div>
    <div>Metal Detector: <span class="value" id="metal">---</span></div>
  </div>

  <div class="footer">AI-Thinker ESP32-CAM</div>
</div>

<script>
// Camera refresh (every 5 seconds)
setInterval(function() {
  document.getElementById("camera").src = "/capture?t=" + Date.now();
}, 5000);

// Sensor refresh (every 1 second)
setInterval(function() {
  fetch("/sensors?" + Date.now(), { cache: "no-store" })
    .then(r => r.json())
    .then(data => {
      document.getElementById("turbidity").textContent = data.turbidity;
      document.getElementById("quality").textContent   = data.quality;
      document.getElementById("metal").textContent     = data.metal;

      const q = document.getElementById("quality");
      q.className = (data.quality === "Good") ? "good" : "bad";

      const m = document.getElementById("metal");
      m.className = (data.metal === "METAL DETECTED") ? "metal" : "no-metal";
    })
    .catch(() => {});
}, 1000);
</script>
</body>
</html>
)rawliteral";

// =====================================================
// CAMERA INITIALIZATION
// =====================================================
bool initCamera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;

  // Your sensor only supports RGB565 (no hardware JPEG)
  config.pixel_format = PIXFORMAT_RGB565;
  config.frame_size   = FRAMESIZE_240X240;   // safe starting point
  config.jpeg_quality = 12;
  config.fb_count     = 1;
  config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location  = CAMERA_FB_IN_PSRAM;

  if (!psramFound()) {
    Serial.println("No PSRAM – using DRAM + smaller frame");
    config.fb_location = CAMERA_FB_IN_DRAM;
    config.frame_size  = FRAMESIZE_QQVGA;
  }

  Serial.println("Calling esp_camera_init()...");
  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    return false;
  }

  Serial.println("Camera initialized OK");

  sensor_t *s = esp_camera_sensor_get();
  if (s) {
    Serial.printf("Camera PID: 0x%04X\n", s->id.PID);
  }

  return true;
}

// =====================================================
// READ SENSORS
// =====================================================
void readSensors() {
  // Turbidity
  turbidityValue = analogRead(TURBIDITY_PIN);

  // Simple threshold – adjust after real testing
  if (turbidityValue > 2000) {
    waterQuality = "Good";
  } else {
    waterQuality = "Bad";
  }

  // Metal detector
  metalDetected = (digitalRead(METAL_PIN) == HIGH);

  // Debug
  Serial.print("Turbidity ADC: ");
  Serial.print(turbidityValue);
  Serial.print(" | Quality: ");
  Serial.print(waterQuality);
  Serial.print(" | Metal: ");
  Serial.println(metalDetected ? "DETECTED" : "NOT DETECTED");
}

// =====================================================
// HTTP HANDLERS
// =====================================================
static esp_err_t index_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t sensors_handler(httpd_req_t *req) {
  char json[200];
  snprintf(json, sizeof(json),
           "{\"turbidity\":%d,\"quality\":\"%s\",\"metal\":\"%s\"}",
           turbidityValue,
           waterQuality.c_str(),
           metalDetected ? "METAL DETECTED" : "NO METAL");

  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t capture_handler(httpd_req_t *req) {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("Camera capture failed");
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  // Convert RGB565 → JPEG
  uint8_t *jpg_buf = NULL;
  size_t   jpg_len = 0;
  bool ok = frame2jpg(fb, 12, &jpg_buf, &jpg_len);  // quality 10-15

  esp_camera_fb_return(fb);   // free RGB frame immediately

  if (!ok || !jpg_buf) {
    Serial.println("RGB565 → JPEG conversion failed");
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

  esp_err_t res = httpd_resp_send(req, (const char*)jpg_buf, jpg_len);
  free(jpg_buf);

  return res;
}

// =====================================================
// START SERVER
// =====================================================
httpd_handle_t server = NULL;

void startServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.max_uri_handlers = 8;
  config.max_open_sockets = 6;
  config.lru_purge_enable = true;

  httpd_uri_t uris[] = {
    { "/",        HTTP_GET, index_handler,   NULL },
    { "/sensors", HTTP_GET, sensors_handler, NULL },
    { "/capture", HTTP_GET, capture_handler, NULL }
  };

  if (httpd_start(&server, &config) == ESP_OK) {
    for (auto &u : uris) {
      httpd_register_uri_handler(server, &u);
    }
    Serial.println("HTTP server started");
  } else {
    Serial.println("HTTP server FAILED");
  }
}

// =====================================================
// SETUP
// =====================================================
void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println();
  Serial.println("================================");
  Serial.println(" ESP32-CAM MONITOR SYSTEM");
  Serial.println("================================");

  // GPIO
  pinMode(METAL_PIN, INPUT);
  pinMode(LED_GPIO_NUM, OUTPUT);
  digitalWrite(LED_GPIO_NUM, LOW);

  // ADC
  analogReadResolution(12);

  // Camera
  Serial.println("Initializing camera...");
  if (!initCamera()) {
    Serial.println("Camera failed!");
    while (true) delay(1000);
  }
  Serial.println("Camera OK");

  // First sensor reading
  readSensors();

  // WiFi AP
  Serial.println("Starting Wi-Fi AP...");
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);

  if (WiFi.softAP(ssid, password)) {
    Serial.println("Access Point Started");
    Serial.print("SSID: "); Serial.println(ssid);
    Serial.print("IP  : "); Serial.println(WiFi.softAPIP());
  } else {
    Serial.println("AP Start Failed!");
  }

  // HTTP server
  startServer();
}

// =====================================================
// LOOP
// =====================================================
void loop() {
  readSensors();
  delay(1000);
}