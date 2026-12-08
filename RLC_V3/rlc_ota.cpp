/**
 * @file rlc_ota.cpp
 * @brief Implementation of WiFi Access Point HTTP OTA firmware updater for RLC_V3.
 */

#include "rlc_ota.h"

#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"

static const uint32_t OTA_REBOOT_DELAY_MS = 1500;
static const uint8_t ESP32_IMAGE_MAGIC = 0xE9;

static const char OTA_PAGE_HEAD[] PROGMEM =
    "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>RLC_V3 OTA Update</title>"
    "<style>"
    "body{font-family:system-ui,sans-serif;background:#121212;color:#eee;margin:0;padding:24px;display:flex;justify-content:center;}"
    ".card{background:#1e1e1e;border:1px solid #333;border-radius:10px;padding:20px;max-width:420px;width:100%;}"
    "h1{font-size:1.25rem;margin:0 0 12px 0;}"
    ".meta{font-size:.9rem;color:#bbb;margin-bottom:14px;line-height:1.5;}"
    ".warn{background:#332400;border:1px solid #664d00;color:#ffd54f;padding:10px;border-radius:6px;font-size:.85rem;margin-bottom:16px;}"
    "input[type=file]{width:100%;margin-bottom:14px;color:#eee;}"
    "button{width:100%;padding:10px;border:0;border-radius:6px;background:#2979ff;color:#fff;font-size:1rem;font-weight:600;cursor:pointer;}"
    "button:disabled{background:#555;cursor:not-allowed;}"
    ".bar{width:100%;height:14px;background:#333;border-radius:7px;overflow:hidden;margin-top:14px;display:none;}"
    ".fill{height:100%;width:0%;background:#00c853;transition:width .15s;}"
    "#st{margin-top:10px;font-size:.9rem;min-height:1.2em;}"
    "</style></head><body><div class=\"card\"><h1>RLC_V3 Firmware Update</h1><div class=\"meta\">";

static const char OTA_PAGE_TAIL[] PROGMEM =
    "</div>"
    "<input id=\"f\" type=\"file\" accept=\".bin\">"
    "<button id=\"b\" onclick=\"go()\">Upload &amp; Flash</button>"
    "<div class=\"bar\" id=\"bar\"><div class=\"fill\" id=\"fill\"></div></div>"
    "<div id=\"st\"></div></div>"
    "<script>"
    "function go(){"
    "var f=document.getElementById('f').files[0];"
    "var st=document.getElementById('st'),b=document.getElementById('b'),bar=document.getElementById('bar'),fill=document.getElementById('fill');"
    "if(!f){st.textContent='Select RLC_V3.ino.bin first.';return;}"
    "b.disabled=true;bar.style.display='block';fill.style.width='0%';st.textContent='Uploading...';"
    "var fd=new FormData();fd.append('firmware',f,f.name);"
    "var x=new XMLHttpRequest();"
    "x.open('POST','/update?size='+f.size,true);"
    "x.upload.onprogress=function(e){if(e.lengthComputable){var p=Math.round((e.loaded/e.total)*100);fill.style.width=p+'%';st.textContent='Uploading: '+p+'%';}};"
    "x.onload=function(){if(x.status===200){fill.style.width='100%';st.textContent='Update OK. Device is rebooting...';}"
    "else{st.textContent='Failed: '+(x.responseText||x.status);b.disabled=false;}};"
    "x.onerror=function(){st.textContent='Connection lost during upload.';b.disabled=false;};"
    "x.send(fd);}"
    "</script></body></html>";

rlc_ota::rlc_ota() {
}

rlc_ota::~rlc_ota() {
  stop();
}

void rlc_ota::set_display_callback(display_cb_t cb) {
  display_cb = cb;
}

void rlc_ota::notify_display() {
  if (display_cb != nullptr) {
    display_cb(*this);
  }
}

void rlc_ota::set_error(const char* msg) {
  upload_error = true;
  state = OTA_ERROR;
  if (msg != nullptr && msg[0] != '\0') {
    strncpy(error_msg, msg, sizeof(error_msg) - 1);
    error_msg[sizeof(error_msg) - 1] = '\0';
  } else {
    strncpy(error_msg, "Unknown error", sizeof(error_msg) - 1);
    error_msg[sizeof(error_msg) - 1] = '\0';
  }
  DEBUG_PRINTF("OTA ERROR: %s\n", error_msg);
  notify_display();
}

bool rlc_ota::begin(bool failsafe) {
  if (state != OTA_IDLE) {
    return true;
  }

  failsafe_mode = failsafe;
  upload_started = false;
  upload_error = false;
  upload_total = 0;
  bytes_written = 0;
  last_reported_bytes = 0;
  progress_percent = 0;
  last_reported_progress = 255;
  error_msg[0] = '\0';

  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
  snprintf(ap_ssid, sizeof(ap_ssid), "%s%02X%02X", OTA_AP_PREFIX, mac[4], mac[5]);

  WiFi.persistent(false);
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_AP);

  IPAddress ip(192, 168, 4, 1);
  IPAddress gw(192, 168, 4, 1);
  IPAddress mask(255, 255, 255, 0);
  WiFi.softAPConfig(ip, gw, mask);

  const char* pass = OTA_AP_PASSWORD;
  bool ap_ok = false;
  if (pass != nullptr && strlen(pass) >= 8) {
    ap_ok = WiFi.softAP(ap_ssid, pass);
  } else {
    ap_ok = WiFi.softAP(ap_ssid);
  }

  if (!ap_ok) {
    WiFi.mode(WIFI_OFF);
    set_error("AP start failed");
    state = OTA_IDLE;
    return false;
  }

  String ip_str = WiFi.softAPIP().toString();
  strncpy(ap_ip, ip_str.c_str(), sizeof(ap_ip) - 1);
  ap_ip[sizeof(ap_ip) - 1] = '\0';

  server = new WebServer(80);
  server->on("/", HTTP_GET, [this]() { handle_root(); });
  server->on(
      "/update",
      HTTP_POST,
      [this]() { handle_update_done(); },
      [this]() { handle_update_upload(); });
  server->onNotFound([this]() {
    server->sendHeader("Location", "/", true);
    server->send(302, "text/plain", "");
  });
  server->begin();

  state = OTA_ACTIVE;
  DEBUG_PRINTF("OTA AP started: SSID=%s IP=%s\n", ap_ssid, ap_ip);
  notify_display();
  return true;
}

void rlc_ota::stop() {
  if (server != nullptr) {
    server->stop();
    delete server;
    server = nullptr;
  }

  if (state != OTA_IDLE) {
    if (upload_started) {
      Update.abort();
      upload_started = false;
    }
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    state = OTA_IDLE;
    failsafe_mode = false;
    DEBUG_PRINTLN("OTA AP stopped");
  }
}

void rlc_ota::handle() {
  if (state == OTA_IDLE) {
    return;
  }

  if (server != nullptr) {
    server->handleClient();
  }

  if (state == OTA_SUCCESS && (millis() - reboot_scheduled_ms) >= OTA_REBOOT_DELAY_MS) {
    DEBUG_PRINTLN("OTA rebooting...");
    ESP.restart();
  }
}

void rlc_ota::handle_root() {
  String page;
  page.reserve(2048);
  page += FPSTR(OTA_PAGE_HEAD);
  page += "Version: <b>";
  page += RLCV3_FIRMWARE_VERSION;
  page += "</b><br>Profile: <b>";
  page += RLCV3_HW_PROFILE;
  page += "</b><br>Mode: <b>";
  page += failsafe_mode ? "Failsafe Recovery" : "Normal OTA";
  page += "</b><br>Max OTA Size: <b>";
  page += String(ESP.getFreeSketchSpace() / 1024);
  page += " KB</b></div><div class=\"warn\">Upload only <b>RLC_V3.ino.bin</b> compiled for <b>";
  page += RLCV3_HW_PROFILE;
  page += "</b>.";
  page += FPSTR(OTA_PAGE_TAIL);

  server->sendHeader("Cache-Control", "no-store");
  server->send(200, "text/html", page);
}

void rlc_ota::handle_update_done() {
  server->sendHeader("Connection", "close");
  if (state == OTA_SUCCESS) {
    server->send(200, "text/plain", "OK");
  } else {
    server->send(400, "text/plain", error_msg[0] != '\0' ? error_msg : "Update failed");
  }
}

void rlc_ota::handle_update_upload() {
  HTTPUpload& upload = server->upload();

  if (upload.status == UPLOAD_FILE_START) {
    upload_started = false;
    upload_error = false;
    bytes_written = 0;
    last_reported_bytes = 0;
    progress_percent = 0;
    last_reported_progress = 255;
    error_msg[0] = '\0';
    upload_total = 0;

    if (server->hasArg("size")) {
      upload_total = (size_t)strtoul(server->arg("size").c_str(), nullptr, 10);
    }

    Update.clearError();
    state = OTA_UPLOADING;
    DEBUG_PRINTF("OTA upload start: %s (%u bytes)\n", upload.filename.c_str(), (unsigned int)upload_total);
    notify_display();
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (upload_error || upload.currentSize == 0) {
      return;
    }

    if (!upload_started) {
      if (upload.buf[0] != ESP32_IMAGE_MAGIC) {
        set_error("Invalid .bin");
        return;
      }

      size_t expected = (upload_total > 0) ? upload_total : UPDATE_SIZE_UNKNOWN;
      if (!Update.begin(expected, U_FLASH)) {
        set_error(Update.errorString());
        return;
      }
      upload_started = true;
    }

    size_t written = Update.write(upload.buf, upload.currentSize);
    if (written != upload.currentSize) {
      const char* err = Update.errorString();
      Update.abort();
      upload_started = false;
      set_error(err);
      return;
    }

    bytes_written += written;

    if (upload_total > 0) {
      uint8_t pct = (uint8_t)((bytes_written >= upload_total) ? 100 : ((bytes_written * 100UL) / upload_total));
      progress_percent = pct;
      if (last_reported_progress == 255 || pct >= last_reported_progress + 5 || pct == 100) {
        last_reported_progress = pct;
        notify_display();
      }
    } else if (bytes_written - last_reported_bytes >= 65536) {
      last_reported_bytes = bytes_written;
      notify_display();
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (upload_error) {
      return;
    }

    if (!upload_started) {
      set_error("Empty file");
      return;
    }

    if (Update.end(true)) {
      upload_started = false;
      progress_percent = 100;
      state = OTA_SUCCESS;
      reboot_scheduled_ms = millis();
      DEBUG_PRINTF("OTA success: %u bytes\n", (unsigned int)bytes_written);
      notify_display();
    } else {
      upload_started = false;
      set_error(Update.errorString());
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (upload_started) {
      Update.abort();
      upload_started = false;
    }
    set_error("Aborted");
  }
}

bool rlc_ota::is_active() const {
  return state != OTA_IDLE;
}

bool rlc_ota::is_busy() const {
  return state == OTA_UPLOADING || state == OTA_SUCCESS;
}

bool rlc_ota::is_failsafe() const {
  return failsafe_mode;
}

ota_state_t rlc_ota::get_state() const {
  return state;
}

uint8_t rlc_ota::get_progress() const {
  return progress_percent;
}

size_t rlc_ota::get_bytes_written() const {
  return bytes_written;
}

size_t rlc_ota::get_upload_total() const {
  return upload_total;
}

const char* rlc_ota::get_ssid() const {
  return ap_ssid;
}

const char* rlc_ota::get_ip() const {
  return ap_ip;
}

const char* rlc_ota::get_error() const {
  return error_msg;
}
