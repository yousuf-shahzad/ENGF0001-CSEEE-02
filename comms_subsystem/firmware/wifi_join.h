// wifi_join.h — one place that decides how the board gets on the network.
//
// Same header for both sketches, so the bench build and the cloud build cannot drift on the
// thing that would otherwise differ silently between them.
//
// Two modes, chosen in secrets.h:
//   SECRET_WIFI_MODE_EDUROAM 0  -> WPA2-PSK: WiFi.begin(ssid, pass)          (home / lab router)
//   SECRET_WIFI_MODE_EDUROAM 1  -> WPA2-Enterprise PEAP + MSCHAPv2          (UCL eduroam)
//
// eduroam mapping, and why the two identities differ:
//   SECRET_EAP_ANONYMOUS = "anonymous@ucl.ac.uk"   outer identity, sent in the clear, routes the
//                                                  request to UCL's realm without exposing the ID
//   SECRET_EAP_USER      = "your-ucl-id@ucl.ac.uk"     inner identity, used by MSCHAPv2, sent only
//                                                  inside the TLS tunnel the server proves
//   SECRET_EAP_PASS      = the UCL account password
//
// Serial output is deliberately verbose: an EAP failure at the bench reports WL_CONNECT_FAILED
// and nothing else, so the state line here is the only evidence you get.
#pragma once

#include <WiFi.h>

#ifndef SECRET_WIFI_MODE_EDUROAM
#define SECRET_WIFI_MODE_EDUROAM 0
#endif

static unsigned long wj_lastAttempt = 0;
static bool          wj_reportedUp  = false;

static const char* wifiStatusName(wl_status_t s)
{
    switch (s) {
        case WL_IDLE_STATUS:     return "idle";
        case WL_NO_SSID_AVAIL:   return "no such SSID in range";
        case WL_SCAN_COMPLETED:  return "scan done";
        case WL_CONNECTED:       return "connected";
        case WL_CONNECT_FAILED:  return "auth/assoc failed (wrong password, or EAP rejected)";
        case WL_CONNECTION_LOST: return "connection lost";
        case WL_DISCONNECTED:    return "disconnected";
        default:                 return "unknown";
    }
}

// One attach attempt. Returns the status immediately; association happens in the background,
// so this cannot stall the UART loop the way a TLS handshake can.
static wl_status_t wifiAttach()
{
#if SECRET_WIFI_MODE_EDUROAM
    const char* ca = (SECRET_EAP_CA[0] != '\0') ? SECRET_EAP_CA : NULL;
    if (!ca)
        Serial.println("[wifi] eduroam WITHOUT CA validation - a rogue AP could impersonate the "
                       "RADIUS server. Set SECRET_EAP_CA in secrets.h to pin it.");
    return WiFi.begin(SECRET_EAP_SSID, WPA2_AUTH_PEAP,
                      SECRET_EAP_ANONYMOUS, SECRET_EAP_USER, SECRET_EAP_PASS, ca);
#else
    return WiFi.begin(SECRET_WIFI_SSID, SECRET_WIFI_PASS);
#endif
}

// Call from loop(). Re-attaches at most every 20 s.
// eduroam re-authenticates and drops sessions far more often than a home AP, so a build without
// this silently loses the cloud link for the rest of the session while the UART carries on.
static void wifiService(unsigned long now)
{
    const wl_status_t st = WiFi.status();
    if (st == WL_CONNECTED) {
        if (!wj_reportedUp) {
            wj_reportedUp = true;
            Serial.printf("[wifi] up: ip=%s rssi=%d\n",
                          WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
        }
        return;
    }
    wj_reportedUp = false;
    if (wj_lastAttempt != 0 && now - wj_lastAttempt < 20000) return;
    wj_lastAttempt = now;
    Serial.printf("[wifi] re-attaching (status: %s)\n", wifiStatusName(st));
    WiFi.disconnect(false, false);   // drop a half-open association; keep the radio on
    wifiAttach();
}
