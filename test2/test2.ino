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
// AI-THINKER ESP32-CAM PINS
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
#define LED_GPIO_NUM       4

httpd_handle_t server = NULL;

//  metal detector threshold

int M_threshold =1200;
// =====================================================
// HTML PAGE
// =====================================================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-CAM</title>
<style>
body {
  font-family: Arial;
  text-align: center;
  background: #111;
  color: white;
  margin: 0;
  padding: 20px;
}
img {
  width: 100%;
  max-width: 640px;
  border: 3px solid white;
  border-radius: 10px;
}
</style>
</head>
<body>
<h1>AI-Thinker ESP32-CAM</h1>
<h2>Live Camera (RGB565 → JPEG)</h2>
<img id="camera" src="/capture">
<script>
setInterval(function() {
  document.getElementById("camera").src = "/capture?t=" + Date.now();
}, 800);   // ~1.2 fps (safe for conversion)
</script>
</body>
</html>
)rawliteral";

// =====================================================
// INDEX HANDLER
// =====================================================
static esp_err_t index_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

// =====================================================
// CAPTURE HANDLER (RGB565 → JPEG)
// =====================================================
static esp_err_t capture_handler(httpd_req_t *req) {
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("Camera capture failed");
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  Serial.printf("RGB565 frame: %u bytes\n", fb->len);

  // Convert RGB565 → JPEG
  uint8_t *jpg_buf = NULL;
  size_t jpg_len = 0;
  bool converted = frame2jpg(fb, 12, &jpg_buf, &jpg_len);  // quality 10-15 is good

  esp_camera_fb_return(fb);   // free the RGB565 frame as soon as possible

  if (!converted || !jpg_buf) {
    Serial.println("RGB565 → JPEG conversion failed");
    httpd_resp_send_500(req);
    return ESP_FAIL;
  }

  Serial.printf("JPEG: %u bytes\n", jpg_len);

  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

  esp_err_t res = httpd_resp_send(req, (const char*)jpg_buf, jpg_len);
  free(jpg_buf);   // important!

  return res;
}

// =====================================================
// START SERVER
// =====================================================
void startServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.max_uri_handlers = 4;
  config.max_open_sockets = 4;
  config.lru_purge_enable = true;

  httpd_uri_t index_uri = {
    .uri       = "/",
    .method    = HTTP_GET,
    .handler   = index_handler,
    .user_ctx  = NULL
  };

  httpd_uri_t capture_uri = {
    .uri       = "/capture",
    .method    = HTTP_GET,
    .handler   = capture_handler,
    .user_ctx  = NULL
  };

  if (httpd_start(&server, &config) == ESP_OK) {
    httpd_register_uri_handler(server, &index_uri);
    httpd_register_uri_handler(server, &capture_uri);
    Serial.println("HTTP server started");
  } else {
    Serial.println("HTTP server FAILED");
  }
}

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

  // *** CRITICAL for your sensor ***
  config.pixel_format = PIXFORMAT_RGB565;
  config.frame_size   = FRAMESIZE_240X240;   // safe start. Try QQVGA or QVGA later
  config.jpeg_quality = 12;                  // not used when format is RGB565
  config.fb_count     = 1;
  config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location  = CAMERA_FB_IN_PSRAM;

  // If no PSRAM, force DRAM
  if (!psramFound()) {
    Serial.println("No PSRAM – using DRAM");
    config.fb_location = CAMERA_FB_IN_DRAM;
    config.frame_size  = FRAMESIZE_QQVGA;    // even smaller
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
  } else {
    Serial.println("Sensor not found");
    return false;
  }

  pinMode(LED_GPIO_NUM, OUTPUT);
  digitalWrite(LED_GPIO_NUM, LOW);

  return true;
}

// =====================================================
// SETUP
// =====================================================
void setup() {
  Serial.begin(115200);
  Serial.setDebugOutput(true);
  delay(1000);

  Serial.println();
  Serial.println("================================");
  Serial.println(" AI-THINKER ESP32-CAM");
  Serial.println(" RGB565 → JPEG STREAM");
  Serial.println("================================");

  if (!initCamera()) {
    Serial.println("CAMERA FAILED");
    while (true) delay(1000);
  }
  Serial.println("CAMERA OK");

  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);

  if (WiFi.softAP(ssid, password)) {
    Serial.println("WiFi AP started");
    Serial.print("SSID: "); Serial.println(ssid);
    Serial.print("IP  : "); Serial.println(WiFi.softAPIP());
  } else {
    Serial.println("WiFi AP FAILED");
  }

  startServer();
}

void loop() {
  delay(1000);
}