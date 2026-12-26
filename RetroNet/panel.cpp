#include "panel.h"
#include "assets.h"
#include "caller.h"
#include "disk.h"
#include "jobs.h"
#include "setup.h"
#include "settings.h"
#include "text.h"
#include "web.h"
#include <Wire.h>

#define ROWS    4
#define COLUMNS 16
#define PAGES   3
#define HOLD    2500              /* Milliseconds ENTER is held for the setup */

static String        g_rows[ROWS], g_fixed[ROWS];
static volatile bool g_isFixed;
static bool          g_hasDisplay;

/* ---------------------------------------------------------------- display */

static void command(std::initializer_list<uint8_t> bytes) {

  Wire.beginTransmission(DISPLAY_ADDRESS);
  Wire.write(0);

  for (uint8_t byte : bytes)
    Wire.write(byte);

  Wire.endTransmission();
}

static bool openDisplay() {

  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  Wire.beginTransmission(DISPLAY_ADDRESS);

  if (Wire.endTransmission() != 0)
    return false;

  /* SSD1306 with 128 by 64 points: its own voltage, the right way round, whole columns from left to right */
  command({ 0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x00, 0xA1, 0xC8, 0xDA, 0x12, 0x81, 0x8F, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6 });

  return true;
}

/* Each character is 8 columns of two bytes. The display wants them lying on their side. */
static void drawRow(int row, const String &text) {

  uint8_t columns[2][COLUMNS * 8] = {};

  for (int i = 0; i < COLUMNS && i < (int)text.length(); i++) {

    uint8_t letter = text[i];

    if (letter < 0x20 || letter > 0x7E)
      letter = '?';

    const uint8_t *shape = FONT[letter - 0x20];

    for (int y = 0; y < 16; y++) {

      for (int x = 0; x < 8; x++) {

        if (shape[y] & 0x80 >> x)
          columns[y / 8][i * 8 + x] |= 1 << y % 8;
      }
    }
  }

  command({ 0x21, 0, 127, 0x22, (uint8_t)(row * 2), (uint8_t)(row * 2 + 1) });

  for (int at = 0; at < COLUMNS * 16; at += 32) {

    Wire.beginTransmission(DISPLAY_ADDRESS);
    Wire.write(0x40);
    Wire.write(&columns[0][0] + at, 32);
    Wire.endTransmission();
  }
}

static void show(const String (&rows)[ROWS]) {

  static bool isOn;

  if (!g_hasDisplay)
    return;

  for (int i = 0; i < ROWS; i++) {

    if (isOn && rows[i] == g_rows[i])
      continue;

    g_rows[i] = rows[i];
    drawRow(i, rows[i]);
  }

  if (!isOn)
    command({ 0xAF });

  isOn = true;
}

/* ---------------------------------------------------------------- what it says */

static void fillPage(int page, String (&rows)[ROWS]) {

  CableState cable = cableState();
  JobInfo job = currentJob();

  if (page == 0) {

    rows[0] = g_settings.name.substring(0, COLUMNS);
    rows[1] = hasNetwork() ? homeAddress() : String("No Wi-Fi yet");

    if (job.state == JOB_BUSY) {

      rows[2] = job.name.substring(0, COLUMNS);
      rows[3] = job.percent >= 90 ? "Unpacking" : "Fetching " + String(job.percent) + "%";
    } else {

      rows[2] = cable.isTerminal ? "Terminal on line" : cable.calls > 0 ? "Client on cable" : "Cable is free";
      rows[3] = String(callerCount()) + " connected";
    }
  } else if (page == 1) {

    rows[0] = "Ports";
    rows[1] = "Client  " + String(CLIENT_PORT);
    rows[2] = "Browser " + String(VINTAGE_PORT);
    rows[3] = "Cable   " + String(cable.speed);
  } else {

    rows[0] = "Version " FIRMWARE_VERSION;
    rows[1] = "SD  " + String(freeMegabytes()) + " MB";
    rows[2] = "RAM " + String(freeMemory() / 1024) + " KB";
    rows[3] = "Low " + String(leastMemory() / 1024) + " KB";
  }
}

static void panelTask(void *) {

  static const int buttons[] = { PIN_UP, PIN_DOWN, PIN_BACK, PIN_ENTER };
  bool wasDown[4] = { true, true, true, true };
  uint32_t enterSince = 0, shownAt = 0;
  int page = 0;

  while (true) {

    for (int i = 0; i < 4; i++) {

      bool isDown = digitalRead(buttons[i]) == LOW;

      if (isDown && !wasDown[i]) {

        page = i == 0 ? (page + PAGES - 1) % PAGES : i == 1 ? (page + 1) % PAGES : 0;
        shownAt = 0;
        enterSince = millis() | 1;
      }

      /* Only a button that was seen going down counts. One that is stuck since the start does not. */
      if (i == 3 && isDown && enterSince != 0 && !g_isFixed && millis() - enterSince > HOLD) {

        String rows[ROWS] = { "Setup", "", "Starting again", "" };

        show(rows);
        requestSetup();
      }

      wasDown[i] = isDown;
    }

    if (shownAt == 0 || millis() - shownAt > 1000) {

      String rows[ROWS];

      if (g_isFixed) {

        for (int i = 0; i < ROWS; i++)
          rows[i] = g_fixed[i];
      } else {

        fillPage(page, rows);
      }

      show(rows);
      shownAt = millis() | 1;
    }

    /* The lamp shows that somebody is connected */
#ifndef RETRONET_EMULATOR
    digitalWrite(PIN_LED, callerCount() > 0 ? LOW : HIGH);
#endif
    delay(40);
  }
}

void startPanel() {

  for (int pin : { PIN_UP, PIN_DOWN, PIN_BACK, PIN_ENTER })
    pinMode(pin, INPUT);

  /* The card of the emulated board is on the pin of the lamp */
#ifndef RETRONET_EMULATOR
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, HIGH);
#endif

  g_hasDisplay = openDisplay();
  xTaskCreate(panelTask, "panel", 3584, NULL, 1, NULL);
}

static void fix(const String &a, const String &b, const String &c, const String &d) {

  g_fixed[0] = a;
  g_fixed[1] = b;
  g_fixed[2] = c;
  g_fixed[3] = d;
  g_isFixed = true;
}

void showSetup(const String &name, const String &password) {

  fix(name, "Key " + password, "Then open", "192.168.4.1");
}

void showProblem(const String &first, const String &second) {

  fix(g_settings.name.substring(0, COLUMNS), first, second, "");
}
