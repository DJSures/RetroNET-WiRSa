#pragma once
#include "config.h"

struct Settings {

  String network, password;       /* Wi-Fi */
  String name;                    /* What callers see */
  String code;                    /* Access code, usually empty */
  String website;
  int    speed;                   /* The cable starts with this one, and finds out others */
  int    largest;                 /* Largest download in megabytes */
};

extern Settings g_settings;

void loadSettings();
bool saveSettings();                                /* False when the flash did not take them */

/* Speeds the serial chips of old PCs can be set to, the next one after the given one */
bool isSpeed(int speed);
int  nextSpeed(int speed);
