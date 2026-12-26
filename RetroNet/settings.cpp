#include "settings.h"
#include <Preferences.h>

Settings g_settings;

void loadSettings() {

  Preferences store;

  store.begin("retronet", false);

  g_settings.network  = store.getString("network", "");
  g_settings.password = store.getString("password", "");
  g_settings.name     = store.getString("name", "PC RetroNET");
  g_settings.code     = store.getString("code", "");
  g_settings.website  = store.getString("website", "https://retronet.ca");
  g_settings.speed    = store.getInt("speed", 19200);
  g_settings.largest  = store.getInt("largest", 100);

  store.end();

  if (!isSpeed(g_settings.speed))
    g_settings.speed = 19200;
}

bool saveSettings() {

  Preferences store;

  if (!store.begin("retronet", false))
    return false;

  store.putString("network", g_settings.network);
  store.putString("password", g_settings.password);
  store.putString("name", g_settings.name);
  store.putString("code", g_settings.code);
  store.putString("website", g_settings.website);
  store.putInt("speed", g_settings.speed);
  store.putInt("largest", g_settings.largest);

  bool isStored = store.getString("network", "") == g_settings.network && store.getInt("largest", 0) == g_settings.largest;

  store.end();

  return isStored;
}

/* The likely ones first, because a caller waits while they are tried */
static const int SPEEDS[] = { 19200, 9600, 57600, 38400, 115200, 2400, 4800, 1200, 300 };

bool isSpeed(int speed) {

  for (int known : SPEEDS) {

    if (known == speed)
      return true;
  }

  return false;
}

int nextSpeed(int speed) {

  const int count = sizeof(SPEEDS) / sizeof(SPEEDS[0]);

  for (int i = 0; i < count; i++) {

    if (SPEEDS[i] == speed)
      return SPEEDS[(i + 1) % count];
  }

  return SPEEDS[0];
}
