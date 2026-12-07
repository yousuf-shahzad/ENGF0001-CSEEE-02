// secrets.h — fill these in locally and keep this file out of a commit you push.
// Copy of the template committed in the repo; the real values live in a mode-600 copy.
//
// Two ways to build:
//   home / lab router : SECRET_WIFI_MODE_EDUROAM 0  -> SSID + password below
//   UCL eduroam       : SECRET_WIFI_MODE_EDUROAM 1  -> EAP identities below
#pragma once

#define SECRET_WIFI_MODE_EDUROAM 0

// --- WPA2-PSK (used when SECRET_WIFI_MODE_EDUROAM is 0) ---
#define SECRET_WIFI_SSID      "YOUR_WIFI_SSID"
#define SECRET_WIFI_PASS      "YOUR_WIFI_PASSWORD"

// --- eduroam (used when SECRET_WIFI_MODE_EDUROAM is 1) ---
#define SECRET_EAP_SSID       "eduroam"
#define SECRET_EAP_ANONYMOUS  "anonymous@ucl.ac.uk"
#define SECRET_EAP_USER       "your-ucl-id@ucl.ac.uk"
#define SECRET_EAP_PASS       "YOUR_UCL_PASSWORD"
#define SECRET_EAP_CA         ""   // PEM of UCL's RADIUS root; empty = no server validation

// --- MQTT (EMQX Serverless, port 8883) ---
#define SECRET_MQTT_USER      "bridge"
#define SECRET_MQTT_PASS      "YOUR_BRIDGE_MQTT_PASSWORD"
