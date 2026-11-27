#include <Arduino.h>
#include <WiFi.h>
#include "esp_camera.h"
#include <esp_http_server.h>

// =====================================================
// WIFI
const char* ssid     = "ESP32_CAM_MONITOR";
const char* password = "12345678";

// =====================================================
// SENSOR PINS
#define TURBIDITY_PIN   33
#define METAL_PIN       13
#define LED_GPIO_NUM     4

// =====================================================
// SENSOR VARIABLES
volatile int  turbidityValue = 0;
volatile bool metalDetected  = false;
String        waterQuality   = "Unknown";

// =====================================================
// CAMERA PINS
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
// HTML
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-CAM Monitor</title>
<style>
body{font-family:Arial,sans-serif;background:linear-gradient(135deg,#0f2027,#203a43,#2c5364);color:white;margin:0;min-height:100vh;display:flex;justify-content:center;align-items:center}
.container{width:90%;max-width:800px;background:rgba(255,255,255,0.10);padding:30px;border-radius:20px;text-align:center;box-shadow:0 10px 40px rgba(0,0,0,0.5)}
h1{margin-bottom:25px}
img{width:90%;max-width:640px;border-radius:15px;border:3px solid #00ffea;margin-bottom:25px}
.readings{font-size:1.3em;line-height:2}
.value{font-weight:bold}
.good{color:#00ff88}.bad{color:#ff5555}.metal{color:#ffaa00}.no-metal{color:#00ff88}
.footer{margin-top:20px;color:#99bbbb}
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
setInterval(()=>{document.getElementById("camera").src="/capture?t="+Date.now()},4000);
setInterval(()=>{
  fetch("/sensors?"+Date.now(),{cache:"no-store"})
  .then(r=>r.json())
  .then(d=>{
    document.getElementById("turbidity").textContent=d.turbidity;
    document.getElementById("quality").textContent=d.quality;
    document.getElementById("metal").textContent=d.metal;
    document.getElementById("quality").className=(d.quality==="Good")?"good":"bad";
    document.getElementById("metal").className=(d.metal==="METAL DETECTED")?"metal":"no-metal";
  }).catch(()=>{});
},1000);
</script>
</body>
</html>
)rawliteral";

// =====================================================
// CAMERA INIT
bool initCamera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM; config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM; config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM; config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM; config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM; config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM; config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM; config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM; config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;

  config.pixel_format = PIXFORMAT_RGB565;
  config.frame_size   = FRAMESIZE_QQVGA;   // 160x120
  config.jpeg_quality = 15;
  config.fb_count     = 1;
  config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location  = CAMERA_FB_IN_PSRAM;

  if (!psramFound()) {
    config.fb_location = CAMERA_FB_IN_DRAM;
  }

  Serial.println("Calling esp_camera_init()...");
  if (esp_camera_init(&config) != ESP_OK) {
    Serial.println("Camera init failed");
    return false;
  }
  Serial.println("Camera initialized OK");
  return true;
}

// =====================================================
// READ SENSORS
void readSensors() {
  turbidityValue = analogRead(TURBIDITY_PIN);
  waterQuality = (turbidityValue > 2000) ? "Good" : "Bad";

  int metalRaw = analogRead(METAL_PIN);
  metalDetected = (metalRaw > 1300);

  Serial.printf("Turbidity: %d | Quality: %s | Metal ADC: %d → %s\n",
                turbidityValue, waterQuality.c_str(), metalRaw,
                metalDetected ? "DETECTED" : "NOT DETECTED");
}

// =====================================================
// JPEG callback
static size_t jpg_encode_stream(void *arg, size_t index, const void *data, size_t len) {
  httpd_req_t *req = (httpd_req_t *)arg;
  if (httpd_resp_send_chunk(req, (const char *)data, len) != ESP_OK) {
    return 0;
  }
  return len;
}

// =====================================================
// HANDLERS
static esp_err_t index_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t sensors_handler(httpd_req_t *req) {
  char json[180];
  snprintf(json, sizeof(json),
           "{\"turbidity\":%d,\"quality\":\"%s\",\"metal\":\"%s\"}",
           turbidityValue, waterQuality.c_str(),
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

  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

  // Memory-safe conversion
  bool ok = frame2jpg_cb(fb, 15, jpg_encode_stream, req);
  esp_camera_fb_return(fb);

  if (!ok) {
    Serial.println("JPEG conversion failed");
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  httpd_resp_send_chunk(req, NULL, 0);   // end chunked transfer
  return ESP_OK;
}

// =====================================================
// SERVER
httpd_handle_t server = NULL;

void startServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.max_uri_handlers = 8;
  config.max_open_sockets = 6;
  config.lru_purge_enable = true;

  httpd_uri_t uris[] = {
    {"/",        HTTP_GET, index_handler,   NULL},
    {"/sensors", HTTP_GET, sensors_handler, NULL},
    {"/capture", HTTP_GET, capture_handler, NULL}
  };

  if (httpd_start(&server, &config) == ESP_OK) {
    for (auto &u : uris) httpd_register_uri_handler(server, &u);
    Serial.println("HTTP server started");
  } else {
    Serial.println("HTTP server FAILED");
  }
}

// =====================================================
// SETUP & LOOP
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n================================");
  Serial.println(" ESP32-CAM MONITOR SYSTEM");
  Serial.println("================================");

  pinMode(LED_GPIO_NUM, OUTPUT);
  digitalWrite(LED_GPIO_NUM, LOW);
  analogReadResolution(12);

  if (!initCamera()) {
    Serial.println("Camera failed!");
    while (true) delay(1000);
  }

  readSensors();

  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  if (WiFi.softAP(ssid, password)) {
    Serial.println("AP Started");
    Serial.print("SSID: "); Serial.println(ssid);
    Serial.print("IP  : "); Serial.println(WiFi.softAPIP());
  }

  startServer();
}

void loop() {
  readSensors();
  delay(1000);
}