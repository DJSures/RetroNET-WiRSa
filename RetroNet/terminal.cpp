#include "terminal.h"
#include "caller.h"
#include "clients.h"
#include "settings.h"
#include "text.h"
#include "transfer.h"

#define PATIENCE 180000UL         /* Milliseconds without a key */

static void say(const String &text) {

  String line = text + "\r\n";

  portSend((const uint8_t *)line.c_str(), line.length());
}

/* Waits for one of the keys, echoes it, and returns it. 0 when nobody is there any more, or the client calls. */
static char ask(const String &question, const char *keys) {

  uint32_t since = millis();

  portSend((const uint8_t *)question.c_str(), question.length());

  while (millis() - since < PATIENCE) {

    int key = portKey(1000);

    if (key == -2)
      return 0;

    if (key <= 0)
      continue;

    char letter = toupper(key);

    if (strchr(keys, letter) == NULL)
      continue;

    if (letter > ' ')
      say(String(letter));
    else
      say("");

    return letter;
  }

  return 0;
}

static String lineOf(char key, const char *system, const ClientFile &file) {

  char text[80];

  snprintf(text, sizeof(text), "  %c  %-26s %-12s %4u KB", key, system, file.name, (unsigned)(file.size + 1023) / 1024);

  return text;
}

/* Seconds a file takes, with a little for the protocol */
static String timeText(uint32_t size, int speed) {

  uint32_t seconds = size * 11ULL / speed + 5;

  return seconds < 100 ? String(seconds) + " seconds" : String((seconds + 59) / 60) + " minutes";
}

static bool transferClient(char system, int speed) {

  /* DOS needs a batch file too, so that programs can be started from the library */
  const ClientFile *files[2] = { &CLIENT_WIN16, NULL };
  int count = 1;
  char way;
  bool isGood;

  if (system == '2')
    files[0] = &CLIENT_WIN32;

  if (system == '3') {

    files[0] = &CLIENT_DOS;
    files[1] = &CLIENT_BATCH;
    count = 2;
  }

  say("");
  say("How does your terminal program receive files?");
  say("");
  say("  Z  ZMODEM      The best, if it is there. Starts by itself in many programs.");
  say("  Y  YMODEM");
  say("  X  XMODEM      Windows 3.1 Terminal: choose XModem/CRC in the settings.");
  say("  K  XMODEM-1K");
  say("  Q  Back");
  say("");
  way = ask("Your choice: ", "ZYXKQ");

  if (way == 0 || way == 'Q')
    return way != 0;

  say("");
  say(String(files[0]->name) + " takes about " + timeText(files[0]->size, speed) + ". Start receiving a binary file now.");

  if (way == 'X' || way == 'K')
    say(String("Save it as ") + files[0]->name + ".");

  portFlush();
  delay(500);
  isGood = way == 'Z' ? sendZmodem(files, count) : way == 'Y' ? sendYmodem(files, count) : sendXmodem(*files[0], way == 'K');

  /* The program needs a moment to return to its screen, and its last words are not for us */
  while (portByte(1500) >= 0) {

    /* Nothing to do but to listen */
  }

  say("");

  if (!isGood) {

    say("The transfer did not work. Please try it again, perhaps in another way.");
    return true;
  }

  String port = speed == 19200 ? String("COM1") : "COM1:" + String(speed);

  say("It has arrived. Now:");
  say("");
  say("  1. Leave this terminal program, because only one program can use the port.");

  if (system == '3')
    say(way == 'Z' || way == 'Y' ? "  2. Copy RETRO.EXE and RETRONET.BAT to C:\\RETRONET. Start RETRONET.BAT." : "  2. Copy RETRO.EXE to C:\\RETRONET and start it.");
  else
    say(String("  2. Start ") + files[0]->name + ".");

  say("  3. It asks for the address of the server. Enter " + port + ",");
  say("     or COM2 and so on if the cable is in another port.");
  say("");

  return true;
}

void runTerminal(int speed) {

  char system;

  do {

    say("");
    say(g_settings.name);
    say("");
    say("This line is made for the PC RetroNET program, which finds software for your");
    say("computer. Take it from here, and then call with it instead of a terminal.");
    say("");
    say("Which system does your computer have?");
    say("");
    say(lineOf('1', "Windows 3.1", CLIENT_WIN16));
    say(lineOf('2', "Windows 95 or later", CLIENT_WIN32));
    say(lineOf('3', "DOS, on a 386 or better", CLIENT_DOS));
    say("  Q  Quit");
    say("");
    system = ask("Your choice: ", "123Q\r");

    if (system == 'Q')
      say("\r\nGoodbye. Press ENTER to come back.");

    if (system == 0 || system == 'Q')
      return;
  } while (system == '\r' || transferClient(system, speed));
}
