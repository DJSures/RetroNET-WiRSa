/*
 * PC RetroNET home server on the RetroDisks WiRSa v3. config.h says what is where.
 */
#include "caller.h"
#include "config.h"
#include "disk.h"
#include "jobs.h"
#include "home.h"
#include "panel.h"
#include "protocol.h"
#include "settings.h"
#include "setup.h"
#include "site.h"
#include "web.h"
#include <NetworkServer.h>

/* It uses less than 3 KB of the usual 8, and callers need the rest */
SET_LOOP_TASK_STACK_SIZE(6144);

static NetworkServer g_clients(CLIENT_PORT, 8), g_browsers(VINTAGE_PORT, 8);

/* Only the home network may call. Somebody could have opened a port in the router. */
static bool isNeighbour(const IPAddress &address) {

  return address[0] == 10 || address[0] == 127 || (address[0] == 192 && address[1] == 168) || (address[0] == 172 && address[1] >= 16 && address[1] < 32)
    || (address[0] == 169 && address[1] == 254);
}

/* Without room for another caller, new ones wait at the door for a while. Most conversations are short. */
static void answer(NetworkServer &server, void (*conversation)(Caller &caller), const char *refusal) {

  static uint32_t roomAt;

  if (hasRoom())
    roomAt = millis();
  else if (millis() - roomAt < 40000)
    return;

  NetworkClient client = server.accept();

  if (!client || !isNeighbour(client.remoteIP()))
    return;

  /* serve hangs up when it fails, so the refusal has to come before it */
  if (hasRoom()) {

    serve(new NetCaller(client), conversation);
  } else {

    uint8_t question[128];

    client.print(refusal);

    /* A line that is closed with unread bytes on it loses the refusal */
    for (int i = 0; i < 30; i++) {

      if (client.available() > 0)
        client.read(question, sizeof(question));
      else
        delay(10);
    }

    client.stop();
  }
}

void setup() {

  Serial.begin(115200);
  Serial.println("\nPC RetroNET " FIRMWARE_VERSION);

  loadSettings();
  openGates();
  startWorker();
  startPanel();

  if (wantsSetup())
    runSetup();

  /* The cable works without a card and without a network, so that a terminal can always get the client */
  startCable();

  if (!openDisk()) {

    Serial.println("No SD card");
    showProblem("Needs an SD card", "FAT32, then reset");

    return;
  }

  startNetwork();
}

void loop() {

  static bool wasUp;
  bool isUp = hasNetwork();

  if (isUp && !wasUp) {

    configTime(0, 0, "pool.ntp.org");
    g_clients.begin();
    g_browsers.begin();
    Serial.println("Address " + homeAddress());
    wasUp = true;
  }

  if (wasUp) {

    answer(g_clients, serveClient, "500 The server is busy. Try again in a minute.\r\n");
    answer(g_browsers, serveBrowser, "HTTP/1.0 503 Busy\r\nContent-Type: text/html\r\n\r\nThe server is busy. Try again in a minute.\r\n");
  }

  delay(5);
}
