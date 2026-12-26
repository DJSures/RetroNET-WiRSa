#include "setup.h"
#include "assets.h"
#include "home.h"
#include "panel.h"
#include "settings.h"
#include "site.h"
#include "text.h"
#include <NetworkServer.h>

#define ASKED 0x52455452UL

/* Survives a restart, but not a power failure */
RTC_NOINIT_ATTR static uint32_t g_asked;

static String g_networks;
static bool   g_isSaved;

bool wantsSetup() {

  bool isAsked = g_asked == ASKED;

  g_asked = 0;

  return isAsked || g_settings.network.length() == 0;
}

void requestSetup() {

  g_asked = ASKED;
  ESP.restart();
}

static String field(const char *title, const char *name, const String &value, const String &help, const char *type = "TEXT") {

  return "<P><B>" + String(title) + "</B><BR><INPUT TYPE=" + type + " NAME=" + name + " SIZE=40 VALUE=\"" + encodeHtml(value) + "\"><BR><FONT SIZE=2>" + help + "</FONT></P>\r\n";
}

static void setupPage(Caller &caller) {

  WebRequest request = { caller };

  if (!request.read())
    return;

  if (request.path == "/logo.gif") {

    if (request.begin(200, "image/gif", sizeof(LOGO)))
      caller.write(LOGO, sizeof(LOGO));

    return;
  }

  if (request.method == "POST") {

    int speed = request.number("speed"), largest = request.number("largest");
    String name = request.value("name"), website = request.value("website"), password = request.value("password");

    /* An empty password keeps the old one, unless the network is another */
    if (password.length() > 0 || request.value("network") != g_settings.network)
      g_settings.password = password;

    g_settings.network = request.value("network");
    g_settings.code = request.value("code").substring(0, 19);
    g_settings.name = name.length() > 0 ? shorten(clean(simplify(name)), 30) : String("PC RetroNET");

    if (website.startsWith("http"))
      g_settings.website = website;

    if (isSpeed(speed))
      g_settings.speed = speed;

    g_settings.largest = constrain(largest, 1, 1000);

    if (!saveSettings()) {

      request.sendPage("Not saved", "<P>The settings could not be stored. Please try again.</P>", 500, 0, false);
      return;
    }

    request.sendPage("Saved", "<P>The server starts again and joins your network. Its address is on the display.</P>", 200, 0, false);
    g_isSaved = true;

    return;
  }

  String body = "<FORM ACTION=\"/\" METHOD=POST>", list;

  for (int i = 0; fieldAt(g_networks, i, '\n').length() > 0; i++)
    list += (i > 0 ? ", " : "") + encodeHtml(fieldAt(g_networks, i, '\n'));

  body += field("Wi-Fi network", "network", g_settings.network, list.length() > 0 ? "In reach: " + list : String("2.4 GHz only"));
  body += field("Wi-Fi password", "password", "", g_settings.network.length() > 0 ? "Leave it empty to keep the one that is stored" : "", "PASSWORD");
  body += field("Name of the server", "name", g_settings.name, "What callers see");
  body += field("Access code", "code", g_settings.code, "Empty lets everybody in your home network in");
  body += field("Speed of the cable", "speed", String(g_settings.speed), "The server tries this one first and finds out others by itself");
  body += field("Largest download in MB", "largest", String(g_settings.largest), "1 to 1000");
  body += field("Website with the lists", "website", g_settings.website, "Only for other installations");
  body += "<INPUT TYPE=SUBMIT VALUE=\"Save and restart\"></FORM>";
  request.sendPage("Setup", body, 200, 0, false);
}

void runSetup() {

  NetworkServer server(80);
  String name, password;

  openSetupNetwork(name, password);
  showSetup(name, password);
  g_networks = listNetworks();
  server.begin();
  Serial.println("Setup on " + name + ", http://192.168.4.1");

  while (!g_isSaved) {

    NetworkClient client = server.accept();

    if (client) {

      NetCaller caller(client);
      setupPage(caller);
      delay(50);
    }

    delay(10);
  }

  delay(1500);
  ESP.restart();
}
