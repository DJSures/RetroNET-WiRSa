#include "home.h"
#include "settings.h"
#include "web.h"

#ifndef RETRONET_EMULATOR

#include <WiFi.h>

void startNetwork() {

  WiFi.mode(WIFI_STA);
  WiFi.setHostname("retronet");
  WiFi.setAutoReconnect(true);

  /* Saving power would make every answer wait */
  WiFi.setSleep(false);
  WiFi.begin(g_settings.network.c_str(), g_settings.password.c_str());
}

bool hasNetwork() {

  return WiFi.status() == WL_CONNECTED;
}

String homeAddress() {

  return WiFi.localIP().toString();
}

void openSetupNetwork(String &name, String &password) {

  static const char letters[] = "abcdefghjkmnpqrstuvwxyz23456789";

  name = "RetroNET-" + String((uint32_t)(ESP.getEfuseMac() >> 24) & 0xFFFF, HEX);
  password = "";

  /* Whoever can read the display may change the settings, and nobody else */
  for (int i = 0; i < 8; i++)
    password += letters[esp_random() % (sizeof(letters) - 1)];

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(name.c_str(), password.c_str());
}

String listNetworks() {

  String result;
  int count = WiFi.scanNetworks();

  for (int i = 0; i < count; i++) {

    if (WiFi.SSID(i).length() > 0 && ("\n" + result).indexOf("\n" + WiFi.SSID(i) + "\n") < 0)
      result += WiFi.SSID(i) + "\n";
  }

  WiFi.scanDelete();

  return result;
}

#endif
